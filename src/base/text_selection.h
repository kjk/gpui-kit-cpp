#ifndef GPUI_BASE_TEXT_SELECTION_H_
#define GPUI_BASE_TEXT_SELECTION_H_
/* Unstyled selectable text host — crates/base/src/text_selection.rs */

#include "gpui/gpui.h"
#include "base/touch_selection.h"

namespace gpui {

struct TouchHandleHitbox {
    SelectionEdge edge = SelectionEdge::Start;
    Bounds bounds = {};
};

struct TouchHandleLayout {
    Vec<TouchHandleHitbox> hitboxes;
    ~TouchHandleLayout() { VecReset(hitboxes); }
};

struct TextSelectionScopeId {
    uint64_t raw = 0;

    static TextSelectionScopeId New();
    static TextSelectionScopeId FromRaw(uint64_t value) { return {value}; }
    uint64_t Value() const { return raw; }
    int RuntimeScope() const { return (int)(raw & 0x7fffffffU); }
};

inline bool operator==(TextSelectionScopeId a, TextSelectionScopeId b) {
    return a.raw == b.raw;
}
inline bool operator!=(TextSelectionScopeId a, TextSelectionScopeId b) {
    return !(a == b);
}

struct TextSelectionContentKey {
    uint64_t raw = 0;

    static TextSelectionContentKey New(uint64_t value) { return {value}; }
    uint64_t Value() const { return raw; }
};

inline bool operator==(TextSelectionContentKey a, TextSelectionContentKey b) {
    return a.raw == b.raw;
}

enum class TextSelectionCoverage : uint8_t {
    Bounded,
    FromStart,
    ToEnd,
    Full
};

struct TextSelectionEndpoint {
    EntityId entity = {};
    Point point = {};
    TextSelectionContentKey contentKey = {};
    bool hasEntity = false;
    bool hasContentKey = false;

    static TextSelectionEndpoint New(EntityId entity, Point point);
    static TextSelectionEndpoint At(Point point);
    TextSelectionEndpoint WithContentKey(TextSelectionContentKey value) const;
    EntityId Entity() const { return entity; }
    Point ContentPoint() const { return point; }
};

struct TextSelectionWindowPoints {
    Point anchor = {};
    Point cursor = {};

    static TextSelectionWindowPoints New(Point anchor, Point cursor) {
        return {anchor, cursor};
    }
    Point Anchor() const { return anchor; }
    Point Cursor() const { return cursor; }
};

struct TextSelectionSnapshot {
    TextSelectionEndpoint anchor = {};
    TextSelectionEndpoint cursor = {};
    TextSelectionWindowPoints windowPoints = {};
    TextSelectionCoverage coverage = TextSelectionCoverage::Bounded;
    bool selecting = false;
    bool hasWindowPoints = false;

    static TextSelectionSnapshot New(TextSelectionEndpoint anchor,
                                     TextSelectionEndpoint cursor);
    TextSelectionSnapshot WithSelecting(bool value) const;
    TextSelectionSnapshot WithWindowPoints(
        TextSelectionWindowPoints value) const;
    TextSelectionSnapshot WithCoverage(TextSelectionCoverage value) const;
    TextSelectionEndpoint Anchor() const { return anchor; }
    TextSelectionEndpoint Cursor() const { return cursor; }
    bool IsSelecting() const { return selecting; }
    TextSelectionCoverage Coverage() const { return coverage; }
};

// GPUI's Hitbox is retained by the source registration. This runtime rebuilds
// hit testing each frame, so its bounds are the durable part of that value.
struct TextSelectionRegistration {
    Bounds hitbox = {};
    Bounds bounds = {};
    Point scrollOffset = {};
    TextSelectionScopeId scope = {};
    uint64_t documentOrder = 0;
    const Bounds* textBounds = nullptr;
    int textBoundsCount = 0;
    bool selfScroll = false;

