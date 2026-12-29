#ifndef GPUI_BASE_INPUT_EDITOR_H_
#define GPUI_BASE_INPUT_EDITOR_H_
/* Editor-side value and projection structure from
   crates/base/src/input/editor/{decorations,diagnostics,display_map,
   highlighting,indent}.rs.

   The live editor remains InputState. These types preserve the independent
   data seams Rust builds around it without importing ropey, sum_tree,
   tree-sitter, or an LSP crate. All offsets and columns are UTF-8 bytes, the
   convention used by the rest of this runtime. */

#include "base/input_rope.h"

namespace gpui {

struct TabSize {
    int tabSize = 2;
    bool hardTabs = false;

    Str ToString(Arena* a) const;
    int IndentCount(Str line) const;
    // The leading characters that one outdent of `line` removes: a single tab,
    // or up to `tabSize` spaces.
    int OutdentLen(Str line) const;
};

// tab_stops.rs. `measure` is the shaper width of a slice. A tab is measured
// on its own so that width can be replaced; a stop of 0 leaves the slice
// alone. The walk keeps the cumulative shift in double precision so a long
// run of fractional stops does not land two tabs on one stop.
float TabExpandedWidth(Str text, float stop,
                       float (*measure)(void* user, Str text), void* user);
// The tab stop after `x`: the next multiple of `stop` strictly past it (the
// first stop for anything at or before 0).
double TabNextStop(double x, float stop);
// tab_stops.rs certain_tab_stop: the same stop, or false when a start up to
// `error` away from `x` could end on another one.
bool TabCertainStop(double x, double error, float stop, double* end);

// One piece of a line as tab stops lay it out: source bytes [start, end),
// drawn from `left` to `right`. A tab is one byte and reaches the next stop.
struct TabSegment {
    int start = 0;
    int end = 0;
    double left = 0;
    double right = 0;
    bool tab = false;
};

// The walk every tab-aware measurement shares: each run between tabs
// measured whole, each tab spanning to the next stop, the cumulative shift
// kept in double precision. `visit(seg)` sees each piece in order and
// answers false to stop. Returns the width walked.
template <typename Measure, typename Visit>
float TabWalk(Str text, float stop, Measure measure, Visit visit) {
    double shaped = 0;
    double shift = 0;
    int i = 0;
    while (i < len(text)) {
        TabSegment seg;
        seg.start = i;
        seg.left = shaped + shift;
        if (text.s[i] == '\t') {
            double end = shaped + (double)measure(Str(text.s + i, 1));
            seg.end = i + 1;
            seg.right = TabNextStop(seg.left, stop);
            seg.tab = true;
            shift = seg.right - end;
            shaped = end;
        } else {
            int j = i + 1;
            while (j < len(text) && text.s[j] != '\t') {
                j++;
            }
            float w = measure(Str(text.s + i, j - i));
            seg.end = j;
            seg.right = seg.left + (double)w;
            shaped += (double)w;
        }
        if (!visit(seg)) {
            break;
        }
        i = seg.end;
    }
    return (float)(shaped + shift);
}

// `text`, in `a` if it has to change, with what a shaper breaks a line at
// (VT, FF, CR, NEL, LS, PS) as spaces of the same byte length, so that one row
// of an editor shapes as one line and its byte offsets still hold.
Str TextNoLineBreaks(Arena* a, Str text);

// The same walk, writing one x per Unicode scalar into `xs` (uniform
// advances, which is how the tab_stops unit tests build a line). Returns
// false when there is no tab to widen. `width` is the expanded width, or
// the shaped width when nothing was widened.
bool TabExpandGlyphXs(Str text, float stop, float advance, float tabAdvance,
                      float* xs, int cap, int* nOut, float* width);

struct TextDecoration {
    Selection range = {};
    TextSpan style = {};

    static TextDecoration New(Selection range, const TextSpan& style);
};

struct DecorationCollectionsState;

// A copyable handle, like Rust's weak-entity collection handle. The backing
// store is reference-counted explicitly and a handle becomes a harmless
// no-op after its owning DecorationCollections is dropped.
struct TextDecorationCollection {
    DecorationCollectionsState* state = nullptr;
    uint64_t id = 0;

    TextDecorationCollection() = default;
    TextDecorationCollection(const TextDecorationCollection& other);
    TextDecorationCollection& operator=(const TextDecorationCollection& other);
    ~TextDecorationCollection();

