#ifndef GPUI_BASE_INPUT_H_
#define GPUI_BASE_INPUT_H_
/* Unstyled input / textarea / editor — crates/base/src/input.

   The state engine is InputState in Gpui.h; this is element.rs, the half that
   draws it. */

#include "base/input_core.h"
#include "base/scrollbar.h"
#include "base/input_editor.h"
#include "base/input_lsp.h"
#include "base/input_rope.h"
#include "base/input_tokens.h"
#include "base/styled.h"
#include "base/touch_selection.h"

namespace gpui {

struct SemanticThemeTokens;

// Indentation for Tab, Shift-Tab and inserted newlines.
TabSize InputIndentTabSize(const InputState* state);

struct InputIndentGuideRow {
    int count = 0;
    int active = -1;
};

// Guide count and active guide for each logical row in the requested band.
InputIndentGuideRow* InputIndentGuideRows(Arena* a, const InputState* state,
                                          Selection rows, int tabWidth,
                                          int cursorRow = -1);

// Validation for shaped monospace measurements used by the wrap map.
bool InputWrapMonospaceWidthsAgree(float table, float shaped);
// MonospaceWidths::detect over any shaper, for tests: whether printable ASCII
// is measured by table, and the table's widths of `counts` characters.
bool InputDetectMonospace(float (*measure)(void* user, Str text), void* user,
                          const int* counts, float* widths, int n);
bool InputWrapAdditiveCharacter(uint32_t c);
// char_widths.rs pieces: byte ranges that cover `line`, written as starts
// and ends. Returns how many there are, or 0 when `cap` is too small.
int InputWrapPieces(Str line, int* starts, int* ends, int cap);
// Whether summed widths of `line` match `shaped` the way CharWidths checks
// a line. `glyphStarts` writes one start per character plus the width.
bool InputWrapLineSumsMatch(Str line, float tabStop,
                            float (*shaped)(void* user, Str text),
                            int (*glyphStarts)(void* user, Str text,
                                               float* starts, int cap),
                            void* user);
// Same check, keeping `map`'s piece results for the next line or edit.
bool InputWrapLineSumsMatchOn(InputWrapMap* map, Str line, float tabStop,
                              float (*shaped)(void* user, Str text),
                              int (*glyphStarts)(void* user, Str text,
                                                 float* starts, int cap),
                              void* user);
void InputWrapMapDropChecks(InputWrapMap* map);
void InputWrapMapKeepWholeLine(InputWrapMap* map, Str line);
// Soft-wrap `line` by its sums. Returns the row count, or -1 when the line
// is not summed. `rowStarts` gets the start of each row. `uncertainTabs`
// counts slices shaped because a tab could end elsewhere.
int InputWrapSummedRows(
    InputWrapMap* map, Str line, float tabStop, float width,
    WrappingIndent indent, float (*shaped)(void* user, Str text),
    int (*glyphStarts)(void* user, Str text, float* starts, int cap),
    void* user, int* rowStarts, int cap, int* uncertainTabs);
int InputWrapShapedRows(Str line, float width, WrappingIndent indent,
                        float (*shaped)(void* user, Str text), void* user,
                        int* rowStarts, int cap);
// width_in_row of `line[start..end]`. Returns false when the slice is left
// to the shaper because a tab could end elsewhere.
bool InputWrapRowSliceWidth(InputWrapMap* map, Str line, float tabStop,
                            int start, int end, float available,
                            float (*shaped)(void* user, Str text),
                            int (*glyphStarts)(void* user, Str text,
                                               float* starts, int cap),
                            void* user, float* width);

struct InputInlay {
    int offset = 0;
    Str label = {};
    float width = 0;
    int order = 0;
    bool caretBefore = true;
    // The provider's hint, to ask it for the color.
    InlayHint hint = {};
};

struct InputInlayHints {
    Vec<InputInlay> items;
    Arena* labels = nullptr;
    InlayHintsFn provider = nullptr;
    InlayHintColorFn color = nullptr;
    void* data = nullptr;
    double dueAt = 0;
    uint64_t generation = 0;
    float measuredFont = 0;
    float measuredDpi = 0;
    uint16_t measuredWord = 0;
    bool pending = false;