    static TextSelectionRegistration New(Bounds hitbox, Bounds bounds);
    TextSelectionRegistration WithScrollOffset(Point value) const;
    TextSelectionRegistration WithScope(TextSelectionScopeId value) const;
    TextSelectionRegistration WithDocumentOrder(uint64_t value) const;
    TextSelectionRegistration WithTextBounds(const Bounds* values,
                                             int count) const;
    // A participant with its own scroll offset receives AutoScroll events.
    // Otherwise the window scrolls the viewport that obscures its text.
    TextSelectionRegistration WithSelfScroll(bool value = true) const;
};

// TextLayout is reference-counted by the paint backend. A run borrows it for
// the call to UpdateRuns; the handle takes its own reference when retaining
// the source run list.
struct TextSelectionRun {
    uint64_t documentOrder = 0;
    Str text = {};
    TextLayout* layout = nullptr;
    Bounds bounds = {};

    static TextSelectionRun New(Str text, TextLayout* layout, Bounds bounds);
    TextSelectionRun WithDocumentOrder(uint64_t value) const;
};

struct TextSelectionRange {
    int start = 0;
    int end = 0;
    bool selected = false;
};

// How a selection band between two window points relates to the rows of one
// run, given the top of its first row and the bottom of its last: it misses
// all of them, covers all of them with neither endpoint on any row, or has to
// be decided character by character (selection_range_for_run's fast paths).
enum class TextSelectionBand {
    Misses,
    Covers,
    Partial
};
TextSelectionBand TextSelectionBandFor(float rowsTop, float rowsBottom,
                                       Point selectionStart,
                                       Point selectionEnd);

struct TextSelectionProjection {
    Vec<TextSelectionRange> ranges;
    bool active = false;

    int Len() const { return len(ranges); }
    const TextSelectionRange* Ranges() const { return ranges.els; }
    bool IsActive() const { return active; }
    void Reset() { VecReset(ranges); }
};

enum class TextSelectionEventKind : uint8_t {
    SelectionChanged,
    AutoScroll,
    Cleared
};

// Rust's TextSelectionEvent is a payload enum. The POD projection keeps the
// discriminator and both optional payloads adjacent.
struct TextSelectionEvent {
    TextSelectionEventKind kind = TextSelectionEventKind::SelectionChanged;
    TextSelectionSnapshot snapshot = {};
    float autoScroll = 0;
    bool hasSnapshot = false;
    bool hasAutoScroll = false;
};

using TextSelectionFocusFn = void (*)(void* user, Window* window, App* app);
using TextSelectionClearFn = void (*)(void* user, App* app);
using TextSelectionCopyFn = int (*)(void* user, App* app, char* out, int cap);
using TextSelectionContentKeyFn = bool (*)(void* user, Point point,
                                           const App* app,
                                           TextSelectionContentKey* out);

struct TextSelectionParticipantState;

template <>
struct EventEmitter<TextSelectionParticipantState, TextSelectionEvent> {};

struct TextSelectionHandle {
    gpui::Entity<TextSelectionParticipantState> state = {};

    static TextSelectionHandle New(Str fallbackCopyText, App* app);
    EntityId Entity() const { return state.id; }
    bool Snapshot(const App* app, TextSelectionSnapshot* out) const;
    void SetFallbackCopyText(Str text, App* app) const;
    void SetLocalSelection(bool active, App* app) const;
    bool HasLocalSelection(const App* app) const;
    void Register(TextSelectionRegistration registration, Window* window,
                  App* app) const;
    TextSelectionProjection UpdateRuns(const TextSelectionRun* runs, int count,
                                       App* app) const;
    Subscription RefreshWindowOnChange(App* app) const;
    void FocusWith(TextSelectionFocusFn fn, void* user, App* app) const;
    void ClearWith(TextSelectionClearFn fn, void* user, App* app) const;
    void CopyWith(TextSelectionCopyFn fn, void* user, App* app) const;
    void ResolveContentKeyWith(TextSelectionContentKeyFn fn, void* user,
                               App* app) const;