    bool Set(const TextDecoration* decorations, int n);
    bool Append(const TextDecoration* decorations, int n);
    void Clear();
    int GetRanges(Selection* out, int cap) const;
    bool IsValid() const;
};

// A store of text decoration collections with an owner of its own, for text
// that is not an InputState's. An editor's are the state's own
// (InputCreateDecorationsCollection), which every edit moves; this owner
// moves only when it is told to (AdjustForEdit).
struct DecorationCollections {
    DecorationCollectionsState* state = nullptr;

    explicit DecorationCollections(InputState* input = nullptr);
    DecorationCollections(const DecorationCollections&) = delete;
    DecorationCollections& operator=(const DecorationCollections&) = delete;
    ~DecorationCollections();

    TextDecorationCollection Create(const TextDecoration* decorations = nullptr,
                                    int n = 0);
    void AdjustForEdit(Selection editedRange, int insertedLen);
    void Clear();
    // Ordered, non-overlapping runtime spans. Earlier collections win where
    // this renderer's non-optional TextSpan properties cannot be merged.
    int BuildSpans(TextSpan* out, int cap) const;
};

// RangeDecorationStyle: a geometric presentation for a range decoration.
// Rust marks it #[non_exhaustive]; Frame is the default.
enum class RangeDecorationStyle : uint8_t {
    // Fill the continuous visual range.
    Fill,
    // Draw a continuous one-pixel frame around the visual range.
    Frame,
};

// RangeDecoration: a geometric decoration over a half-open UTF-8 byte range.
// `hasColor` false is Rust's `color: None`, the editor-foreground fallback
// (12% opacity for a fill).
struct RangeDecoration {
    Selection range = {};
    RangeDecorationStyle style = RangeDecorationStyle::Frame;
    Rgba color = {};
    bool hasColor = false;

    // A frame using the editor foreground color.
    static RangeDecoration New(Selection range);
    Selection Range() const { return range; }
    RangeDecorationStyle Style() const { return style; }
    // The application-owned color override; false for the editor fallback.
    bool Color(Rgba* out) const;
    RangeDecoration WithStyle(RangeDecorationStyle value) const;
    RangeDecoration WithColor(Rgba value) const;
};

// DecorationIndex: a balanced interval index over stable insertion-order
// entries. Each midpoint stores the maximum end of its subtree, so one
// document-spanning decoration does not force a scan of every preceding
// decoration on each frame.
struct DecorationIndex {
    Vec<int> indices;
    Vec<int> maxEnds;

    void Rebuild(const RangeDecoration* decorations, int n);
    int Build(const RangeDecoration* decorations, int lo, int hi);
    // Appends the indices of decorations in [lo, hi) of the index that
    // intersect `range`, and returns the number of visited nodes, which is
    // what the complexity tests measure.
    int Query(const RangeDecoration* decorations, int lo, int hi,
              Selection range, Vec<int>* matches) const;
};

struct RangeDecorationEntries {
    uint64_t id = 0;
    Vec<RangeDecoration> decorations;
    DecorationIndex index;

    void Reindex();
};

// DecorationCollections<RangeDecoration>: the independently owned
// collections an editor's range decorations live in, in creation order (Rust
// keeps them in a BTreeMap keyed by a monotonically increasing id).
struct RangeDecorationCollections {
    uint64_t nextId = 0;
    Vec<RangeDecorationEntries*> entries;

    RangeDecorationCollections() = default;
    RangeDecorationCollections(const RangeDecorationCollections&) = delete;
    RangeDecorationCollections& operator=(const RangeDecorationCollections&) =
        delete;
    ~RangeDecorationCollections();

    // Takes decorations already normalized against the text.
    uint64_t Create(const RangeDecoration* decorations, int n);
    bool Set(uint64_t id, const RangeDecoration* decorations, int n);
    bool Append(uint64_t id, const RangeDecoration* decorations, int n);
    bool Remove(uint64_t id);
    RangeDecorationEntries* Get(uint64_t id) const;
    void AdjustForEdit(Selection editedRange, int insertedLen);
    void Clear();
    // Decorations intersecting any of the visible buffer `ranges`, owner by
    // owner and in item order within an owner, each at most once. Returns how
    // many there are; at most `cap` are written.
    int Intersecting(const Selection* ranges, int nRanges,
                     const RangeDecoration** out, int cap) const;
};

// Clips each decoration to UTF-8 boundaries of `text`, dropping reversed and
// empty ranges (normalize).
int RangeDecorationsNormalize(Str text, const RangeDecoration* in, int n,
                              Vec<RangeDecoration>* out);

struct RangeDecorationsState;

// RangeDecorationCollection: a handle for one independently owned set of
// ranges. Copies address the same collection. Dropping a handle does not clear
// it; Clear empties it and Dispose releases it for every copy. Operations on
// a disposed collection or a dropped editor are harmless no-ops. Rust's
// methods notify the editor; the view that owns the editor re-renders here.
struct RangeDecorationCollection {
    RangeDecorationsState* state = nullptr;
    uint64_t id = 0;

