/* Selected rows a virtual list stopped drawing —
   crates/base/src/text_selection/scrolled_out.rs

   A virtual list draws only the rows in view, so a row that scrolls out
   leaves the window exactly like one that was removed. The two differ in
   where the row went. The rows still drawn tell how far the list moved, and
   a row that a scroll moved with them past the edge of the viewport was
   scrolled out, while one that would still be in view was removed.

   A selected row that scrolled out keeps its place and its text, so the
   selection keeps its ends and its copy. It gives way to the row drawn again
   under the same element id with the same text.

   Rust keeps the row's document alive and projects the selection onto it.
   Here the selection is a range of the painted runs, which end with their
   frame, so the text is copied from them before the frame that may drop the
   row: all of it, and the halves an end of the selection cuts it into. */

#include "base/text_selection.h"
#include "base/text.h"

#include <math.h>

#include <algorithm>
#include <utility>

namespace gpui {

// Slack for a row laid out on a fraction of a pixel.
static const float kEdgeTolerance = 1.f;

// Past any text.
static const float kBeyond = 1e5f;

// How long a scroll may take to show. One that scrolled nothing draws no
// frame, and must not explain what a later one finds.
static const double kScrollFrameLimit = 0.25;

static void RowTextFree(TextSelectionRowText* text) {
    StrFree(text->plain);
    StrFree(text->source);
    *text = {};
}

static void RowFree(TextSelectionKeptRow* row) {
    RowTextFree(&row->whole);
    RowTextFree(&row->between);
    for (int i = 0; i < 2; i++) {
        RowTextFree(&row->before[i]);
        RowTextFree(&row->after[i]);
    }
}

static void RowsClear(Vec<TextSelectionKeptRow>* rows) {
    for (TextSelectionKeptRow& row : *rows) RowFree(&row);
    VecReset(*rows);
}

void TextSelectionRowsClear(TextSelectionRows* rows) {
    RowsClear(&rows->kept);
    RowsClear(&rows->before);
    rows->dragLostRow = false;
    rows->following = false;
}

static bool SameBounds(const Bounds& a, const Bounds& b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static Bounds UnionBounds(const Bounds& a, const Bounds& b) {
    float x = std::min(a.x, b.x);
    float y = std::min(a.y, b.y);
    return {x, y, std::max(a.Right(), b.Right()) - x,
            std::max(a.Bottom(), b.Bottom()) - y};
}

// Whether a list no longer draws a row at `bounds`, no part of it being in
// view.
static bool IsOutside(const Bounds& bounds, const Bounds& viewport) {
    return bounds.Bottom() <= viewport.y + kEdgeTolerance ||
           bounds.y >= viewport.Bottom() - kEdgeTolerance ||
           bounds.Right() <= viewport.x + kEdgeTolerance ||
           bounds.x >= viewport.Right() - kEdgeTolerance;
}

static bool MostlyWithin(float start, float end, float from, float to) {
    return std::min(end, to) - std::max(start, from) >
           std::min(end - start, to - from) / 2.f;
}

// Whether so much of `bounds` is in view that a list must draw it, even when
// rows between it and the viewport changed their height meanwhile.
static bool IsShown(const Bounds& bounds, const Bounds& viewport) {
    return MostlyWithin(bounds.y, bounds.Bottom(), viewport.y,
                        viewport.Bottom()) &&
           MostlyWithin(bounds.x, bounds.Right(), viewport.x, viewport.Right());
}

// Whether text clipped to `clip` may be in a list clipped to `list`: a row may
// clip its own text to itself, but shows nothing outside of its list.
static bool IsClipOfRow(const Bounds& clip, const Bounds& list) {
    if (SameBounds(clip, list)) return true;
    bool within = clip.w <= 0 || clip.h <= 0 ||
                  (clip.y >= list.y - kEdgeTolerance &&
                   clip.Bottom() <= list.Bottom() + kEdgeTolerance);
    return clip.x < list.Right() && list.x < clip.Right() &&
           (clip.y > list.y || clip.Bottom() < list.Bottom()) && within;
}

// How many elements with ids two rows are both in.
static int CommonAncestors(const TextSelectionKeptRow& a,
                           const TextSelectionKeptRow& b) {
    const int kept = (int)(sizeof(a.ids) / sizeof(a.ids[0]));
    for (int depth = std::min(a.idDepth, b.idDepth); depth > 0; depth--) {
        int i = a.idDepth - depth;
        int j = b.idDepth - depth;
        if (i >= kept || j >= kept) break;
        if (a.ids[i] == b.ids[j]) return depth;
    }
    return 0;
}

static uint32_t HitPath(const TextHit& hit, bool isView) {
    if (isView || hit.clickId <= 0) return hit.pathId;
    uint32_t key[2] = {hit.pathId, (uint32_t)hit.clickId};
    uint64_t h = Fnv1a64(1469598103934665603ULL, key, sizeof(key));
    return (uint32_t)(h ^ (h >> 32));
}

// An open-addressed table over rows, by the entity a TextView keeps its
// document in or else by element path.
struct RowTable {
    Vec<int> slots;
    ~RowTable() { VecReset(slots); }
};

static uint32_t RowKey(const TextSelectionKeptRow& row) {
    uint32_t key = row.owner.IsValid()
                       ? (uint32_t)row.owner.index * 31u + row.owner.gen
                       : row.path;
    return key * 2654435761u;
}

static bool SameRowKey(const TextSelectionKeptRow& a,
                       const TextSelectionKeptRow& b) {
    if (a.owner.IsValid() || b.owner.IsValid()) return a.owner == b.owner;
    return a.path == b.path;
}

static int RowFind(const RowTable& table, const Vec<TextSelectionKeptRow>& rows,
                   const TextSelectionKeptRow& row) {
    int size = len(table.slots);
    if (!size) return -1;
    for (uint32_t at = RowKey(row) >> 7;; at++) {
        int found = table.slots[(int)(at & (uint32_t)(size - 1))];
        if (found < 0) return -1;
        if (SameRowKey(rows[found], row)) return found;
    }
}

static void RowTableBuild(RowTable* table, Vec<TextSelectionKeptRow>* rows) {
    int size = 16;
    while (size < len(*rows) * 2) size *= 2;
    if (!VecResize(table->slots, size)) {
        VecReset(table->slots);
        return;
    }
    for (int& slot : table->slots) slot = -1;
    for (int i = 0; i < len(*rows); i++) {
        TextSelectionKeptRow& row = (*rows)[i];
        for (uint32_t at = RowKey(row) >> 7;; at++) {
            int& slot = table->slots[(int)(at & (uint32_t)(size - 1))];
            if (slot < 0) {
                slot = i;
                break;
            }
            if (SameRowKey((*rows)[slot], row)) {
                // Nothing tells the two apart from one frame to the next.
                (*rows)[slot].known = false;
                row.known = false;
                break;
            }
        }
    }
}

// The rows of text painted in the last frame, in document order. A TextView
// is one row whatever it holds, and any other text is one of its own.
static void CollectRows(Window* win, Vec<TextSelectionKeptRow>* rows,
                        bool wantsText) {
    EntityId lastOwner = {};
    bool lastIsView = false;
    const uint64_t seed = 1469598103934665603ULL;
    for (const TextHit& hit : win->paint.texts) {
        if (hit.owner != lastOwner) {
            lastOwner = hit.owner;
            lastIsView =
                lastOwner.IsValid() &&
                EntityHasDrop(win->app, lastOwner, &EntityDropT<TextViewState>);
        }
        int size = hit.atom || hit.blockPlugin ? 1 : len(hit.text);
        TextSelectionKeptRow* row = nullptr;
        if (lastIsView && len(*rows)) {
            TextSelectionKeptRow* last = &(*rows)[len(*rows) - 1];
            if (last->owner == hit.owner && last->scope == hit.scope &&
                last->containment == hit.containment)
                row = last;
        }
        if (!row) {
            TextSelectionKeptRow added;
            added.owner = lastIsView ? hit.owner : EntityId{};
            added.path = HitPath(hit, lastIsView);
            added.known = lastIsView || added.path != 0;
            added.scope = hit.scope;
            added.containment = hit.containment;
            added.bounds = hit.bounds;
            added.box = hit.box;
            for (int node = hit.idNode; node >= 0;
                 node = win->paint.textIds[node].parent) {
                const TextIdNode& id = win->paint.textIds[node];
                if (!added.idDepth) added.idDepth = id.depth;
                int at = added.idDepth - id.depth;
                if (at >= (int)(sizeof(added.ids) / sizeof(added.ids[0])))
                    break;
                added.ids[at] = id.path;
            }
            added.viewport = hit.contentMask;
            added.start = hit.docOff;
            added.end = hit.docOff + size;
            added.hash = seed;
            if (!VecAppend(*rows, added)) return;
            row = &(*rows)[len(*rows) - 1];
        } else {
            row->bounds = UnionBounds(row->bounds, hit.bounds);
            row->box = UnionBounds(row->box, hit.box);
            row->viewport = UnionBounds(row->viewport, hit.contentMask);
            row->end = hit.docOff + size;
        }
        if (wantsText && hit.text.s) {
            row->hash = Fnv1a64(row->hash, hit.text.s, (size_t)len(hit.text));
        }
        row->hash = Fnv1a64(row->hash, "\n", 1);
    }
}

static Str CopyRange(Window* win, int start, int end, SelectionFormat format) {
    WindowSelection* s = win->sel;
    if (start >= end) return {};
    StrBuilder out;
    CopyTextHitsIn(&win->paint, start, end, s->scope, &out, format,
                   s->hasAnchorCell ? &s->anchorCell : nullptr, s->containment);
    while (len(out) > 0 && out.els[len(out) - 1] == '\n') out.RemoveLast();
    return out.TakeStr();
}

static TextSelectionRowText CopyRow(Window* win, int start, int end) {
    TextSelectionRowText out;
    out.plain = CopyRange(win, start, end, SelectionFormat::Plain);
    out.source = CopyRange(win, start, end, SelectionFormat::Source);
    return out;
}

// A place in the document: an offset into the painted runs, or a row out of
// view before (-1) or after (1) the rows of its list that start or end there.
struct RowPlace {
    int offset = 0;
    int side = 0;
    int64_t order = 0;
};

static int ComparePlaces(const RowPlace& a, const RowPlace& b) {
    if (a.offset != b.offset) return a.offset < b.offset ? -1 : 1;
    if (a.side != b.side) return a.side < b.side ? -1 : 1;
    if (a.order != b.order) return a.order < b.order ? -1 : 1;
    return 0;
}

static RowPlace PlaceOf(const TextSelectionKeptRow& row) {
    return {row.start, row.leads ? -1 : 1, row.order};
}

static RowPlace EndPlace(const WindowSelection* s, int end) {
    for (const TextSelectionKeptRow& row : s->rows.kept) {
        if (row.holds[end]) return PlaceOf(row);
    }
    return {end == 0 ? s->anchor : s->cursor, 0, 0};
}

bool TextSelectionAnchorIsFirst(const WindowSelection* s) {
    return ComparePlaces(EndPlace(s, 0), EndPlace(s, 1)) < 0;
}

static bool EndIsKept(const WindowSelection* s, int end) {
    for (const TextSelectionKeptRow& row : s->rows.kept) {
        if (row.holds[end]) return true;
    }
    return false;
}

bool TextSelectionEndScrolledOut(const WindowSelection* s, int end) {
    return s && len(s->rows.kept) > 0 && EndIsKept(s, end);
}

// The ends of the selection, for the rows out of view.
struct RowEnds {
    RowPlace places[2];
    const TextSelectionRowsEnd* at = nullptr;
    bool hasPoints = false;
};

static RowEnds RowEndsOf(const WindowSelection* s) {
    return {{EndPlace(s, 0), EndPlace(s, 1)}, s->rows.ends, s->hasWindowPoints};
}

static bool IsLevelWith(const Bounds& place, const Bounds& list) {
    return place.y < list.Bottom() - kEdgeTolerance &&
           list.y < place.Bottom() - kEdgeTolerance;
}

// Whether an end stands before (-1) or after (1) all of the text of `row`, or
// cuts it (0). SpanEnd::seen_from: text above or below the list does not
// scroll with it. The row may have moved past, yet comes after it.
static int SideOf(const TextSelectionKeptRow& row, const RowEnds& ends, int e) {
    if (row.holds[e] && row.cut[e]) return 0;
    const TextSelectionRowsEnd& end = ends.at[e];
    int order = ComparePlaces(ends.places[e], PlaceOf(row));
    if (!ends.hasPoints ||
        !(row.holds[e] || end.blank || SameBounds(end.viewport, row.viewport) ||
          IsLevelWith(end.place, row.viewport)))
        return order < 0 ? -1 : 1;
    if (end.point.y < row.bounds.y) return -1;
    if (end.point.y >= row.bounds.Bottom()) return 1;
    if (row.cut[e]) return 0;
    return end.point.x < row.bounds.CenterX() ? -1 : 1;
}

// Whether `row` comes between the texts the ends are in (coverage_of). The
// points may pass beside it for now.
static bool IsCovered(const TextSelectionKeptRow& row, const RowEnds& ends) {
    if (row.holds[0] || row.holds[1]) return true;
    RowPlace place = PlaceOf(row);
    int first = ComparePlaces(ends.places[0], ends.places[1]) <= 0 ? 0 : 1;
    return ComparePlaces(place, ends.places[first]) >= 0 &&
           ComparePlaces(place, ends.places[1 - first]) <= 0;
}

// What of `row` lies between the ends of the selection.
static Str SelectedRowText(const TextSelectionKeptRow& row, const RowEnds& ends,
                           bool source) {
    const TextSelectionRowText* text = &row.whole;
    if (!IsCovered(row, ends)) return {};
    int sides[2] = {SideOf(row, ends, 0), SideOf(row, ends, 1)};
    if (!sides[0] && !sides[1]) {
        text = &row.between;
    } else if (!sides[0] || !sides[1]) {
        int cut = sides[0] ? 1 : 0;
        text = sides[1 - cut] < 0 ? &row.before[cut] : &row.after[cut];
    } else if (sides[0] == sides[1]) {
        return {};
    }
    return source ? text->source : text->plain;
}

bool TextSelectionRowsHave(const Window* win, EntityId owner) {
    const WindowSelection* s = win ? win->sel : nullptr;
    if (!s || !len(s->rows.kept)) return false;
    RowEnds ends = RowEndsOf(s);
    for (const TextSelectionKeptRow& row : s->rows.kept) {
        if (owner.IsValid() && row.owner != owner) continue;
        if (len(SelectedRowText(row, ends, false)) > 0) return true;
    }
    return false;
}

Str TextSelectionRowsTextFor(const Window* win, EntityId owner,
                             SelectionFormat format) {
    const WindowSelection* s = win ? win->sel : nullptr;
    if (!s || !owner.IsValid()) return {};
    RowEnds ends = RowEndsOf(s);
    for (const TextSelectionKeptRow& row : s->rows.kept) {
        if (row.owner == owner)
            return SelectedRowText(row, ends, format != SelectionFormat::Plain);
    }
    return {};
}

static void AppendPiece(StrBuilder* out, Str piece) {
    while (len(piece) > 0 && piece.s[len(piece) - 1] == '\n')
        piece = Str(piece.s, len(piece) - 1);
    if (!len(piece)) return;
    if (len(*out) > 0) out->AppendChar('\n');
    out->Append(piece);
}

void TextSelectionRowsText(Window* win, SelectionFormat format,
                           StrBuilder* out) {
    WindowSelection* s = win->sel;
    RowEnds ends = RowEndsOf(s);
    bool source = format != SelectionFormat::Plain;
    // The selected rows out of view, in document order.
    Vec<int> order;
    for (int i = 0; i < len(s->rows.kept); i++) {
        if (!len(SelectedRowText(s->rows.kept[i], ends, source))) continue;
        RowPlace place = PlaceOf(s->rows.kept[i]);
        int at = len(order);
        while (at > 0 &&
               ComparePlaces(place, PlaceOf(s->rows.kept[order[at - 1]])) < 0)
            at--;
        VecInsertAt(order, at, i);
    }
    int at = std::min(s->anchor, s->cursor);
    int end = std::max(s->anchor, s->cursor);
    auto drawn = [&](int to) {
        if (at >= to) return;
        Str piece = CopyRange(win, at, to, format);
        AppendPiece(out, piece);
        StrFree(piece);
        at = to;
    };
    for (int ix : order) {
        const TextSelectionKeptRow& row = s->rows.kept[ix];
        drawn(std::min(end, row.start));
        AppendPiece(out, SelectedRowText(row, ends, source));
    }
    drawn(end);
    VecReset(order);
}

bool TextSelectionRowsFormat(const Window* win, SelectionFormat* out) {
    const WindowSelection* s = win->sel;
    RowEnds ends = RowEndsOf(s);
    int count = 0;
    *out = s->format;
    for (const TextSelectionKeptRow& row : s->rows.kept) {
        if (!len(SelectedRowText(row, ends, false))) continue;
        count++;
        if (EntityHasDrop(win->app, row.owner, &EntityDropT<TextViewState>)) {
            const auto* view =
                (const TextViewState*)EntityGet(win->app, row.owner);
            *out = view->format == TextViewFormat::Markdown
                       ? view->selectionFormat
                       : SelectionFormat::Plain;
        } else {
            *out = row.format;
        }
    }
    if (!count) return false;
    // More than one text takes the window's format, as when all are drawn.
    if (count > 1 || s->anchor != s->cursor) *out = s->format;
    return true;
}

void TextSelectionRowsCursorMoved(WindowSelection* s) {
    for (TextSelectionKeptRow& row : s->rows.kept)
        row.holds[1] = row.cut[1] = false;
    if (EndIsKept(s, 0)) s->unitHeld = false;
}

void TextSelectionRowsSwapEnds(WindowSelection* s) {
    for (TextSelectionKeptRow& row : s->rows.kept) {
        std::swap(row.holds[0], row.holds[1]);
        std::swap(row.local[0], row.local[1]);
        std::swap(row.cut[0], row.cut[1]);
        std::swap(row.before[0], row.before[1]);
        std::swap(row.after[0], row.after[1]);
    }
    std::swap(s->rows.ends[0], s->rows.ends[1]);
}

void TextSelectionRowsRelease(WindowSelection* s) {
    s->rows.dragLostRow = false;
    if (!len(s->rows.kept)) return;
    RowEnds ends = RowEndsOf(s);
    for (int i = len(s->rows.kept) - 1; i >= 0; i--) {
        TextSelectionKeptRow& row = s->rows.kept[i];
        if (IsCovered(row, ends)) continue;
        RowFree(&row);
        VecRemoveAt(s->rows.kept, i);
    }
}

void TextSelectionRowsNoteScroll(Window* win) {
    if (win->sel) win->sel->rows.scrolledAt = TimeNow();
}

static bool RowInSelection(const WindowSelection* s,
                           const TextSelectionKeptRow& row) {
    return row.scope == s->scope && row.containment == s->containment;
}

int TextSelectionEndpointAt(Window* win, Point at, int scope, int containment,
                            const Bounds* cell, bool* inside) {
    PaintCtx* paint = &win->paint;
    *inside = true;
    int hit = TextHitOffsetIn(paint, at.x, at.y, false, scope, nullptr, 0, cell,
                              containment);
    if (hit >= 0) return hit;
    int nearest = TextHitOffsetIn(paint, at.x, at.y, true, scope, nullptr, 0,
                                  cell, containment);
    if (nearest < 0 || cell) return nearest;
    Vec<TextSelectionKeptRow> rows;
    CollectRows(win, &rows, false);
    const TextSelectionKeptRow* hovered = nullptr;
    const TextSelectionKeptRow* before = nullptr;
    const TextSelectionKeptRow* first = nullptr;
    for (const TextSelectionKeptRow& row : rows) {
        if ((scope >= 0 && row.scope != scope) ||
            row.containment != containment)
            continue;
        const Bounds& box = row.box;
        if (box.Contains(at) && row.viewport.Contains(at) &&
            (!hovered || box.w * box.h < hovered->box.w * hovered->box.h))
            hovered = &row;
        if (box.y <= at.y && (!before || box.y > before->box.y)) before = &row;
        if (!first || box.y < first->box.y) first = &row;
    }
    const TextSelectionKeptRow* row = hovered  ? hovered
                                      : before ? before
                                               : first;
    int offset = nearest;
    if (row) {
        *inside = hovered != nullptr;
        if (!hovered && at.y >= row->bounds.Bottom()) {
            offset = row->end;
        } else if (!hovered && at.y < row->bounds.y) {
            offset = row->start;
        } else if (nearest < row->start || nearest > row->end) {
            offset = TextHitOffsetWithin(paint, at, {row->start, row->end});
            if (offset < 0) offset = row->start;
        }
    }
    RowsClear(&rows);
    return offset;
}

// Where `point` cuts the bytes of `hit`: 0 when it is above, all of them when
// it is below.
static int CutOf(PaintCtx* paint, const TextHit& hit, Point point) {
    Bounds line = hit.selectionBounds.h > 0 ? hit.selectionBounds : hit.bounds;
    int size = hit.atom || hit.blockPlugin ? 1 : len(hit.text);
    if (point.y < line.y) return 0;
    if (point.y >= line.Bottom()) return size;
    if (hit.atom || !hit.text.s)
        return point.x < hit.bounds.CenterX() ? 0 : size;
    Point at = {point.x - hit.bounds.x, point.y - hit.bounds.y};
    if (at.y < 0 || at.y > hit.bounds.h) at.y = hit.bounds.h * 0.5f;
    at.x = std::min(std::max(at.x, 0.f), hit.bounds.w);
    return TextHitLocal(paint, &hit, at);
}

// An end of the selection, against painted text.
struct RangeEnd {
    Point point;
    // The offset it is at in the run it is in, or -1.
    int offset = -1;
};

// What two ends take of the runs in `within`.
static void CollectRanges(Window* win, SelRange within, const RangeEnd ends[2],
                          Vec<SelRange>* out) {
    const WindowSelection* s = win->sel;
    for (const TextHit& hit : win->paint.texts) {
        if (hit.docOff < within.lo) continue;
        if (hit.docOff > within.hi) break;
        if (hit.scope != s->scope || hit.containment != s->containment)
            continue;
        SelRange range;
        if (hit.blockPlugin) {
            bool takes =
                CustomBlockIsSelected(hit.bounds, ends[0].point, ends[1].point);
            range = {0, takes ? 1 : 0};
        } else {
            int cuts[2];
            for (int e = 0; e < 2; e++) {
                int local = ends[e].offset - hit.docOff;
                bool isIn = ends[e].offset >= 0 && !hit.atom && local >= 0 &&
                            local <= len(hit.text);
                cuts[e] = isIn ? local : CutOf(&win->paint, hit, ends[e].point);
            }
            range = {std::min(cuts[0], cuts[1]), std::max(cuts[0], cuts[1])};
        }
        if (range.lo >= range.hi) continue;
        VecAppend(*out, SelRange{hit.docOff + range.lo, hit.docOff + range.hi});
    }
}

uint64_t TextSelectionRangesKey(const Window* win) {
    const PaintCtx& paint = win->paint;
    int ends[3] = {paint.selA, paint.selB, paint.selRanges ? 1 : 0};
    uint64_t key = Fnv1a64(1469598103934665603ULL, ends, sizeof(ends));
    if (paint.selRanges) {
        for (const SelRange& range : *paint.selRanges)
            key = Fnv1a64(key, &range, sizeof(range));
    }
    return key;
}

void TextSelectionRangesUpdate(Window* win) {
    WindowSelection* s = win->sel;
    PaintCtx& paint = win->paint;
    if (!s || paint.selA < 0 || !s->hasWindowPoints || s->hasAnchorCell ||
        s->selectAllOwner.IsValid()) {
        if (s) s->hasRanges = false;
        paint.selRanges = nullptr;
        return;
    }
    // The next frame is not painted yet: what the last one found stands.
    if (!len(paint.texts)) {
        paint.selRanges = s->hasRanges ? &s->ranges : nullptr;
        return;
    }
    paint.selRanges = nullptr;
    s->hasRanges = false;
    s->rows.covered = {std::min(s->anchor, s->cursor),
                       std::max(s->anchor, s->cursor)};
    VecClear(s->ranges);
    Vec<TextSelectionKeptRow> rows;
    CollectRows(win, &rows, false);
    int offsets[2] = {s->anchor, s->cursor};
    Point points[2] = {s->anchorPoint, s->cursorPoint};
    const TextSelectionKeptRow* in[2] = {};
    bool kept[2] = {};
    for (int e = 0; e < 2; e++) {
        TextSelectionRowsEnd& end = s->rows.ends[e];
        end = {};
        end.point = points[e];
        for (const TextSelectionKeptRow& row : s->rows.kept) {
            if (!row.holds[e]) continue;
            in[e] = &row;
            kept[e] = true;
            end.place = end.viewport = row.viewport;
        }
        for (int i = 0; i < len(rows) && !in[e]; i++) {
            if (offsets[e] >= rows[i].start && offsets[e] <= rows[i].end)
                in[e] = &rows[i];
        }
        if (!in[e] || kept[e]) continue;
        const TextSelectionKeptRow& row = *in[e];
        end.viewport = row.viewport;
        float x = std::max(row.box.x, row.viewport.x);
        float y = std::max(row.box.y, row.viewport.y);
        end.place = {x, y, std::min(row.box.Right(), row.viewport.Right()) - x,
                     std::min(row.box.Bottom(), row.viewport.Bottom()) - y};
        end.blank = !s->endInside[e] && !end.place.Contains(points[e]);
    }
    if (in[0] && in[1] && in[0] != in[1]) {
        RowPlace places[2] = {EndPlace(s, 0), EndPlace(s, 1)};
        int first = ComparePlaces(places[0], places[1]) <= 0 ? 0 : 1;
        int last = 1 - first;
        // hold_out_of_view_ends: an end out of view stops at the edge of its
        // list where it would pass the other end, as one under a header.
        if (points[last].y < points[first].y) {
            for (int e = 0; e < 2; e++) {
                if (!kept[e] || s->rows.ends[1 - e].blank) continue;
                const Bounds& list = in[e]->viewport;
                points[e]
                    .y = std::min(std::max(points[e].y, list.y), list.Bottom());
            }
        }
        RangeEnd ends[2];
        for (int e = 0; e < 2; e++) {
            ends[e].point = points[e];
            if (!kept[e] && !s->rows.ends[e].blank) ends[e].offset = offsets[e];
        }
        SelRange within = {kept[first] ? offsets[first] : in[first]->start,
                           kept[last] ? offsets[last] - 1 : in[last]->end};
        s->rows.covered = {within.lo, within.hi + 1};
        CollectRanges(win, within, ends, &s->ranges);
        // Mostly that is all of the text between the ends.
        bool all = !s->rows.ends[0].blank && !s->rows.ends[1].blank;
        int at = 0;
        int lo = std::min(offsets[0], offsets[1]);
        int hi = std::max(offsets[0], offsets[1]);
        for (const TextHit& hit : paint.texts) {
            if (!all || hit.docOff > within.hi) break;
            if (hit.docOff < within.lo || hit.scope != s->scope ||
                hit.containment != s->containment)
                continue;
            int size = hit.atom || hit.blockPlugin ? 1 : len(hit.text);
            SelRange want = {std::max(lo, hit.docOff),
                             std::min(hi, hit.docOff + size)};
            SelRange has;
            if (at < len(s->ranges) && s->ranges[at].lo < hit.docOff + size)
                has = s->ranges[at++];
            if (want.lo >= want.hi)
                all = has.lo >= has.hi;
            else
                all = want.lo == has.lo && want.hi == has.hi;
        }
        s->hasRanges = !all;
        paint.selRanges = all ? nullptr : &s->ranges;
    }
    RowsClear(&rows);
}

// What the text between two ends copies of `row`.
static TextSelectionRowText CopyRowBetween(Window* win,
                                           const TextSelectionKeptRow& row,
                                           const RangeEnd ends[2]) {
    PaintCtx& paint = win->paint;
    Vec<SelRange> ranges;
    CollectRanges(win, {row.start, row.end}, ends, &ranges);
    const Vec<SelRange>* previous = paint.selRanges;
    paint.selRanges = &ranges;
    TextSelectionRowText out = CopyRow(win, row.start, row.end);
    paint.selRanges = previous;
    VecReset(ranges);
    return out;
}

void TextSelectionRowsCapture(Window* win) {
    WindowSelection* s = win->sel;
    if (!s) return;
    TextSelectionRows& rows = s->rows;
    RowsClear(&rows.before);
    rows.following = false;
    bool scrolled =
        rows.scrolledAt > 0 && TimeNow() - rows.scrolledAt < kScrollFrameLimit;
    rows.scrolledAt = 0;
    rows.scrolled = scrolled;
    bool active =
        len(rows.kept) > 0 ||
        (s->anchor >= 0 && (s->gesture.selecting || WindowSelectionHas(win)));
    if (!active || s->pendingReflow.owner.IsValid() ||
        s->touchSource.entity.IsValid() || s->selectAllOwner.IsValid())
        return;
    rows.following = true;
    CollectRows(win, &rows.before, scrolled || len(rows.kept) > 0);
    int ends[2] = {s->anchor, s->cursor};
    int lo = std::min(ends[0], ends[1]);
    int hi = std::max(ends[0], ends[1]);
    SelectionFormat format = WindowSelectionFormat(win);
    SelRange covered = {lo, hi};
    if (s->hasWindowPoints) covered = rows.covered;
    for (TextSelectionKeptRow& row : rows.before) {
        if (!RowInSelection(s, row)) continue;
        for (int i = 0; i < 2; i++) {
            row.holds[i] =
                ends[i] >= row.start && ends[i] <= row.end && !EndIsKept(s, i);
            row.local[i] = ends[i] - row.start;
        }
        // Between the texts at the ends, or the one text both are in.
        bool isBetween = covered.lo < row.end && covered.hi > row.start;
        row.selected = row.holds[0] || row.holds[1] || isBetween;
        // Only a scroll carries a row out of view with its text. A drag may
        // still reach any row.
        if (!scrolled || !(row.selected || s->gesture.selecting)) continue;
        // The word or line that clicks select in a TextView is its own
        // (local_selection), and goes with it.
        if (row.owner.IsValid() && row.holds[0] && row.holds[1] &&
            s->unitHeld && lo == s->unitStart && hi == s->unitEnd)
            continue;
        RangeEnd none[2];
        none[0].point = {-kBeyond, -kBeyond};
        none[1].point = {kBeyond, kBeyond};
        row.whole = CopyRowBetween(win, row, none);
        row.copied = true;
        row.format = format;
        RangeEnd at[2];
        at[0].point = s->anchorPoint;
        at[1].point = s->cursorPoint;
        for (int i = 0; i < 2; i++) {
            if (row.holds[i] && !s->rows.ends[i].blank) at[i].offset = ends[i];
            row.cut[i] = at[i].offset >= 0 ||
                         (s->hasWindowPoints && at[i].point.y >= row.bounds.y &&
                          at[i].point.y < row.bounds.Bottom());
            if (!row.cut[i]) continue;
            RangeEnd before[2] = {none[0], at[i]};
            RangeEnd after[2] = {at[i], none[1]};
            row.before[i] = CopyRowBetween(win, row, before);
            row.after[i] = CopyRowBetween(win, row, after);
        }
        if (row.cut[0] && row.cut[1])
            row.between = CopyRowBetween(win, row, at);
    }
}

// A row drawn in both of the last two frames.
struct RowSurvivor {
    // As the last frame left it.
    const TextSelectionKeptRow* row = nullptr;
    Bounds before;
    Bounds beforeViewport;
    Bounds viewport;
    Point delta;
    int start = 0;

    bool Moved() const { return delta.x != 0 || delta.y != 0; }
};

// The survivors in the same list as `row`, by the clip of its viewport. A row
// that clips its own text reports that clip instead; then they are those in
// one column with it, and nothing tells for sure which list it is in.
struct ListRows {
    const Vec<RowSurvivor>* survivors;
    const TextSelectionKeptRow* row;
    bool shareViewport = false;
    // How many elements with ids they share with the row, at least `depth`.
    int depth = 0;

    ListRows(const Vec<RowSurvivor>& all, const TextSelectionKeptRow& missing,
             int depth)
        : survivors(&all), row(&missing), depth(depth) {
        for (const RowSurvivor& s : all)
            shareViewport |= SameBounds(s.beforeViewport, missing.viewport) &&
                             CommonAncestors(*s.row, missing) >= depth;
        int most = depth;
        for (const RowSurvivor& s : all) {
            int common = CommonAncestors(*s.row, missing);
            if (common > most && IsNear(s)) most = common;
        }
        this->depth = most;
    }

    bool IsNear(const RowSurvivor& s) const {
        if (shareViewport) return SameBounds(s.beforeViewport, row->viewport);
        return s.before.x < row->bounds.Right() && row->bounds.x < s.before
                                                                       .Right();
    }

    bool Has(const RowSurvivor& s) const {
        return IsNear(s) && CommonAncestors(*s.row, *row) >= depth;
    }

    const RowSurvivor* Nearest(bool moved) const {
        const RowSurvivor* best = nullptr;
        float bestDistance = 0;
        for (const RowSurvivor& s : *survivors) {
            if (!Has(s) || (moved && !s.Moved())) continue;
            float distance = fabsf(s.before.x - row->bounds.x) +
                             fabsf(s.before.y - row->bounds.y);
            if (!best || distance < bestDistance) {
                best = &s;
                bestDistance = distance;
            }
        }
        return best;
    }
};

enum class RowDeparture : uint8_t {
    // The rows on both sides of it are still there.
    Removed,
    ScrolledOut,
    // Removing the first or last rows looks like the application scrolling
    // them out, or a layout change pushing them out.
    Unknown
};

// Tells why `row` is no longer drawn. `neighbor` is a row of its list.
static RowDeparture DepartureOf(const ListRows& list, bool scrolled,
                                const RowSurvivor** neighbor) {
    const TextSelectionKeptRow& row = *list.row;
    *neighbor = nullptr;
    const RowSurvivor* nearest = list.Nearest(false);
    if (!nearest) return RowDeparture::Unknown;
    if (scrolled) {
        // Rows leave a virtual list from the outside in, on the side they
        // scroll to.
        bool above = false;
        bool below = false;
        for (const RowSurvivor& s : *list.survivors) {
            if (!s.Moved() || !SameBounds(s.beforeViewport, row.viewport))
                continue;
            bool vertical = fabsf(s.delta.y) >= fabsf(s.delta.x);
            float gap = vertical ? s.before.y - row.bounds.y
                                 : s.before.x - row.bounds.x;
            above |= gap < -kEdgeTolerance;
            below |= gap > kEdgeTolerance;
        }
        if (above && below) return RowDeparture::Removed;
        // Text that stands still while the list scrolls, as over it, tells
        // nothing about the rows.
        const RowSurvivor* moved = list.Nearest(true);
        if (!moved) return RowDeparture::Unknown;
        Bounds at = row.bounds;
        at.x += moved->delta.x;
        at.y += moved->delta.y;
        Bounds viewport = moved->viewport;
        if (!list.shareViewport) {
            for (const RowSurvivor& s : *list.survivors) {
                if (list.Has(s) && s.Moved())
                    viewport = UnionBounds(viewport, s.viewport);
            }
        }
        if (IsOutside(at, viewport)) {
            *neighbor = moved;
            return RowDeparture::ScrolledOut;
        }
    }
    *neighbor = nearest;
    if (!list.shareViewport) return RowDeparture::Unknown;
    bool before = false;
    bool after = false;
    for (const RowSurvivor& s : *list.survivors) {
        if (!list.Has(s)) continue;
        float dy = s.before.y - row.bounds.y;
        float order = dy != 0 ? dy : s.before.x - row.bounds.x;
        before |= order < 0;
        after |= order > 0;
    }
    return before && after ? RowDeparture::Removed : RowDeparture::Unknown;
}

// Where an end of the selection still drawn is, and how far it moved.
struct EndMovement {
    bool drawn = false;
    Point delta;
    Bounds place;
    Bounds viewport;
    const TextSelectionKeptRow* row = nullptr;
};

// Whether an end stands beside a list, but does not scroll with it. The text
// between them changes with every scroll, so there is no saying what of a row
// out of view is selected.
static bool IsAdrift(const EndMovement ends[2], const TextSelectionKeptRow& row,
                     int depth, const Bounds& list, Point delta) {
    for (int i = 0; i < 2; i++) {
        const EndMovement& end = ends[i];
        // The rows of one list may grow apart.
        if (!end.drawn || (CommonAncestors(*end.row, row) >= depth &&
                           IsClipOfRow(end.viewport, list)))
            continue;
        float apart = std::max(fabsf(end.delta.x - delta.x),
                               fabsf(end.delta.y - delta.y));
        float bottom = std::min(end.place.Bottom(), end.viewport.Bottom());
        float top = std::max(end.place.y, end.viewport.y);
        if (apart > kEdgeTolerance && top < list.Bottom() - kEdgeTolerance &&
            list.y < bottom - kEdgeTolerance)
            return true;
    }
    return false;
}

bool TextSelectionRowsFollow(Window* win, const TextSelectionReflow& reflow) {
    WindowSelection* s = win->sel;
    if (!s || !s->rows.following || s->anchor < 0) return false;
    TextSelectionRows& rows = s->rows;
    rows.following = false;
    bool scrolled = rows.scrolled;
    Vec<TextSelectionKeptRow> now;
    Vec<int> matches;
    Vec<RowSurvivor> survivors;
    // The rows are not theirs to free.
    Vec<TextSelectionKeptRow> lists;
    RowTable table;
    CollectRows(win, &now, scrolled || len(rows.kept) > 0);
    RowTableBuild(&table, &now);
    {
        RowTable unique;
        RowTableBuild(&unique, &rows.before);
    }
    // The lists with rows out of view, as the last frame left them.
    for (const TextSelectionKeptRow& row : rows.kept) {
        bool listed = false;
        for (const TextSelectionKeptRow& list : lists)
            listed |= SameBounds(list.viewport, row.viewport) &&
                      list.listDepth == row.listDepth &&
                      CommonAncestors(list, row) >= row.listDepth;
        if (!listed) VecAppend(lists, row);
    }
    for (const TextSelectionKeptRow& row : rows.before) {
        int match = row.known ? RowFind(table, now, row) : -1;
        if (match >= 0 && !now[match].known) match = -1;
        VecAppend(matches, match);
        if (match < 0) continue;
        RowSurvivor survivor;
        survivor.row = &row;
        survivor.before = row.bounds;
        survivor.beforeViewport = row.viewport;
        survivor.viewport = now[match].viewport;
        survivor.delta = {now[match].bounds.x - row.bounds.x,
                          now[match].bounds.y - row.bounds.y};
        survivor.start = row.start;
        VecAppend(survivors, survivor);
        now[match].matched = true;
    }

    int endRow[2] = {-1, -1};
    int offsets[2] = {s->anchor, s->cursor};
    Point points[2] = {s->anchorPoint, s->cursorPoint};
    EndMovement ends[2];
    for (int i = 0; i < len(rows.before); i++) {
        for (int e = 0; e < 2; e++) {
            if (!rows.before[i].holds[e]) continue;
            endRow[e] = i;
            if (matches[i] < 0) continue;
            const TextSelectionKeptRow& at = now[matches[i]];
            ends[e].delta = {at.bounds.x - rows.before[i].bounds.x,
                             at.bounds.y - rows.before[i].bounds.y};
            ends[e].place = at.bounds;
            ends[e].viewport = at.viewport;
            ends[e].row = &rows.before[i];
            // While a drag goes on its cursor may be anywhere for a moment.
            ends[e].drawn = e == 0 || !s->gesture.selecting;
            offsets[e] =
                at.start + std::min(rows.before[i].local[e], at.end - at.start);
            points[e].x += ends[e].delta.x;
            points[e].y += ends[e].delta.y;
        }
    }

    bool lost = false;
    bool changed = false;
    RowEnds places = RowEndsOf(s);
    // The rows drawn again take over the place of the ones they replace.
    for (int i = len(rows.kept) - 1; i >= 0; i--) {
        TextSelectionKeptRow& row = rows.kept[i];
        int found = -1;
        for (int j = 0; j < len(now) && found < 0; j++) {
            const TextSelectionKeptRow& at = now[j];
            if (at.matched || at.scope != row.scope ||
                at.containment != row.containment || at.hash != row.hash)
                continue;
            bool same = row.owner.IsValid() && at.owner == row.owner;
            if (same || (at.known && row.path && at.path == row.path &&
                         at.owner.IsValid() == row.owner.IsValid()))
                found = j;
        }
        if (found < 0) continue;
        const TextSelectionKeptRow& at = now[found];
        for (int e = 0; e < 2; e++) {
            if (!row.holds[e]) continue;
            offsets[e] = at.start + row.local[e];
            points[e].x += at.bounds.x - row.bounds.x;
            points[e].y += at.bounds.y - row.bounds.y;
            ends[e] = {};
        }
        RowFree(&row);
        VecRemoveAt(rows.kept, i);
        changed = true;
    }

    // The rows still out of view move with the ones in view next to them.
    for (int i = len(rows.kept) - 1; i >= 0; i--) {
        TextSelectionKeptRow& row = rows.kept[i];
        bool isEnd = row.holds[0] || row.holds[1];
        bool needed = IsCovered(row, places);
        ListRows list(survivors, row, row.listDepth);
        const RowSurvivor* beside = nullptr;
        if (list.shareViewport) {
            if (scrolled) beside = list.Nearest(true);
            if (!beside) beside = list.Nearest(false);
        }
        bool drop = !beside;
        if (!beside) {
            lost |= needed;
        } else {
            row.bounds.x += beside->delta.x;
            row.bounds.y += beside->delta.y;
            row.viewport = beside->viewport;
            for (int e = 0; e < 2; e++) {
                if (!row.holds[e]) continue;
                points[e].x += beside->delta.x;
                points[e].y += beside->delta.y;
            }
            if (IsAdrift(ends, row, row.listDepth, row.viewport,
                         beside->delta)) {
                lost |= isEnd;
                drop = true;
            } else if (IsShown(row.bounds, row.viewport)) {
                // Back in view, yet not drawn: the list no longer has it.
                lost |= needed;
                drop = true;
            }
        }
        if (drop) {
            RowFree(&row);
            VecRemoveAt(rows.kept, i);
            changed = true;
        }
    }

    bool endGone = false;
    // From the last to the first, so that rows below their list end up in
    // document order when each new one goes before those already there.
    Vec<int> leading;
    for (int i = len(rows.before) - 1; i >= 0; i--) {
        TextSelectionKeptRow& row = rows.before[i];
        if (matches[i] >= 0 || !row.known || !RowInSelection(s, row)) continue;
        if (!row.selected && !s->gesture.selecting) continue;
        bool isEnd = row.holds[0] || row.holds[1];
        ListRows list(survivors, row, 0);
        const RowSurvivor* neighbor = nullptr;
        RowDeparture departure = DepartureOf(list, scrolled, &neighbor);
        if (departure == RowDeparture::ScrolledOut && list.shareViewport &&
            !IsAdrift(ends, row, list.depth, neighbor->viewport,
                      neighbor->delta) &&
            row.copied) {
            TextSelectionKeptRow out = row;
            row.whole = row.between = {};
            for (int e = 0; e < 2; e++) {
                row.before[e] = {};
                row.after[e] = {};
                if (!row.holds[e]) continue;
                points[e].x += neighbor->delta.x;
                points[e].y += neighbor->delta.y;
            }
            out.bounds.x += neighbor->delta.x;
            out.bounds.y += neighbor->delta.y;
            out.viewport = neighbor->viewport;
            out.listDepth = list.depth;
            out.leads = row.start < neighbor->start;
            if (!out.leads) out.order = --rows.trailOrder;
            VecAppend(rows.kept, out);
            if (out.leads) VecAppend(leading, len(rows.kept) - 1);
            changed = true;
            continue;
        }
        endGone |= isEnd;
        if (departure == RowDeparture::Removed) continue;
        if (departure == RowDeparture::ScrolledOut && list.shareViewport &&
            row.copied)
            continue;
        // Only a list that scrolled rows out is known to draw no more than
        // those in view. Elsewhere, text that goes was removed.
        bool followed = false;
        for (const TextSelectionKeptRow& other : lists) {
            // What the text shares more with than the list may be its row, or
            // a group of rows. Text goes from a row still in view, too.
            bool inView = false;
            for (const RowSurvivor& at : survivors) {
                if (CommonAncestors(*at.row, row) <= other.listDepth) continue;
                Bounds place = row.bounds;
                place.x += at.delta.x;
                place.y += at.delta.y;
                inView |= !IsOutside(place, at.viewport);
            }
            followed |= !inView && IsClipOfRow(row.viewport, other.viewport) &&
                        CommonAncestors(other, row) >= other.listDepth;
        }
        if (departure == RowDeparture::Unknown && !followed) {
            if (!neighbor) lost |= row.selected && scrolled;
            continue;
        }
        // The text between the rows out of view and those in view would have
        // a hole where this one was.
        lost |= row.selected;
        if (neighbor) {
            for (int e = 0; e < 2; e++) {
                if (endRow[e] < 0 || endRow[e] == i) continue;
                bool before = rows.before[endRow[e]].start < row.start;
                lost |= before == (row.start < neighbor->start);
            }
            rows.dragLostRow = true;
        }
    }
    for (int i = len(leading) - 1; i >= 0; i--)
        rows.kept[leading[i]].order = ++rows.leadOrder;
    if (rows.dragLostRow && len(rows.kept)) {
        // The drag may still reach past the row it lost, to a header or
        // another list. Rows kept around that would be copied with a hole.
        lost |= TextSelectionRowsHave(win, {}) || EndIsKept(s, 0) ||
                EndIsKept(s, 1);
        RowsClear(&rows.kept);
    }

    // The rows out of view stand before the first or after the last row
    // drawn in their list.
    for (TextSelectionKeptRow& row : rows.kept) {
        bool placed = false;
        for (const TextSelectionKeptRow& at : now) {
            if (!RowInSelection(s, at) ||
                !IsClipOfRow(at.viewport, row.viewport) ||
                CommonAncestors(at, row) < row.listDepth)
                continue;
            int offset = row.leads ? at.start : at.end;
            if (!placed ||
                (row.leads ? offset < row.start : offset > row.start))
                row.start = offset;
            placed = true;
        }
        if (!placed) lost = true;
        for (int e = 0; e < 2; e++) {
            if (row.holds[e]) offsets[e] = row.start;
        }
    }
    bool kept = len(rows.kept) > 0;
    RowsClear(&now);
    VecReset(matches);
    VecReset(survivors);
    VecReset(lists);
    VecReset(leading);

    lost |= endGone;
    if (lost) {
        // A view that leaves out the blocks out of its own view keeps their
        // source range until they are painted again.
        bool painted = false;
        for (const PaintedTextSourceView& view : win->paint.textSourceViews)
            painted |= view.owner == reflow.owner;
        if (!kept && !changed && painted && reflow.owner.IsValid() &&
            !reflow.cursorOwner.IsValid())
            return false;
        WindowSelectionClear(win);
        WindowRequestAnimationFrame(win);
        return true;
    }
    if (!kept && !changed && reflow.owner.IsValid()) return false;
    if (offsets[0] == s->anchor && offsets[1] == s->cursor && !changed) {
        s->anchorPoint = points[0];
        s->cursorPoint = points[1];
        return kept;
    }
    if (s->unitHeld) {
        if (EndIsKept(s, 0)) {
            s->unitHeld = false;
        } else {
            s->unitStart += offsets[0] - s->anchor;
            s->unitEnd += offsets[0] - s->anchor;
        }
    }
    if (s->hasAnchorCell && ends[0].drawn) {
        s->anchorCell.x += ends[0].delta.x;
        s->anchorCell.y += ends[0].delta.y;
    }
    s->anchor = offsets[0];
    s->cursor = offsets[1];
    s->anchorPoint = points[0];
    s->cursorPoint = points[1];
    if (kept) s->anchorParticipant = {};
    s->touchGeometryStart = -1;
    s->touchGeometryEnd = -1;
    WindowSelectionApply(win);
    WindowRequestAnimationFrame(win);
    return true;
}

} // namespace gpui