    template <typename S>
    Subscription Subscribe(Ctx* cx,
                           void (*fn)(S*, Ctx*,
                                      const TextSelectionEvent*)) const {
        return gpui::Subscribe(cx, state, fn);
    }
};

// project_ranges: what `snapshot` selects in each run, in the order given.
// Null is no selection (inactive, nothing selected); a snapshot without
// window points is active and selects nothing. What UpdateRuns projects.
TextSelectionProjection TextSelectionProjectRanges(
    const TextSelectionSnapshot* snapshot, const TextSelectionRun* runs,
    int count);
// The participant's own set_snapshot: replace the snapshot it projects (null
// clears it) and say so with SelectionChanged when it changed. The window's
// gesture is what normally calls it.
void TextSelectionHandleSetSnapshot(const TextSelectionHandle& handle, App* app,
                                    const TextSelectionSnapshot* snapshot);

// Rust's did_hit_text, which is the rule the whole module's mouse handling
// turns on: a gesture that never touched a glyph publishes nothing and copies
// nothing, however far it dragged. `blank_only_drag_never_publishes_or_copies_
// selection` is the case that pins it.
//
// It is sticky in both directions, and that is the point. A press in the
// margin still begins a gesture, so dragging from beside a paragraph into it
// selects — Rust sets the flag from `anchor.inside_text || endpoint.inside_
// text` and then ORs every move into it. And once any point has landed on
// text the selection stands even as the pointer wanders back off, because the
// flag is never cleared mid-gesture.
struct TextSelectionGesture {
    bool selecting = false;
    bool didHitText = false;
};

// The press. `insideText` is whether it landed on a glyph rather than in the
// space around one.
void TextSelectionBegin(TextSelectionGesture* g, bool insideText);
// A move during the drag.
void TextSelectionExtend(TextSelectionGesture* g, bool insideText);
// The release. The flag outlives the gesture, so what was selected can still
// be copied afterwards.
void TextSelectionEnd(TextSelectionGesture* g);
// Whether there is a selection to show or copy at all.
bool TextSelectionPublishes(const TextSelectionGesture* g);
// A press that starts something else — a click on a control, or one that
// dismissed an overlay — drops the gesture and what it had.
void TextSelectionClear(TextSelectionGesture* g);

struct TextSelection {
    // Compatibility constructor retained for the older root code.
    static El* New(Ctx* cx, Str id, int clickId = 0);
    static int SelectedText(Window* window, App* app, char* out, int cap);
    static bool HasSelection(Window* window, const App* app);
    static void Clear(Window* window, App* app);
    static void ClearForWindow(Window* window, App* app);
    static void End(Window* window, App* app);
    static void ActivateScope(TextSelectionScopeId scope, Window* window,
                              App* app);
};

struct TextSelectionLayerPrepaintState {
    WindowSelection* selection = nullptr;
};

struct TextSelectionLayer {
    static El* New(Ctx* cx);
};

// pub(crate) text_selection_scope: `element` and everything under it paint
// with `scope` as the window's current selection scope, so the runs in it
// select only with each other. A run under no scope falls back to the focus
// trap it is in.
El* TextSelectionScope(El* element, TextSelectionScopeId scope);

// current_text_selection_scope: the innermost scope painting now in `win`.
// False outside every one -- Rust's None.
bool CurrentTextSelectionScope(const Window* win, TextSelectionScopeId* out);

// push_text_selection_scope / pop_text_selection_scope as a guard: `scope`
// is the window's current one for as long as the guard lives, and it is
// popped however the block it guards is left -- what Rust's catch_unwind
// around the callback is for.
struct TextSelectionScopeGuard {
    Window* win = nullptr;