    RangeDecorationCollection() = default;
    RangeDecorationCollection(const RangeDecorationCollection& other);
    RangeDecorationCollection& operator=(
        const RangeDecorationCollection& other);
    ~RangeDecorationCollection();

    // Replace only this owner's decorations, clipping ranges to UTF-8
    // boundaries.
    void Set(const RangeDecoration* decorations, int n);
    // Append decorations, preserving their paint order.
    void Append(const RangeDecoration* decorations, int n);
    void Clear();
    void Dispose();
    // The tracked byte ranges in insertion order; returns how many there are.
    int GetRanges(Selection* out, int cap) const;
    bool IsValid() const;
};

// EditorState::create_range_decorations_collection: an independently owned
// collection of geometric range decorations on this editor. Ranges follow
// edits the way text decorations do: insertion at either edge does not
// expand a range, insertion inside does, replacement clips overlapping
// anchors and deletion drops empty ranges. Undo, redo and whole-document
// replacement apply the same transforms; decorations are not undo history.
// Folding changes projection, not stored ranges. Fills paint behind frames;
// within each style later collections and items paint over earlier ones.
RangeDecorationCollection InputCreateRangeDecorationsCollection(
    InputState* s, const RangeDecoration* decorations, int n);
void InputBindDecorationOwner(InputState* input, Ctx* cx);

// input/editor/line_decorations.rs. The row is a zero-based buffer line.
struct LineDecoration {
    int row = 0;
    Rgba background = {};
    bool hasBackground = false;
    Str gutterIcon = {};
    Rgba gutterIconColor = {};

    static LineDecoration New(int row) { return {row}; }
    LineDecoration WithBackground(Rgba color) const {
        LineDecoration out = *this;
        out.background = color;
        out.hasBackground = true;
        return out;
    }
    LineDecoration WithGutterIcon(Str path, Rgba color) const {
        LineDecoration out = *this;
        out.gutterIcon = path;
        out.gutterIconColor = color;
        return out;
    }
};

// crates/base/src/input/editor/spacers.rs. Blank display rows anchored to a
// buffer line. They take up space without adding text or tab stops.
struct Spacer {
    int line = 0;
    int rows = 0;
    bool above = false;
    bool hasBackground = false;
    Rgba background = {};

    static Spacer Above(int line, int rows) { return {line, rows, true}; }
    static Spacer Below(int line, int rows) { return {line, rows, false}; }
    Spacer WithBackground(Rgba color) const {
        return {line, rows, above, true, color};
    }
};

struct SpacerProvider {
    // The editor borrows data and asks after wrapping, for all buffer lines.
    void (*query)(const InputState* input, Selection lines, const App* app,
                  Arena* a, ArenaVec<Spacer>* out, void* data) = nullptr;
    void* data = nullptr;
};

void InputSetSpacerProvider(InputState* s, SpacerProvider provider, App* app,
                            Window* win);
void InputRefreshSpacers(InputState* s, App* app, Window* win);

struct LineDecorationProvider {
    // Append to out for the requested half-open row range. The caller owns
    // data, which must live until the collection is cleared or disposed.
    void (*query)(const InputState* input, Selection rows, const App* app,
                  Arena* a, ArenaVec<LineDecoration>* out,
                  void* data) = nullptr;
    void* data = nullptr;
    bool hasGutterIcons = false;
};

struct LineDecorationCollection {
    RangeDecorationsState* state = nullptr;
    uint64_t id = 0;

    LineDecorationCollection() = default;
    LineDecorationCollection(const LineDecorationCollection& other);
    LineDecorationCollection& operator=(const LineDecorationCollection& other);
    ~LineDecorationCollection();