    ~InputInlayHints();
};

void InputInstallInlayHints(InputState* state, InlayHintsFn provider,
                            void* data, InlayHintColorFn color);
// Asks the provider again, after the pause of an edit.
void InputRefreshInlayHints(InputState* state);

// crates/base/src/input/scrollbar_presentation.rs. The track is the padded
// editor; the scroll range is the content minus the unpadded viewport.
struct EditorScrollbarContext {
    InputState* state = nullptr;
    Bounds viewport = {};
    Size scrollViewport = {};
    Size content = {};
    ScrollbarAxis axis = ScrollbarAxis::Both;
    ScrollbarPlacement placement = ScrollbarPlacement::BottomRight;

    ScrollbarAxis Axis() const { return axis; }
    ScrollbarPlacement Placement() const { return placement; }
    Size ScrollViewportSize() const { return scrollViewport; }
    Bounds ViewportBounds() const { return viewport; }
    // ScrollHandle's offset is negative-down. The state stores positive-down.
    Point Offset() const;
    void SetOffset(Point value) const;
    double ScrollYF64() const;
    double ContentHeightF64() const;
    // content plus the padding the track adds around the scroll viewport.
    Size ContentSize() const;
};

void InputSetEditorPaddings(InputState* s, Edges paddings);
void InputSetGutterSide(InputState* s, Side side, App* app, Window* win);
// Listed lanes come first. Repeated lanes are ignored, omitted lanes keep
// their default relative order. Null or an empty list restores the default.
void InputSetGutterOrder(InputState* s, const GutterColumn* columns, int count,
                         App* app, Window* win);
void InputSetScrollbarPlacement(InputState* s, ScrollbarPlacement placement,
                                App* app, Window* win);
void SetScrollbarRenderer(InputState* s, EditorScrollbarRenderer renderer,
                          void* user = nullptr, void (*drop)(void*) = nullptr);
void EditorScrollbarPrePaint(PaintCtx* ctx, El* e, void* user);
// Textarea heights are in DIPs. dpi selects the device pixel grid.
float InputCeilToDevicePixel(float height, float dpi);
float InputFitContentHeight(float content, float viewport, float dpi);
double InputFitContentHeightF64(double content, float viewport, float dpi);
float InputLayoutScrollY(const InputState* s);
float InputClampHorizontalScrollOffset(float offset, float contentW,
                                       float viewW, bool aligned);

// `InputBase::new(id)`: the frame is a stateful element, so its click and
// focus ids are the fold of the name down from the root rather than a hash of
// the one name. `interactive` is Rust's `.when(!disabled, ..)` around the
// listeners: a disabled field is not a hit target and takes no focus.
struct InputBase {
    static El* New(Ctx* cx, Str id, bool interactive = false,
                   AccessibilityRole role = AccessibilityRole::TextInput);
    static El* New(Ctx* cx, Str id, const InputPresentation& presentation,
                   const InputStyles& styles = {});
    // The enclosed editor owns its text node. An explicit frame role can
    // still give surrounding controls a separate accessibility group.
    static El* WithSemanticOwner(Ctx* cx, Str id, bool interactive,
                                 const InputState* editor,
                                 RoleOverride role = {});
};

// InputAccessibility: data for the editor's keyboard-focus boundary. The
// frame keeps geometry and addon controls. None means presentational.
struct InputAccessibility {
    bool hasRole = false;
    AccessibilityRole role = AccessibilityRole::None;
    Str label = {};
    Str placeholder = {};
    Str accessibilityId = {};
    // with_expanded: whether the popup this editor controls is open, as for
    // a combo box. Unset exposes no expanded state.
    bool hasExpanded = false;
    bool expanded = false;
    bool valueExposed = true;