    TextSelectionScopeGuard(Window* window, TextSelectionScopeId scope);
    ~TextSelectionScopeGuard();
    TextSelectionScopeGuard(const TextSelectionScopeGuard&) = delete;
    TextSelectionScopeGuard& operator=(const TextSelectionScopeGuard&) = delete;
};

// with_text_selection_scope.
template <typename F>
auto WithTextSelectionScope(Window* win, TextSelectionScopeId scope, F&& fn)
    -> decltype(fn()) {
    TextSelectionScopeGuard guard(win, scope);
    return fn();
}

// ─── the window's selection ───────────────────────────────────────────────
//
// WindowSelectionState. Rust keeps one per window in a global keyed by
// WindowId: every selectable run registers with it as it paints, and the
// window's own mouse handlers — not the application's — drive the gesture,
// so a drag runs from a paragraph into the one below it without either of
// them knowing about the other. Here the registrations are the `TextHit`s
// the frame already collects, and the endpoints are offsets into that same
// document order, so this is the state and the handlers around it.
struct TouchSelectionSource {
    EntityId entity;
    // A null output only tests whether this source still has a selection.
    bool (*snapshot)(void*, const Window*, TouchSelectionSnapshot*);
    SelectionEdge (*extend)(void*, Window*, SelectionEdge, Point);
    void (*clear)(void*, Window*);
    Str (*copy)(void*, Window*, Arena*);
    void (*endDrag)(void*, Window*);
};

// Preserve Markdown caret positions across frames that regroup or omit runs.
struct TextSelectionSourcePoint {
    int source = -1;
    int entityEnd = -1;
    int entityByte = 0;
    int block = -1;
    int blockByte = 0;
};

enum class TextSelectionDeferredGesture : uint8_t {
    None,
    ExtendCell,
    Drag,
};

struct TextSelectionReflow {
    EntityId owner = {};
    uint64_t replacement = 0;
    // Only set when the moving endpoint belongs to a different document.
    EntityId cursorOwner = {};
    uint64_t cursorReplacement = 0;
    int scope = 0;
    int containment = 0;
    int offsets[2] = {-1, -1};
    TextSelectionSourcePoint endpoints[2];
    Bounds bounds[2];
    TextSelectionSourcePoint unit[2];
    bool virtualDrag = false;
    // Pointer input received while the relevant block has no painted geometry.
    Point deferredPoint = {};
    TextSelectionDeferredGesture deferredGesture =
        TextSelectionDeferredGesture::None;
};

struct TextSelectionCopyProjection {
    EntityId owner = {};
    TextSelectionSourcePoint endpoints[2];
    uint64_t revision = 0;
    uint64_t selectionRevision = 0;
    Str plain;
    Str source;
    bool virtualRange = false;
    bool mixedStyles = false;
    int sourceStart = -1;
    int sourceEnd = -1;
};

// The pieces on either side of a fixed endpoint, reconstructed while its
// block is laid out. Offscreen drags can join these to a newly hit endpoint.
struct TextSelectionAnchorCopy {
    EntityId owner = {};
    uint64_t revision = 0;
    uint64_t selectionRevision = 0;
    TextSelectionSourcePoint point;
    Str plain[2];
    Str source[2];
    int sourceStart[2] = {-1, -1};
    int sourceEnd[2] = {-1, -1};
};

// What a row of text copies as.
struct TextSelectionRowText {
    Str plain;
    Str source;
};

// text_selection/scrolled_out.rs: a row of text, by the element that draws
// it. Kept after it scrolled out of a virtual list, with its text.
struct TextSelectionKeptRow {
    // A TextView's state, which is the row whatever else it holds.
    EntityId owner = {};
    uint32_t path = 0;
    uint64_t hash = 0;
    int scope = 0;
    int containment = 0;
    Bounds bounds;
    // The box of its elements, as wide as their lines.
    Bounds box;
    // What clips it: the viewport of its list.
    Bounds viewport;
    // The elements with ids around it, the innermost ones, and how many there
    // are in all. For a row out of view `listDepth` is how many it shares with
    // the rows of its list.
    uint32_t ids[16] = {};
    int idDepth = 0;
    int listDepth = 0;
    // Offsets into the painted runs. For a row out of view `start` is where
    // the rows still drawn of its list begin or end.
    int start = 0;
    int end = 0;
    // Whether anything tells it apart from the other rows.
    bool known = false;
    bool matched = false;
    bool selected = false;
    bool copied = false;
    // Whether it comes before the rows in view, and its place among the
    // others out of view.
    bool leads = false;
    int64_t order = 0;
    // The ends of the selection in it, the anchor first.
    bool holds[2] = {};
    int local[2] = {};
    // The ends level with its text, which cut it, wherever they are.
    bool cut[2] = {};
    SelectionFormat format = SelectionFormat::Plain;
    TextSelectionRowText whole;
    TextSelectionRowText between;
    TextSelectionRowText before[2];
    TextSelectionRowText after[2];
};

// Where an end of the selection is, for the rows out of view.
struct TextSelectionRowsEnd {
    Point point;
    // Where the text it is in shows, or left the view, and what clips that.
    Bounds place;
    Bounds viewport;
    // It is in no text, and only counted to the one before it.
    bool blank = false;
};

struct TextSelectionRows {
    // The rows out of view.
    Vec<TextSelectionKeptRow> kept;
    // Those drawn in the last frame, while the next is made.
    Vec<TextSelectionKeptRow> before;
    TextSelectionRowsEnd ends[2];
    // From the start of the first text the selection reaches to the end of
    // the last, of those drawn.
    SelRange covered;
    int64_t leadOrder = 0;
    int64_t trailOrder = 0;
    double scrolledAt = 0;
    bool scrolled = false;
    bool following = false;
    // The drag passed a row that could not be followed out of view.
    bool dragLostRow = false;
};

//
// The runtime calls the three gestures and TextSelectionApply; an
// application only has to say `Selectable()` on the text.
struct WindowSelection {
    TextSelectionGesture gesture;
    uint64_t settledRevision = 0;
    Point settledPosition = {};
    bool settledMultiClick = false;
    // SelectionEndpoint::anchor / cursor, as document offsets. -1 is none.
    int anchor = -1;
    int cursor = -1;
    // A source range awaiting projection because an endpoint didn't paint.
    TextSelectionReflow pendingReflow;
    TextSelectionCopyProjection copyProjection;
    TextSelectionAnchorCopy anchorCopies[4];
    TextSelectionRows rows;
    // A TextView's explicit Select All owns the document as its runs move.
    EntityId selectAllOwner = {};
    // TextSelectionScopeId: the trap the gesture began in. Extending stays
    // inside it, and so does what gets painted and copied.
    int scope = 0;
    int containment = 0;
    TextSelectionScopeId activeScope = {};
    Point anchorPoint = {};
    Point cursorPoint = {};
    // Whether the box of the text an end is in contains it (Rust's
    // SelectionEndpoint::inside), the anchor first.
    bool endInside[2] = {true, true};
    bool hasWindowPoints = false;
    // What the points take of the painted text where that is not all of it
    // between the offsets.
    Vec<SelRange> ranges;
    bool hasRanges = false;
    // What Rust's anchor SelectionEndpoint remembers beside its offset:
    // whether it landed on text, which a shift-click's did_hit_text starts
    // from, and the participant it resolved to, so an extension from an
    // anchor whose participant has since been swept starts afresh instead.
    bool anchorInsideText = false;
    bool anchorFollowsText = false;
    EntityId anchorParticipant = {};
    AutoScroll autoScroll;
    Point autoScrollPointer = {};
    Bounds autoScrollLastBounds = {};
    Point autoScrollLastOffset = {};
    int autoScrollStalled = 0;
    bool autoScrollRelayout = false;
    // The table cell the anchor landed in. A later move stays inside it.
    bool hasAnchorCell = false;
    Bounds anchorCell = {};
    bool publishing = false;
    bool clearing = false;
    uint64_t frameGeneration = 0;
    // The frame a TextSelectionLayer last rendered in, plus one: 0 is never.
    // Rust's state lives in the layer element's keyed state, so it exists
    // while a layer keeps rendering (WindowSelectionLayerLive).
    uint64_t layerFrame = 0;
    // Stable handles registered in this window. The participant state owns
    // its frame geometry; this list only lets window gestures publish events.
    Vec<EntityId> participants;
    // The fallback for copy outside a single TextView.
    SelectionFormat format = SelectionFormat::Plain;
    // The selection a long press left: handles and an edit menu. Cleared
    // when the selection is moved by anything other than the gesture.
    bool touchActive = false;
    // Last completed frame's caret boxes, used while building the edit menu.
    TouchSelectionSnapshot touchGeometry;
    int touchGeometryStart = -1;
    int touchGeometryEnd = -1;
    bool touchMenuOpen = false;
    TouchEdgeDrag touchEdgeDrag = {};
    bool hasTouchEdgeDrag = false;
    TouchSelectionSource touchSource = {};
    uint64_t touchSourceFrame = 0;
    SelectionEdge touchSourceEdge = SelectionEdge::End;
    Bounds touchUi = {};
    bool hasTouchUi = false;
    bool touchUiThisFrame = false;
    // The word or line a double or triple click selected (Rust's
    // SelectionUnit). A drag and a later shift-click extend by that unit,
    // and the unit stays selected whichever way the pointer goes. A plain
    // click drops it. Offsets are into the painted runs.
    bool unitHeld = false;
    int unitClickCount = 0;
    int unitStart = 0;
    int unitEnd = 0;
};

// The live touch selection, for handles and the edit menu. False when there
// is no touch selection (pointer selection, or nothing selected).
bool WindowSelectionTouchSnapshot(Window* win, TouchSelectionSnapshot* out);
void WindowSelectionPaintTouchHandles(PaintCtx* paint, EntityId owner,
                                      Rgba color);
void WindowSelectionBeginTouchEdgeDrag(Window* win, SelectionEdge edge,
                                       Bounds caret, Point finger);
void WindowSelectionAttachTouchSource(Window* win, TouchSelectionSource source);
void WindowSelectionTouchSourcePainted(Window* win, EntityId source);
void WindowSelectionCloseEditMenu(Window* win);
void WindowSelectionRegisterTouchUi(Window* win, Bounds bounds);
bool WindowSelectionTouchUiContains(const Window* win, Point at);
bool WindowKeepsTextSelectionAt(Window* win, Point at);

// The window's selection, made on first use.
WindowSelection* WindowSelectionOf(Window* win);
void WindowSelectionFree(Window* win);
// Drives one synthetic wheel event on the window's animation clock.
void WindowSelectionAutoScrollTick(Window* win);

// The press. `clickCount` is GPUI's — 2 takes the word, 3 the line — and
// `extend` is a shift-click, which moves the cursor and keeps the anchor.
// A drag after two or three clicks, and a shift-click after it, extend by
// that same word or line.
void WindowSelectionPress(Window* win, float x, float y, int clickCount,
                          bool extend);
// A long press takes the word like a double click but keeps the gesture live
// so subsequent touch movement can extend it.
bool WindowSelectionLongPressStart(Window* win, float x, float y);
// TextSelection::is_selectable_at. True when the point is on a glyph in the
// active selection scope. Touch-selection controls and blank space do not
// match, so a context menu can yield the long press to the text.
bool TextSelectionIsSelectableAt(Window* win, float x, float y);
// A move with the button down.
void WindowSelectionDrag(Window* win, float x, float y);
// The release. What was selected stands until the next press.
void WindowSelectionRelease(Window* win);

// TextSelection::has_selection.
bool WindowSelectionHas(const Window* win);
// TextSelection::clear.
void WindowSelectionClear(Window* win);
// TextSelection::selected_text, written into `out`. Answers its length. The
// format is the window's unless one is named, which is what the tests do.
int WindowSelectionText(Window* win, char* out, int cap);
int WindowSelectionTextAs(Window* win, char* out, int cap, SelectionFormat fmt);
// TextViewState's view-local projection of the window selection.
int WindowSelectionTextForEntity(Window* win, EntityId owner, char* out,
                                 int cap, SelectionFormat fmt,
                                 StrBuilder* builder = nullptr);
bool WindowSelectionHasEntity(const Window* win, EntityId owner);
struct Span;
bool WindowSelectionRetainedSourceRange(const Window* win, EntityId owner,
                                        Span* out);
void WindowSelectionSelectAll(Window* win, EntityId owner,
                              bool refreshGeometry = false);
// TextSelection::select_all for the touch edit menu: the participant the
// gesture started in, keeping the handles and the menu over the result.
void WindowSelectionSelectAllTouched(Window* win);
// The window fallback and the active selection's effective copy format.
void WindowSelectionSetFormat(Window* win, SelectionFormat fmt);
SelectionFormat WindowSelectionFormat(Window* win);
// The window's copy: the selection to the clipboard. False when there is
// nothing selected, which is what lets a Ctrl+C fall through to whatever
// else wants it.
bool WindowSelectionCopy(Window* win, bool trim = false);

// The rows of a virtual list that scroll out of view (scrolled_out.rs). A
// wheel or a finger scrolled something in the window.
void TextSelectionRowsNoteScroll(Window* win);
// Around a frame: what the rows drawn now hold, before their arena goes, and
// which of them are gone once the frame painted. A document `reflow`
// names can restore the selection itself. True when the selection was placed or
// cleared.
void TextSelectionRowsCapture(Window* win);
bool TextSelectionRowsFollow(Window* win, const TextSelectionReflow& reflow);
void TextSelectionRowsClear(TextSelectionRows* rows);
// WindowSelectionState::endpoint: the offset a point selects from. In no text
// it is that of the nearest text that starts above it, else of the first.
// `inside` says whether the box of that text contains the point. -1 is none.
int TextSelectionEndpointAt(Window* win, Point at, int scope, int containment,
                            const Bounds* cell, bool* inside);
// selection_range_for_run over the painted text: what the two points take of
// it, when they are in different texts.
void TextSelectionRangesUpdate(Window* win);
// Names what the selection covers, to tell whether a frame painted it.
uint64_t TextSelectionRangesKey(const Window* win);
// The cursor moved to text in view; the drag ended; anchor and cursor swap.
void TextSelectionRowsCursorMoved(WindowSelection* s);
void TextSelectionRowsRelease(WindowSelection* s);
void TextSelectionRowsSwapEnds(WindowSelection* s);
bool TextSelectionEndScrolledOut(const WindowSelection* s, int end);
// Whether the anchor comes before the cursor. An end out of view is at the
// offset where the rows in view begin or end, which the other may be at too.
bool TextSelectionAnchorIsFirst(const WindowSelection* s);
// Whether a row out of view has selected text, of `owner` when it is valid.
bool TextSelectionRowsHave(const Window* win, EntityId owner);
Str TextSelectionRowsTextFor(const Window* win, EntityId owner,
                             SelectionFormat format);
// The whole selection, the rows out of view in their places.
void TextSelectionRowsText(Window* win, SelectionFormat format,
                           StrBuilder* out);
bool TextSelectionRowsFormat(const Window* win, SelectionFormat* out);

TextSelectionReflow WindowSelectionCaptureReflow(Window* win);
void WindowSelectionRestoreReflow(Window* win, const TextSelectionReflow& old);
bool WindowSelectionBlockRange(const PaintCtx* paint, EntityId owner, int block,
                               int scope, int* start, int* end);

// Hand the range to the frame being built, which is what makes it paint.
// The runtime calls this before the view renders.
void WindowSelectionApply(Window* win);
// Sweeps participant registrations not renewed while this frame rendered.
void WindowSelectionFinishFrame(Window* win);
void TextViewSelectionReportsFinishFrame(Window* win);
// WindowSelectionState::existing: whether a TextSelectionLayer rendered in
// this frame or the last, which is what a participant's registration needs.
// The window's own selection of painted runs does not: it works in a window
// with no layer, which Rust's would not.
bool WindowSelectionLayerLive(const Window* win);
} // namespace gpui
#endif // GPUI_BASE_TEXT_SELECTION_H_