    void SetProvider(LineDecorationProvider provider, Ctx* cx = nullptr);
    void Clear(Ctx* cx = nullptr);
    void Dispose(Ctx* cx = nullptr);
    bool HasProvider() const;
};

LineDecorationCollection InputCreateLineDecorationsCollection(
    InputState* s, LineDecorationProvider provider, Ctx* cx = nullptr);
bool InputHasLineDecorationProviders(const InputState* s);
bool InputHasLineDecorationIcons(const InputState* s);
void InputLineDecorationsForRows(const InputState* s, Selection rows, Ctx* cx,
                                 ArenaVec<LineDecoration>* out);
// Input and Textarea each own one layer of decorations, which follows edits.
// Ranges are UTF-8 bytes and the getter's array lives until the next edit or
// replacement. A masked input draws no decorations.
void InputSetDecorations(InputState* s, const TextDecoration* decorations,
                         int n, Ctx* cx);
const TextDecoration* InputDecorations(const InputState* s, int* count);

// Compatibility names for the original Textarea API.
void InputTextareaSetDecorations(InputState* s,
                                 const TextDecoration* decorations, int n,
                                 Ctx* cx);
const TextDecoration* InputTextareaDecorations(const InputState* s, int* count);

// EditorState::create_decorations_collection: an independently owned layer
// drawn over the highlighter's runs.
TextDecorationCollection InputCreateDecorationsCollection(
    InputState* s, const TextDecoration* decorations, int n);
// EditorExtras::decoration_layers, flattened: the collections' runs, ordered
// and non-overlapping, earlier collections winning. Empty for an input that
// never created one.
int InputDecorationSpans(const InputState* s, TextSpan* out, int cap);
uint64_t InputDecorationsRevision(const InputState* s);
bool InputDecorationFontSpans(const InputState* s, Vec<TextFontRange>* out);
void AdjustFontSpans(Vec<TextFontRange>* spans, Selection editedRange,
                     int insertedLen);
// InputExtras::range_decorations: decorations intersecting the visible,
// non-folded buffer spans. Empty for an input that never created one.
int InputRangeDecorations(const InputState* s, const Selection* ranges,
                          int nRanges, const RangeDecoration** out, int cap);
// The editor's stores, text and range, dropped with the InputState.
void InputDecorationsFree(InputState* s);
void InputDecorationsAdjustForEdit(InputState* s, Selection editedRange,
                                   int insertedLen);
// reset_annotations: every collection emptied, still reusable.
void InputDecorationsReset(InputState* s);

// GutterDecoration: a mark in the strip before the line numbers. An empty
// range is a line boundary. Default is an empty range at the document start
// in the editor foreground. Rust marks it #[non_exhaustive].
struct GutterDecoration {
    Selection range = {};
    Rgba color = {};
    Rgba foldedColor = {};
    bool hasColor = false;
    bool hasFoldedColor = false;

    // fn new
    static GutterDecoration New(Selection range);
    // fn range
    Selection Range() const { return range; }
    // fn color — false is the editor foreground.
    bool Color(Rgba* out) const;
    // fn folded_color — false means use Color.
    bool FoldedColor(Rgba* out) const;
    // fn with_color
    GutterDecoration WithColor(Rgba value) const;
    // fn with_folded_color
    GutterDecoration WithFoldedColor(Rgba value) const;
};

// OverviewRulerLane: Monaco's lanes on the vertical scrollbar track. Default
// is Center. fn OverviewRulerLane
enum class OverviewRulerLane : uint8_t {
    Left = 0,
    Center = 1,
    Right = 2,
    Full = 3,
};

// OverviewRulerDecoration: a mark on the scrollbar track. An empty range is a
// line boundary. Default is an empty range in the center lane.
struct OverviewRulerDecoration {
    Selection range = {};
    OverviewRulerLane lane = OverviewRulerLane::Center;
    Rgba color = {};
    bool hasColor = false;

