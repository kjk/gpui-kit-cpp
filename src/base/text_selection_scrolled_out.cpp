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
            added.viewport = hit.contentMask;
            added.start = hit.docOff;
            added.end = hit.docOff + size;
            added.hash = seed;
            if (!VecAppend(*rows, added)) return;
            row = &(*rows)[len(*rows) - 1];
        } else {
            row->bounds = UnionBounds(row->bounds, hit.bounds);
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

// What of `row` lies between the ends of the selection.
static Str SelectedRowText(const TextSelectionKeptRow& row,
                           const RowPlace ends[2], bool source) {
    const TextSelectionRowText* text = &row.whole;
    if (row.holds[0] && row.holds[1]) {
        text = &row.between;
    } else {
        int first = ComparePlaces(ends[0], ends[1]) <= 0 ? 0 : 1;
        RowPlace place = PlaceOf(row);
        if (ComparePlaces(place, ends[first]) < 0 ||
            ComparePlaces(place, ends[1 - first]) > 0)
            return {};
        if (row.holds[first]) text = &row.after[first];
        if (row.holds[1 - first]) text = &row.before[1 - first];
    }
    return source ? text->source : text->plain;
}

bool TextSelectionRowsHave(const Window* win, EntityId owner) {
    const WindowSelection* s = win ? win->sel : nullptr;
    if (!s || !len(s->rows.kept)) return false;
    RowPlace ends[2] = {EndPlace(s, 0), EndPlace(s, 1)};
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
    RowPlace ends[2] = {EndPlace(s, 0), EndPlace(s, 1)};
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
    RowPlace ends[2] = {EndPlace(s, 0), EndPlace(s, 1)};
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
    RowPlace ends[2] = {EndPlace(s, 0), EndPlace(s, 1)};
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
    for (TextSelectionKeptRow& row : s->rows.kept) row.holds[1] = false;
    if (EndIsKept(s, 0)) s->unitHeld = false;
}

void TextSelectionRowsSwapEnds(WindowSelection* s) {
    for (TextSelectionKeptRow& row : s->rows.kept) {
        std::swap(row.holds[0], row.holds[1]);
        std::swap(row.local[0], row.local[1]);
        std::swap(row.before[0], row.before[1]);
        std::swap(row.after[0], row.after[1]);
    }
}

void TextSelectionRowsRelease(WindowSelection* s) {
    s->rows.dragLostRow = false;
    if (!len(s->rows.kept)) return;
    RowPlace ends[2] = {EndPlace(s, 0), EndPlace(s, 1)};
    for (int i = len(s->rows.kept) - 1; i >= 0; i--) {
        TextSelectionKeptRow& row = s->rows.kept[i];
        if (row.holds[0] || row.holds[1] ||
            len(SelectedRowText(row, ends, false)) > 0)
            continue;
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
    for (TextSelectionKeptRow& row : rows.before) {
        if (!RowInSelection(s, row)) continue;
        for (int i = 0; i < 2; i++) {
            row.holds[i] =
                ends[i] >= row.start && ends[i] <= row.end && !EndIsKept(s, i);
            row.local[i] = ends[i] - row.start;
        }
        row.selected =
            row.holds[0] || row.holds[1] || (lo < row.end && hi > row.start);
        // Only a scroll carries a row out of view with its text. A drag may
        // still reach any row.
        if (!scrolled || !(row.selected || s->gesture.selecting)) continue;
        row.whole = CopyRow(win, row.start, row.end);
        row.copied = true;
        row.format = format;
        if (row.holds[0] && row.holds[1]) row.between = CopyRow(win, lo, hi);
        for (int i = 0; i < 2; i++) {
            if (!row.holds[i]) continue;
            row.before[i] = CopyRow(win, row.start, ends[i]);
            row.after[i] = CopyRow(win, ends[i], row.end);
        }
    }
}

// A row drawn in both of the last two frames.
struct RowSurvivor {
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

    ListRows(const Vec<RowSurvivor>& all, const TextSelectionKeptRow& missing)
        : survivors(&all), row(&missing) {
        for (const RowSurvivor& s : all)
            shareViewport |= SameBounds(s.beforeViewport, missing.viewport);
    }

    bool Has(const RowSurvivor& s) const {
        if (shareViewport) return SameBounds(s.beforeViewport, row->viewport);
        return s.before.x < row->bounds.Right() && row->bounds.x < s.before
                                                                       .Right();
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
};

// Whether an end stands beside a list, but does not scroll with it. The text
// between them changes with every scroll, so there is no saying what of a row
// out of view is selected.
static bool IsAdrift(const EndMovement ends[2], const Bounds& list,
                     Point delta) {
    for (int i = 0; i < 2; i++) {
        const EndMovement& end = ends[i];
        if (!end.drawn || SameBounds(end.viewport, list)) continue;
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
    Vec<Bounds> lists;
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
        for (const Bounds& list : lists)
            listed |= SameBounds(list, row.viewport);
        if (!listed) VecAppend(lists, row.viewport);
    }
    for (const TextSelectionKeptRow& row : rows.before) {
        int match = row.known ? RowFind(table, now, row) : -1;
        if (match >= 0 && !now[match].known) match = -1;
        VecAppend(matches, match);
        if (match < 0) continue;
        RowSurvivor survivor;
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
    RowPlace places[2] = {EndPlace(s, 0), EndPlace(s, 1)};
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
        bool needed = isEnd || len(SelectedRowText(row, places, false)) > 0;
        ListRows list(survivors, row);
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
            if (IsAdrift(ends, row.viewport, beside->delta)) {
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
        ListRows list(survivors, row);
        const RowSurvivor* neighbor = nullptr;
        RowDeparture departure = DepartureOf(list, scrolled, &neighbor);
        if (departure == RowDeparture::ScrolledOut && list.shareViewport &&
            !IsAdrift(ends, neighbor->viewport, neighbor->delta) &&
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
        for (const Bounds& other : lists)
            followed |= IsClipOfRow(row.viewport, other);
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
                !SameBounds(at.viewport, row.viewport))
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
        // A selection in one document whose view keeps it outlives its rows:
        // the source range stands until they are painted again.
        if (!kept && !changed && reflow.owner.IsValid() &&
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