    static InputAccessibility New(const AccessibilityRole* role);
    InputAccessibility WithLabel(Str value) const;
    InputAccessibility WithPlaceholder(Str value) const;
    InputAccessibility WithAccessibilityId(Str value) const;
    InputAccessibility WithExpanded(bool value) const;
    InputAccessibility WithValueExposed(bool exposed) const;
};

void InputSetAccessibility(InputState* state, const InputAccessibility& value);
// A missing value is ActionData other than Value. Disabled and read-only
// are read when the action runs.
void InputAccessibilityFocus(InputState* state, Window* win);
bool InputAccessibilitySetValue(InputState* state, App* app, Window* win,
                                const Str* value);
// Select what an assistive client asks for, in offsets of the text it was
// given. `givenStart`/`givenEnd` are that text's bytes, with folded lines
// left out. A fold that changed since the text was given refuses the request.
bool InputAccessibilitySetTextSelection(InputState* state, App* app,
                                        Window* win, int givenStart,
                                        int givenEnd, uint64_t givenRevision,
                                        uint64_t givenFoldKey, int anchor,
                                        int focus);
constexpr int kFullAccessibilityTextLimit = 1024 * 1024;
bool InputExposesFullAccessibilityText(const InputState* state);
// The accessible value and runs leave out lines a fold hides. The first and
// last lines of a fold stay. Offsets in that text are visible offsets.
bool InputAccessibilityHidesBytes(const InputState* state);
int InputAccessibilityVisibleOffset(const InputState* state, int offset);
int InputAccessibilityBufferOffset(const InputState* state, int offset);
Str InputAccessibilityVisibleSlice(Arena* a, const InputState* state, int start,
                                   int end);
uint64_t InputAccessibilityFoldKey(const InputState* state);
// SetValue replaces the whole document, so a field that is hiding folded
// bytes does not offer it.
bool InputAllowsAccessibilitySetValue(const InputState* state);

// editor/mod.rs EditorLineNumberRenderer. Hooks live with the element for
// this frame. The number lane is measured once before the editor wraps.
struct EditorLineNumberLayout {
    float width = 0;
    float gap = 6;
    float font = 0;
    uint16_t fontWord = 0;
    float baselineOffset = 0;
};

struct EditorLineNumberRenderer {
    const void* user = nullptr;
    EditorLineNumberLayout (*measure)(Ctx*, const void*, int digits,
                                      float bodyFont, uint16_t bodyWord,
                                      float lineH) = nullptr;
    El* (*render)(Ctx*, const void*, int number, bool active,
                  const EditorLineNumberLayout&, float lineH) = nullptr;
};

float InputMeasureLineNumberLane(Ctx* cx, int digits, float font,
                                 uint16_t fontWord);
float InputLineNumberBaseline(Ctx* cx, float font, uint16_t fontWord,
                              float lineH);
El* InputRenderLineNumber(Ctx* cx, int number, Rgba color,
                          const EditorLineNumberLayout& layout, float lineH);

// gpui_base::input::InputEditorStyle. The base draws the text, the selection
// and the caret; what they look like is pushed in by the themed layer above
// it, the way Rust calls state.set_editor_style(...) before rendering.
inline bool InputSpanStyleEqual(const TextSpan& a, const TextSpan& b) {
    return RgbaEq(a.color, b.color) && RgbaEq(a.bg, b.bg) &&
           a.underline == b.underline && a.wavy == b.wavy &&
           a.fontWeight == b.fontWeight && a.fontStyle == b.fontStyle &&
           RgbaEq(a.underlineColor, b.underlineColor) &&
           a.underlineThickness == b.underlineThickness &&
           a.strikeThickness == b.strikeThickness && a.fadeOut == b.fadeOut;
}

struct InputEditorStyle {
    Rgba foreground = {0, 0, 0, 0};
    Rgba mutedForeground = {0, 0, 0, 0};
    // show_whitespaces. Unset keeps the muted foreground, which is what
    // Rust uses when editor.invisible is absent.
    bool hasWhitespace = false;
    Rgba whitespace = {0, 0, 0, 0};
    Rgba caret = {0, 0, 0, 0};
    Rgba selection = {0, 0, 0, 0};
    float fontSize = 12;
    // Editor::font_family(cx.theme().mono_font_family): a code editor draws
    // its rows, and its gutter, in the theme's monospace family.
    bool mono = false;
    // The family itself, as FontFamilyIntern's id: 0 leaves the platform's
    // default face for `mono`. Rust's Editor names theme.mono_font_family
    // unless a caller's `.font_family(..)` refines over it.
    uint8_t fontFamily = 0;
    // A masked field draws one bullet per character, and text_center /
    // text_right move the run inside the field. Both also live on the state;
    // either one turning it on is enough.
    bool mask = false;
    int align = 0;
    // highlight_styles: how the installed InputHighlighter's capture names
    // resolve to colours. The themed layer projects it, the element passes
    // it into styles(), and base itself interprets nothing — the shape
    // highlighting.rs gives the resolver.
    HighlightStyleResolver highlightStyles = {};
    // The decoration runs over the whole document, in order, as UTF-8
    // offsets into it: semantic tokens and an editor's TextDecorations both
    // arrive this way, and the element lays them over what the highlighter
    // answers for the visible range. The rows slice what falls inside them
    // out of the composed list, so a run may span more than one.
    const TextSpan* spans = nullptr;
    int nSpans = 0;
    // The search matches over the whole document, in order, as UTF-8 offsets
    // — `search_session.matcher.matched_ranges()`. The rows slice what falls
    // inside them out of it, the way they do the highlighted runs. Empty
    // while the find bar is closed, which is when Rust builds no paths.
    const Selection* matches = nullptr;
    int nMatches = 0;
    // Which of them is the one the panel is on, painted in its own colour so
    // it stands out from the rest. -1 for none.
    int currentMatch = -1;
    // Spelled out rather than left at `{}`: an Rgba defaults to opaque, so a
    // style that names none of these would paint an opaque black wash over
    // the caret's row -- which is what an editor built without `.active_line`
    // did.
    Rgba matchBg = {0, 0, 0, 0};
    Rgba currentMatchBg = {0, 0, 0, 0};
    // The editor surface covers the existing text underneath the first line
    // of an inline completion. The base theme supplies the default surface.
    Rgba background = {0, 0, 0, 0};
    Rgba border = {0, 0, 0, 0};
    // The colour a symbol takes while the shortcut modifier is held over it
    // and the definition provider has somewhere to go. Rust reads `link_text`
    // out of the *highlight* theme; this tree's scanner palette has no such
    // entry, so the themed layer passes the UI theme's link colour.
    Rgba linkText = {0, 0, 0, 0};
    // EditorStyle::diagnostics: what each severity underlines in. All four
    // transparent is an editor that draws none, which is every field that is
    // not a code editor.
    DiagnosticColors diagnostics = {};
    // Editor's active-line wash and its indent guides. Alpha 0 and 0 are off,
    // which is what a plain textarea wants.
    Rgba activeLine = {0, 0, 0, 0};
    // How far left of the rows the active-line wash reaches: the editor's
    // left padding, which upstream's wash covers as well as the gutter.
    float activeLineBleedL = 0;
    Rgba indentGuide = {0, 0, 0, 0};
    Rgba activeIndentGuide = {0, 0, 0, 0};
    // How many columns an indent guide stands every, which is the language's
    // tab size.
    int indentWidth = 4;
    EditorLineNumberRenderer lineNumbers = {};
    // What the gutter's fold buttons are called: an icon with no text would
    // read as a bare "button" for every foldable block. Rust names them in
    // the fold_icon_renderer its themed layer installs.
    Str foldLabel = {};
    Str unfoldLabel = {};
    bool measureAutoGrow = false;
};

// Fill only colours the caller left unset. Keeping the projected style as
// the input to every call lets a palette change take effect immediately.
InputEditorStyle InputEditorStyleResolve(const InputEditorStyle& projected,
                                         const SemanticThemeTokens& tokens);

struct Input {
    static El* New(Ctx* cx, InputState* state);
    static El* New(Ctx* cx, InputState* state, const InputEditorStyle& style);
};

struct Textarea {
    static El* New(Ctx* cx, InputState* state);
    static El* New(Ctx* cx, InputState* state, const InputEditorStyle& style,
                   bool lineNumbers = false);
};

struct Editor {
    static El* New(Ctx* cx, InputState* state);
    static El* New(Ctx* cx, InputState* state, const InputEditorStyle& style);
};

// element.rs's prepaint geometry, read back after the frame that laid it out
// — what Rust's tests ask of `last_layout`. Each answers from the rows the
// multi-line element painted in `win`'s last finished frame and answers
// nothing (0, false) when it painted none there.
//
// The visible, unfolded rows in order, as their buffer ranges without the
// newline: layout.visible_line_byte_offsets with each line's len().
int InputLastPaintedRows(const InputState* s, const Window* win, Selection* out,
                         int cap);
// The shaped byte window within a long line in the last painted frame.
bool InputLastWindowedLine(const InputState* s, const Window* win, int start,
                           Selection* shaped);
// layout_range_corners: the corners `range` takes through those rows, one
// per visual row it touches, a line's newline as a space-wide cell. 0 when
// none of it is visible — Rust's None.
int InputLastRangeCorners(const InputState* s, Window* win, Selection range,
                          Vec<RangeCorners>* out);
// layout_range_decorations: how many fill and frame paths the last frame
// built for the visible decorations.
bool InputLastRangeDecorationPaths(const InputState* s, const Window* win,
                                   int* fills, int* frames);
// line_and_position_for_offset, in window coordinates: the top-left of the
// caret before `offset` as the last finished frame laid it out. False when
// the offset's row was not laid out (scrolled out of the built band) or
// nothing has been painted yet.
bool InputLastCaretPoint(const InputState* s, Window* win, int offset,
                         Point* out);
// prepaint_caret_geometry: the same for the frame being laid out, once the
// editor's own box has been. False when that frame built no row for `offset`.
bool InputPrepaintCaretPoint(const InputState* s, Window* win, int offset,
                             Point* out);
// is_text_visible: whether the text at `position` in that frame is in the
// editor and not behind its gutter.
bool InputPrepaintTextVisible(const InputState* s, Point position);
// range_to_bounds: the box `range` takes from the caret before its start to
// the caret before its end, one line tall, as the last finished frame laid
// it out. An inline token's range is its chip. False when either end was not
// laid out.
bool InputRangeToBounds(const InputState* s, Window* win, Selection range,
                        Bounds* out);
// IME candidate geometry is anchored to the start's visual row and has
// at least one pixel of width, including at a collapsed line-end caret.
bool InputImeCandidateBounds(const InputState* s, Window* win, Selection range,
                             Bounds* out);
// NSTextInputClient's character_index_for_point. The point is in window
// coordinates and the result is a UTF-16 offset, or -1 outside a glyph.
int InputCharacterIndexForPoint(const InputState* s, Window* win, Point at);
// Horizontal distance from the content area's left edge to unscrolled,
// left-aligned source text in the last multiline layout. Includes the
// gutter and its gaps. False before the first layout.
bool InputTextOriginOffset(const InputState* s, float* out);
// last_layout.lines[..].wrapped_lines: every visual row the last frame
// painted, in order. `text` is where the row's run landed and `width` its
// shaped width; a continuation row's run starts its line's wrap_indent to
// the right of the first row's.
struct InputPaintedVisualRow {
    int start = 0; // buffer offset of the row's first byte
    int len = 0;
    int lineStart = 0; // the logical line's
    int lineLen = 0;
    bool lastOfLine = false;
    Bounds text = {};
    float width = 0;
};
int InputLastVisualRows(const InputState* s, Window* win,
                        InputPaintedVisualRow* out, int cap);
// The bracket outlines the last frame painted, in document order: fills up to
// `cap` and answers how many there are.
int InputLastBracketOutlines(const InputState* s, const Window* win,
                             Bounds* out, int cap);
// The active-line quad the last frame painted under the caret's line, gutter
// and the editor's left padding included. False when it painted none.
bool InputLastActiveLine(const InputState* s, const Window* win, Bounds* out);
bool InputLastTextMask(const InputState* s, const Window* win, Bounds* out);

// Where the background of a completion's line below the caret is painted.
Bounds InputInlineCompletionLineBounds(Bounds line, Bounds view);
struct LineDecorationBackground {
    int row = 0;
    Bounds bounds = {};
    Rgba color = {};
};
int InputLastLineDecorationBackgrounds(const InputState* s, const Window* win,
                                       LineDecorationBackground* out, int cap);

// ─── soft wrap (display_map/text_wrapper.rs) ─────────────────────────────

// TextWrapper::on_layout_changed and set_font: the rows every line wraps to
// at `width` (0 wraps nothing) in `fontSize` and `fontWord`, rebuilt only
// when one of those, the document or the wrapping indent moved. `ctx`
// measures the characters; without one a character not measured before is
// estimated. The editor element calls it every frame with the text column it
// last laid out; a test calls it to wrap without drawing.
void InputUpdateWrapMap(InputState* s, PaintCtx* ctx, float width,
                        float fontSize, uint16_t fontWord);
// TextWrapper::begin_wrap_width and begin_font: the same, but a new width or
// font leaves the lines whose breaks may change to InputWrapStaleLines. Until
// then they keep their rows, which stand as estimates; a text never wrapped
// gets rows estimated from the length of its lines. A font change on text
// that is not wrapped, or has had no layout yet, wraps at once.
void InputBeginWrapWidth(InputState* s, PaintCtx* ctx, float width,
                         float fontSize, uint16_t fontWord);
// has_stale_rows / has_stale_rows_in: whether some line, or some line of
// `lines`, still waits to be wrapped at the current width and font.
bool InputHasStaleWrapLines(const InputState* s);
bool InputHasStaleWrapLinesIn(const InputState* s, Selection lines);
// wrap_stale_rows: wrap the lines of `lines` that wait, in order, until
// TimeNow passes `deadline` (negative for none), one line at least. Returns
// the line to continue from: `lines.end` once none of them waits.
int InputWrapStaleLines(InputState* s, PaintCtx* ctx, Selection lines,
                        double deadline = -1);
// element.rs WRAP_BUDGET, in seconds, and what it was. Tests set 0 to wrap one
// line off screen per frame.
double InputSetWrapBudget(double seconds);
// InputState::display_map, on every text mode. Queries cover the full
// buffer and account for wrap rows, folds and editor spacers.
// After a wrap width or font change, layout wraps the lines on screen at once
// and the others over the next frames. Until a line is wrapped its rows are an
// estimate, so the counts can change on the frames that follow, each time with
// a new version. An auto-grow field wraps every line at once.
// Before the first layout the count can be 0; prepared empty text has one
// row. The count is content, not the row limit or the viewport. Text is
// prepared during layout or by InputPrewrap.
struct InputDisplayMapRef {
    const InputState* state = nullptr;
};
InputDisplayMapRef InputDisplayMap(const InputState* s);
// DisplayMap::wrap_row_count: the rows the scroll height uses. 0 until a
// layout or InputPrewrap has prepared them. Folded rows still count. A
// laid-out editor whose soft wrap never built the map still has one row
// per logical line.
int InputWrapRowCount(InputDisplayMapRef map);
// DiagnosticSet::push: insert the diagnostic where it stands in the text,
// after those that start at the same offset.
void InputPushDiagnostic(InputState* s, const Diagnostic& diagnostic);
// TextWrapper::longest_row: the first buffer line with the most bytes.
int InputLongestRow(const InputState* s);
void InputAutoGrowCatchUp(InputState* s, PaintCtx* ctx);
// Prepare cached wrap rows for the current text style before sizing a field.
void InputAutoGrowPrepare(Ctx* cx, InputState* s,
                          const InputEditorStyle& style);
// Compare versions for equality on the same map. Edits, rewrapping and
// folding invalidate cached row mappings. Scrolling and ghost lines do not.
uint64_t InputDisplayMapVersion(InputDisplayMapRef map);
int InputDisplayRowCount(InputDisplayMapRef map);
// Half-open range of text rows. Returns false for hidden or missing lines.
bool InputBufferLineDisplayRows(InputDisplayMapRef map, int line,
                                Selection* rows);
int InputBufferLineDisplayRow(InputDisplayMapRef map, int line);
// The first buffer line after `line` that no fold hides, the line count when
// there is none. Goes straight past a fold, however long.
int InputNextVisibleLine(InputDisplayMapRef map, int line);
int InputDisplayRowBufferLine(InputDisplayMapRef map, int row);
bool InputIsSpacerRow(InputDisplayMapRef map, int row);
DisplayPoint InputBufferToDisplayPoint(InputDisplayMapRef map,
                                       BufferPoint point);
BufferPoint InputDisplayToBufferPoint(InputDisplayMapRef map,
                                      DisplayPoint point);
// Byte offset to its display row. At a wrap boundary, line-end affinity
// picks the preceding row. Hidden text resolves to the nearest visible row.
int InputOffsetToDisplayRow(InputDisplayMapRef map, int offset,
                            bool lineEndAffinity = false);
// Byte column to a source offset, clamped to the end of the display row.
// A spacer uses the adjacent text row of the line it belongs to.
int InputDisplayRowColumnToOffset(InputDisplayMapRef map, int row, int column);
// InputState::prewrap, on every text mode. `width` is the text area: the
// field's width less its padding, and less the line-number gutter when an
// editor shows line numbers. Before the first layout this wraps a little
// short of it, with the state's soft wrap and wrapping indent, so
// wrap_row_count is known on the first frame. The font must be the field's
// text style. Once the column has been laid out this does nothing.
void InputPrewrap(InputState* s, PaintCtx* ctx, float fontSize,
                  uint16_t fontWord, float width);
// The rows of logical line `line`, as byte offsets into it (row 0's is 0),
// and the continuation rows' indent. One row when nothing wraps.
int InputWrapRows(const InputState* s, int line, const int** starts,
                  float* indent);
// InputState::set_wrapping_indent.
void InputSetWrappingIndent(InputState* s, App* app, Window* win,
                            WrappingIndent indent);

// ─── touch selection (input/base/touch.rs) ───────────────────────────────
//
// A long press selects the word under the finger and keeps following the
// finger while it stays down, like the double-click-and-drag it stands in
// for. Releasing opens the edit menu; from then on the selection carries a
// handle at each end, which drags through InputBeginEdgeDrag. The touch
// selection remembers the range it made: as soon as the selection is
// something else — the caret moved, text was typed, a cursor was added — the
// handles and the menu are gone without anyone hiding them.

// touch_selection(): the live touch selection, laid out for the handles and
// the edit menu from what `win` last painted. False when it has since become
// something else or nothing is laid out.
bool InputTouchSelection(const InputState* s, Window* win,
                         TouchSelectionSnapshot* out);
// keep_touch_selection: the current selection becomes a touch selection with
// its menu open — a double tap's word.
void InputKeepTouchSelection(InputState* s, App* app, Window* win);
// dismiss_touch_selection: the handles and the menu go.
void InputDismissTouchSelection(InputState* s, App* app, Window* win);
// close_edit_menu: the menu closes; the selection keeps its handles.
void InputCloseEditMenu(InputState* s, App* app, Window* win);
// reopen_edit_menu_at: a tap inside the touch selection brings its menu
// back. True when it did.
bool InputReopenEditMenuAt(InputState* s, App* app, Window* win, Point at);
// edit_menu_on_scroll: a scrolling finger steps the menu aside, and lifting
// it brings the menu back over the handles.
void InputEditMenuOnScroll(InputState* s, App* app, Window* win,
                           TouchPhase phase);
// select_all_from_edit_menu: Select All, keeping a live touch selection's
// handles and menu over the new range.
void InputSelectAllFromEditMenu(InputState* s, App* app, Window* win);
// on_long_press: one phase of a long press inside the field. True when the
// field claimed it; the window then routes the gesture's moves and release
// here even after the finger leaves the field.
bool InputOnLongPress(InputState* s, App* app, Window* win,
                      const LongPressEvent& event);
// begin/update/end_edge_drag: one end of the touch selection follows the
// finger while the other stays put. Dragging an end past the other swaps
// them, and the finger keeps the handle that became the other one.
void InputBeginEdgeDrag(InputState* s, App* app, Window* win,
                        SelectionEdge edge, Point finger);
void InputUpdateEdgeDrag(InputState* s, App* app, Window* win, Point finger);
// extend_edge_drag_to: the dragged end to the text at `position` (already
// moved off the finger by the drag's offset). What the frame's auto-scroll
// tick re-runs while the content scrolls under a held handle.
void InputExtendEdgeDragTo(InputState* s, App* app, Window* win,
                           Point position);
void InputEndEdgeDrag(InputState* s, App* app, Window* win);
// Rust's #[cfg(test)] is_edit_menu_open / touch_selection_range.
bool InputIsEditMenuOpen(const InputState* s);
bool InputTouchSelectionRange(const InputState* s, Selection* out);
// What a masked field shows for `text`: one bullet (U+2022) per character,
// not per byte, in `a`.
Str InputMaskedText(Arena* a, Str text);
} // namespace gpui
#endif // GPUI_BASE_INPUT_H_