    // fn new
    static OverviewRulerDecoration New(Selection range);
    Selection Range() const { return range; }
    // fn lane
    OverviewRulerLane Lane() const { return lane; }
    bool Color(Rgba* out) const;
    // fn with_lane
    OverviewRulerDecoration WithLane(OverviewRulerLane value) const;
    // fn with_color
    OverviewRulerDecoration WithColor(Rgba value) const;
};

// Where a gutter or overview decoration sits, in display rows.
// Lines: every line the range touches. Boundary: the top of `start`.
struct DecorationRows {
    bool boundary = false;
    bool foldedStart = false;
    int start = 0;
    int end = 0;
};

// decoration_rows
DecorationRows InputDecorationRows(const InputState* s, Selection range);
// visible_buffer_span. `visibleLines` is a half-open range of buffer lines
// that, with nothing folded or wrapped, are the display rows.
Selection InputVisibleDecorationSpan(const InputState* s,
                                     Selection visibleLines);

struct GutterMark {
    float x = 0;
    float y = 0;
    float w = 0;
    float h = 0;
    Rgba color = {};
    bool pill = false;
};

// layout_gutter_decorations, in document coordinates. Marks outside
// [viewTop, viewBottom] are dropped. viewBottom < viewTop keeps every mark.
int InputLayoutGutterMarks(const InputState* s, float originX, double originY,
                           float lineH, double viewTop, double viewBottom,
                           GutterMark* out, int cap);

struct OverviewRulerMark {
    OverviewRulerLane lane = OverviewRulerLane::Center;
    Rgba color = {};
    float x = 0;
    float y = 0;
    float w = 0;
    float h = 0;
};

// layout_overview_ruler. `contentHeight` is the height the thumb maps onto
// the track. Returns how many marks there are.
int InputLayoutOverviewRuler(InputState* s, float trackX, float trackY,
                             float trackW, float trackH, double contentHeight,
                             float paddingTop, float lineH,
                             OverviewRulerMark* out, int cap);

// The strip reserved while any gutter collection exists: width + 4px gap,
// or 0 when none exists. An empty collection still reserves it.
float InputGutterStripWidth(const InputState* s);

struct GutterDecorationCollection {
    GutterDecorationsState* state = nullptr;
    uint64_t id = 0;

    GutterDecorationCollection() = default;
    GutterDecorationCollection(const GutterDecorationCollection& other);
    GutterDecorationCollection& operator=(
        const GutterDecorationCollection& other);
    ~GutterDecorationCollection();

    // fn set / append / clear / dispose / get_ranges
    void Set(const GutterDecoration* decorations, int n);
    void Append(const GutterDecoration* decorations, int n);
    void Clear();
    void Dispose();
    int GetRanges(Selection* out, int cap) const;
};

struct OverviewRulerDecorationCollection {
    OverviewRulerDecorationsState* state = nullptr;
    uint64_t id = 0;

    OverviewRulerDecorationCollection() = default;
    OverviewRulerDecorationCollection(
        const OverviewRulerDecorationCollection& other);
    OverviewRulerDecorationCollection& operator=(
        const OverviewRulerDecorationCollection& other);
    ~OverviewRulerDecorationCollection();

    void Set(const OverviewRulerDecoration* decorations, int n);
    void Append(const OverviewRulerDecoration* decorations, int n);
    void Clear();
    void Dispose();
    int GetRanges(Selection* out, int cap) const;
};

// fn create_gutter_decorations_collection
GutterDecorationCollection InputCreateGutterDecorationsCollection(
    InputState* s, const GutterDecoration* decorations, int n);
// fn create_overview_ruler_decorations_collection
OverviewRulerDecorationCollection InputCreateOverviewRulerDecorationsCollection(
    InputState* s, const OverviewRulerDecoration* decorations, int n);
// fn gutter_decorations_width / fn set_gutter_decorations_width
void InputSetGutterDecorationsWidth(InputState* s, float width);
// fn gutter_decorations. Touches `range`, an empty mark included when it
// lies inside the span (including at its start).
int InputGutterDecorations(const InputState* s, Selection range,
                           const GutterDecoration** out, int cap);
// fn overview_ruler_revision
uint64_t InputOverviewRulerRevision(const InputState* s);

// Corners<Point<Pixels>>: one visual row's box of a projected range.
struct RangeCorners {
    Point topLeft = {};
    Point topRight = {};
    Point bottomLeft = {};
    Point bottomRight = {};
};

// element.rs frame geometry, pure so it can be tested on its own.
// frame_outline_points: one continuous outline around rows of different
// widths, closed on its first point.
int FrameOutlinePoints(const RangeCorners* corners, int n, Vec<Point>* out);
// pad_frame_corners: horizontal space between the stroke and the text.
void PadFrameCorners(RangeCorners* corners, int n, float horizontalPadding);
// snap_frame_outline: the stroke width in whole physical pixels, and the
// points moved so the stroke lands on them. Returns the stroke width.
float SnapFrameOutline(Point* points, int n, float strokeWidth,
                       float scaleFactor);
// clamp_frame_to_content_mask: keeps the sides of a frame partly in view inside
// the mask. False for a frame wholly beside it, which has no points: its two
// sides would meet at the edge and paint a line there.
bool ClampFrameToContentMask(Point* points, int n, float strokeWidth,
                             Bounds contentMask);

struct DiagnosticEntry {
    Selection range = {};
    Diagnostic diagnostic = {};
};

struct DiagnosticSummary {
    int count = 0;
    int start = 0;
    int end = 0;
};

// The source uses a SumTree. Diagnostics are normally counted in tens here,
// so a sorted flat Vec gives the same range and point queries without adding
// another general-purpose tree to Base.
struct DiagnosticSet {
    Arena* arena = nullptr;
    Str text = {};
    Vec<DiagnosticEntry> diagnostics;

    explicit DiagnosticSet(Str text = {});
    DiagnosticSet(const DiagnosticSet&) = delete;
    DiagnosticSet& operator=(const DiagnosticSet&) = delete;
    ~DiagnosticSet();

    void Reset(Str value);
    void Push(const Diagnostic& diagnostic);
    void Extend(const Diagnostic* values, int n);
    int Len() const { return len(diagnostics); }
    bool IsEmpty() const { return len(diagnostics) == 0; }
    void Clear();
    DiagnosticSummary Summary() const;
    int Range(Selection range, const DiagnosticEntry** out, int cap) const;
    const DiagnosticEntry* ForOffset(int offset) const;
    const DiagnosticEntry* At(int index) const;
};

struct BufferPoint {
    int line = 0;
    int col = 0;

    static BufferPoint New(int line, int col) { return {line, col}; }
};

struct DisplayPoint {
    int row = 0;
    int col = 0;

    static DisplayPoint New(int row, int col) { return {row, col}; }
};

enum class WrappingIndent : uint8_t {
    None,
    Same
};

struct DisplayMapRow {
    int bufferLine = 0;
    int startCol = 0;
    int endCol = 0;
};

// Public buffer -> wrap -> fold facade. The runtime's painter performs
// shaped pixel wrapping; this dependency-free projection accepts the byte
// capacity measured by that layout (`SetWrapColumns`) and owns the same
// coordinate/fold state as Rust's DisplayMap.
struct DisplayMap {
    Str text = {}; // owned
    int wrapColumns = 0;
    WrappingIndent wrappingIndent = WrappingIndent::Same;
    TabSize tab = {};
    FoldMap foldMap;
    Vec<DisplayMapRow> rows;

    explicit DisplayMap(int wrapColumns = 0);
    DisplayMap(const DisplayMap&) = delete;
    DisplayMap& operator=(const DisplayMap&) = delete;
    ~DisplayMap();

    void SetText(Str value);
    void OnTextChanged(Str value);
    void SetWrapColumns(int columns);
    void SetWrappingIndent(WrappingIndent indent);
    void SetTabSize(TabSize value);
    BufferPoint ClipBufferPoint(BufferPoint point) const;
    DisplayPoint BufferPosToDisplayPos(BufferPoint point) const;
    BufferPoint DisplayPosToBufferPos(DisplayPoint point) const;
    int DisplayRowCount() const { return len(rows); }
    int WrapRowCount() const;
    int BufferLineCount() const;
    int DisplayRowToBufferLine(int row) const;
    Selection BufferLineToDisplayRowRange(int line) const;
    bool IsBufferLineHidden(int line) const;
    int BufferLineToDisplayRow(int line) const;
    void SetFoldCandidates(const FoldRange* ranges, int n);
    void SetFolded(int startLine, bool folded);
    void SetFoldedLines(const int* starts, int count);
    const Vec<FoldRange>& FoldCandidates() const { return foldMap.candidates; }
    void ToggleFold(int startLine);
    bool IsFoldedAt(int startLine) const;
    bool IsFoldCandidate(int startLine) const;
    void ClearFolds();
    void AdjustFoldsForEdit(Str oldText, Selection editedRange, Str inserted);

  private:
    void Rebuild();
};

// HighlightStyleResolver and InputHighlighter moved to gpui/gpui.h when
// InputState grew the installed instance; this header keeps the pieces only
// the themed layer reaches for.

struct InputHighlighterFactory {
    void* data = nullptr;
    bool (*create)(void* data, Str language, InputHighlighter* out) = nullptr;

    bool Create(Str language, InputHighlighter* out) const;
};

// update_highlighter / update_highlighter_batch: hand the installed
// highlighter the edits made since it was last driven -- one through
// `update`, several as one `update_batch`, none (or more than the log keeps)
// as the whole document -- and clear them. Text mutation drives it at each
// logical change; the themed layer also initializes newly installed providers.
void InputDriveHighlighter(InputState* s, bool folding);
// The edits are answered some other way -- a background re-scan of the
// whole document -- so the log is dropped without driving.
void InputSkipHighlighterEdits(InputState* s);

// input/editor/highlighting.rs and language_config.rs. Base's parser seam is
// function-pointer based; a provider may answer Code everywhere and install
// no parser, which is the dependency-free default.
enum class SyntaxContext : uint8_t {
    Code,
    String,
    Comment,
};

struct SyntaxContextProvider {
    void* data = nullptr;
    SyntaxContext (*contextAt)(void* data, Str text, int offset) = nullptr;

    SyntaxContext ContextAt(Str text, int offset) const {
        return contextAt ? contextAt(data, text, offset) : SyntaxContext::Code;
    }
};

// A structural pair, used for indentation, splitting Enter between delimiters,
// and outlining the bracket at a caret with its partner.
struct BracketPair {
    Str open = {};
    Str close = {};

    static BracketPair New(Str open, Str close) { return {open, close}; }
};

struct AutoClosingPair {
    Str open = {};
    Str close = {};
    const SyntaxContext* notIn = nullptr;
    int nNotIn = 0;

    static AutoClosingPair New(Str open, Str close) { return {open, close}; }
};

struct IndentationRules {
    // Rust stores Arc<Regex>. The patterns are compiled by the caller there;
    // here they are either a function pointer or a regex subset matched by
    // IndentPatternMatch (`^$.*+?[]\s\S\d\w` and escapes).
    Str increasePattern = {};
    Str decreasePattern = {};
    void* data = nullptr;
    bool (*increaseIndent)(void* data, Str text) = nullptr;
    bool (*decreaseIndent)(void* data, Str text) = nullptr;

    static IndentationRules FromPatterns(Str increase, Str decrease);
};

bool IndentPatternMatch(Str pattern, Str text);

struct LanguageConfig {
    const BracketPair* brackets = nullptr;
    int nBrackets = 0;
    const AutoClosingPair* autoClosingPairs = nullptr;
    int nAutoClosingPairs = 0;
    // False means fall back to brackets; true with a zero count disables
    // automatic closing explicitly.
    bool hasAutoClosingPairs = false;
    Str autoCloseBefore = {};
    IndentationRules indentation = {};
    bool hasIndentationRules = false;

    static LanguageConfig Default();
};

struct LanguageProvider {
    void* data = nullptr;
    Str (*languageName)(void* data, Arena* a, Str name) = nullptr;
    bool (*config)(void* data, Str canonicalName,
                   LanguageConfig* out) = nullptr;
    bool (*syntaxContextProvider)(void* data, Str canonicalName,
                                  SyntaxContextProvider* out) = nullptr;
};

void InputSetLanguageProvider(App* app, const LanguageProvider& provider);
void InputSetLanguageConfig(App* app, Str language,
                            const LanguageConfig& config);
LanguageConfig InputLanguageConfig(App* app, Str language);
// EditorLanguage::canonical_name: such as `rust` for `rs`, allocated in `a`.
Str InputCanonicalLanguage(App* app, Arena* a, Str language);
SyntaxContextProvider InputSyntaxContextProvider(App* app, Str language);
// EditorLanguage::context_at: the context at `offset`, asked of the provider
// this editor retains. The LanguageProvider is asked for one again only when
// it is replaced or the editor's language changes.
SyntaxContext InputSyntaxContextAt(InputState* s, App* app, Str text,
                                   int offset);
void InputSyntaxCacheFree(InputState* s);

struct FoldIconRenderer {
    void* data = nullptr;
    El* (*render)(void* data, Ctx* cx, int line, bool folded) = nullptr;

    El* Render(Ctx* cx, int line, bool folded) const;
};

// ─── gpui text_system/line_wrapper.rs and display_map/text_wrapper.rs ────
//
// What turns one logical line into the editor's visual rows. The wrapper
// sums per-character widths the way GPUI's LineWrapper does — the width a
// glyph shapes to on its own, not the run's kerned advance — so where a row
// breaks is a property of the text and the font, decided before anything is
// laid out.

// line_wrapper.rs Boundary: a row starts at `ix`, and the rows from there on
// are indented by `nextIndent` characters.
struct WrapBoundary {
    int ix = 0;
    int nextIndent = 0;

    bool operator==(const WrapBoundary& o) const {
        return ix == o.ix && nextIndent == o.nextIndent;
    }
};

// line_wrapper.rs LineFragment: text, or an element of a fixed width that
// occupies `elementLen` bytes of the line (an inline token's chip).
struct LineFragment {
    Str text = {};
    float elementWidth = 0;
    int elementLen = 0;

    static LineFragment Text(Str text) { return {text, 0, 0}; }
    static LineFragment Element(float width, int len) {
        return {Str{}, width, len};
    }
};

// LineWrapper::MAX_INDENT.
constexpr int kLineWrapperMaxIndent = 256;

// LineWrapper::width_for_char: what one character is worth, as the caller's
// font measures it.
using WrapCharWidth = float (*)(void* user, uint32_t c);

// LineWrapper::is_word_char.
bool LineWrapperIsWordChar(uint32_t c);

// LineWrapper::wrap_line: the boundaries at which `fragments` break to fit
// `wrapWidth`, appended to `out`. Empty when the line fits.
void LineWrapperWrapLine(const LineFragment* fragments, int n, float wrapWidth,
                         WrapCharWidth widthFor, void* user,
                         Vec<WrapBoundary>* out);

// Offsets from the unicode-linebreak crate port, ascending, including the
// mandatory end-of-text break for nonempty text. Appends to `out`;
// opportunities keep their UTF-8 byte offsets, matching Rust's measured
// soft-wrap wrapper.
void LineBreakOpportunities(Str text, Vec<int>* out);

// The shaped width of `text` on its own, as the caller's font measures it.
using WrapMeasureFn = float (*)(void* user, Str text);

// text_wrapper.rs measured_wrap_boundaries: the unmodified character-first
// wrap, kept as the differential-test oracle. Oversized words fall back to
// complete graphemes, never UTF-8 bytes. Appends the boundaries to `out`;
// none when the line fits.
//
// `hint`, when given, is a cheap per-character width (the wrapper's cached
// ones). Rust searches for each row's fitting prefix from one grapheme up,
// doubling; the search here starts where the hint says the row ends and
// widens from there, so the shaped measures still decide and the answer is
// the same, in a couple of probes a row instead of a dozen.
void MeasuredWrapBoundaries(Str text, float width, WrappingIndent indent,
                            WrapMeasureFn measure, void* user,
                            Vec<WrapBoundary>* out,
                            WrapCharWidth hint = nullptr,
                            void* hintUser = nullptr);

// text_wrapper.rs measured_wrap. The same breaks, probing legal word breaks
// before graphemes so a character-fit change inside a word does not
// invalidate a cached line. `valid` receives the viewport widths those
// comparisons stay true for.
struct MeasuredWrapScratch {
    Vec<int> ends;
    Vec<int> opportunities;
};
void MeasuredWrap(Str text, float width, WrappingIndent indent,
                  WrapMeasureFn measure, void* user, Vec<WrapBoundary>* out,
                  WidthRange* valid, MeasuredWrapScratch* scratch = nullptr,
                  bool scalarBoundaries = false);

// text_wrapper.rs LineItem, built the way TextWrapper::_update builds one: the
// visual rows of one logical line as [rows[k], rows[k + 1]) with the last
// running to `len`, and the indent in characters the rows after the first
// carry. `wrapLine` answers the boundaries for a slice of the line starting
// at `base`; Same takes them in one pass, None wraps the first row as is and
// the rest again at the full width.
using WrapLineFn = void (*)(void* user, Str line, int base,
                            Vec<WrapBoundary>* out);
void TextWrapperWrapItem(Str line, bool wrap, WrappingIndent indent,
                         WrapLineFn wrapLine, void* user, Vec<int>* rows,
                         int* indentChars,
                         Vec<WrapBoundary>* scratch = nullptr);

} // namespace gpui
#endif // GPUI_BASE_INPUT_EDITOR_H_
