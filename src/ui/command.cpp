#include "ui/i18n.h"
#include "base/layout_direction.h"
#include "ui/lib.h"
#include "ui/command.h"
#include "ui/label.h"
#include "ui/input.h"
#include "ui/icon.h"
#include "ui/spinner.h"
#include "ui/virtual_list.h"
#include "base/scroll_bounce.h"
#include "base/virtual_list.h"
#include "base/actions.h"
#include "base/input_keys.h"
#include "gpui/keymap.h"

namespace gpui {

namespace component {

// The rows a palette is made of. Standard rows take a template height;
// MeasureRows lays out only the visible ones once the list width is
// known. Before that, only a visible custom row has its own height. One
// outside the visible range is not built. These are the heights a row takes
// when it cannot be laid out — a model installed without a Ctx, as the tests do
// — and SEPARATOR_ROW_HEIGHT, which Rust does not measure either: a one-pixel
// rule with a little air on either side.
//
// An item row is px_2 py_1p5 over text_sm, a heading the same over text_xs:
// their text's line box (GPUI's default phi line height) and py_1p5 above
// and below it.
static const float kItemRowH = 14.f * kLineHeight + 12.f;
static const float kHeadingRowH = 12.f * kLineHeight + 12.f;
static const float kSeparatorRowH = 9.f;

Str CommandContext() {
    return StrL("Command");
}

void CommandInitKeys() {
    static uint32_t bound = 0;
    if (bound == KeymapGeneration()) {
        return;
    }
    bound = KeymapGeneration();
    const char* ctx = "Command";
    KeyBinding bindings[] = {
        {"escape", action::Cancel(), ctx},
        {"enter", action::Confirm(), ctx},
        {"up", action::SelectUp(), ctx},
        {"down", action::SelectDown(), ctx},
    };
    KeymapBind(bindings, (int)(sizeof(bindings) / sizeof(bindings[0])));
}

CommandEntry CommandEntryOf(const CommandItem& item) {
    CommandEntry e;
    e.kind = CommandEntryKind::Item;
    e.item = item;
    return e;
}
CommandEntry CommandEntryOf(const CommandGroup& group) {
    CommandEntry e;
    e.kind = CommandEntryKind::Group;
    e.group = group;
    return e;
}
CommandEntry CommandSeparatorEntry() {
    CommandEntry e;
    e.kind = CommandEntryKind::Separator;
    return e;
}

bool CommandItemMatches(const CommandItem* item, Str query) {
    if (!item) {
        return false;
    }
    if (len(query) == 0) {
        return true;
    }
    if (LabelQueryMatches(item->label, query)) {
        return true;
    }
    for (int i = 0; i < item->nKeywords; i++) {
        if (LabelQueryMatches(item->keywords[i], query)) {
            return true;
        }
    }
    return false;
}

// `query.trim()`: the whitespace a caller typed either side of the term is
// not part of it.
static Str TrimQuery(Str s) {
    return StrTrim(s);
}

static Str AppliedQuery(const CommandState* s) {
    return Str(s->applied.els, len(s->applied));
}
Str CommandState::HighlightedQuery() const {
    return highlightMatches && searchable && filterable ? AppliedQuery(this)
                                                        : Str{};
}

static bool SameQuery(Str a, Str b) {
    if (len(a) != len(b)) {
        return false;
    }
    for (int i = 0; i < len(a); i++) {
        if (a.s[i] != b.s[i]) {
            return false;
        }
    }
    return true;
}
static void SetApplied(CommandState* s, Str q) {
    s->applied.len = 0;
    for (int i = 0; i < len(q); i++) {
        VecAppend(s->applied, q.s[i]);
    }
}

static const CommandItem* ItemOfMatch(const CommandState* s, int matchIx) {
    if (!s || matchIx < 0 || matchIx >= len(s->matched)) {
        return nullptr;
    }
    const CommandMatch& m = s->matched[matchIx];
    if (m.entry < 0 || m.entry >= s->nEntries) {
        return nullptr;
    }
    const CommandEntry& e = s->entries[m.entry];
    if (e.kind == CommandEntryKind::Item) {
        return &e.item;
    }
    if (e.kind == CommandEntryKind::Group && m.itemIx >= 0 &&
        m.itemIx < e.group.nItems) {
        return &e.group.items[m.itemIx];
    }
    return nullptr;
}

static bool ItemMatchesQuery(const CommandState* s, const CommandItem* item,
                             Str query) {
    if (!s->searchable || !s->filterable || len(query) == 0) {
        return true;
    }
    return CommandItemMatches(item, query);
}

static float RowHeight(const CommandRow& row) {
    switch (row.kind) {
        case CommandRowKind::Separator:
            return kSeparatorRowH;
        case CommandRowKind::Heading:
            return kHeadingRowH;
        case CommandRowKind::Item:
            break;
    }
    return kItemRowH;
}

// CommandEntry::same_layout, folded into one number: FNV-1a over what
// filtering and measuring read — label, keywords, icon, action, checked,
// disabled, a group's heading and its item count, and the entry kinds.
static void LayoutHashBytes(uint64_t* h, const void* p, int n) {
    *h = Fnv1a64(*h, p, (size_t)n);
}
static void LayoutHashStr(uint64_t* h, Str s) {
    int n = len(s);
    LayoutHashBytes(h, &n, (int)sizeof(n));
    if (n > 0) {
        LayoutHashBytes(h, s.s, n);
    }
}
// False for an item with a custom child, which is never the same layout:
// the child can read state outside the item, so only laying it out again
// tells whether its height changed.
static bool LayoutHashItem(uint64_t* h, const CommandItem& it) {
    if (it.content) {
        return false;
    }
    LayoutHashStr(h, it.label);
    LayoutHashBytes(h, &it.nKeywords, (int)sizeof(it.nKeywords));
    for (int i = 0; i < it.nKeywords; i++) {
        LayoutHashStr(h, it.keywords[i]);
    }
    uint32_t icon = (uint32_t)it.icon;
    LayoutHashBytes(h, &icon, (int)sizeof(icon));
    LayoutHashBytes(h, &it.action, (int)sizeof(it.action));
    LayoutHashBytes(h, &it.actionArg, (int)sizeof(it.actionArg));
    LayoutHashStr(h, it.actionContext ? Str(it.actionContext) : Str{});
    uint8_t flags = (uint8_t)((it.checked ? 1 : 0) | (it.disabled ? 2 : 0));
    LayoutHashBytes(h, &flags, 1);
    return true;
}

// The model's fingerprint, or 0 for one that must be measured whatever came
// before it.
static uint64_t ModelLayoutKey(const CommandEntry* entries, int n,
                               bool searchable, bool filterable) {
    uint64_t h = kFnv1aBasis64;
    uint8_t flags = (uint8_t)((searchable ? 1 : 0) | (filterable ? 2 : 0));
    LayoutHashBytes(&h, &flags, 1);
    LayoutHashBytes(&h, &n, (int)sizeof(n));
    for (int i = 0; i < n; i++) {
        const CommandEntry& e = entries[i];
        uint8_t kind = (uint8_t)e.kind;
        LayoutHashBytes(&h, &kind, 1);
        if (e.kind == CommandEntryKind::Item) {
            if (!LayoutHashItem(&h, e.item)) {
                return 0;
            }
        } else if (e.kind == CommandEntryKind::Group) {
            LayoutHashStr(&h, e.group.heading);
            LayoutHashBytes(&h, &e.group.nItems, (int)sizeof(e.group.nItems));
            for (int j = 0; j < e.group.nItems; j++) {
                if (!LayoutHashItem(&h, e.group.items[j])) {
                    return 0;
                }
            }
        }
    }
    return h ? h : 1;
}

// update_matches: the visible rows and the matching items, for the query the
// field now holds. The index path an item reports is its place in the model
// as it was given — an ungrouped item is section 0 and its own position, so
// filtering never moves it onto somebody else's row.
static void UpdateMatches(CommandState* s, Str query) {
    s->rows.len = 0;
    s->matched.len = 0;
    bool hasUngrouped = false;
    for (int i = 0; i < s->nEntries; i++) {
        if (s->entries[i].kind == CommandEntryKind::Item) {
            hasUngrouped = true;
            break;
        }
    }
    int ungroupedIx = 0;
    int groupIx = 0;
    // A separator is only drawn once something follows it, which drops the
    // leading, trailing and doubled ones a filtered list leaves behind.
    bool pendingSeparator = false;

    // A separator waits until something matches below it.
    auto flushSeparator = [&]() {
        if (pendingSeparator) {
            CommandRow sep;
            sep.kind = CommandRowKind::Separator;
            VecAppend(s->rows, sep);
            pendingSeparator = false;
        }
    };
    // One matching item: its match record, and the row that shows it.
    auto addItem = [&](int entryIx, int itemIx, IndexPath path,
                       const CommandItem& it) {
        CommandMatch m;
        m.entry = entryIx;
        m.itemIx = itemIx;
        m.path = path;
        m.row = len(s->rows);
        m.disabled = it.disabled;
        m.data = it.data;
        VecAppend(s->matched, m);
        CommandRow row;
        row.kind = CommandRowKind::Item;
        row.match = len(s->matched) - 1;
        VecAppend(s->rows, row);
    };
    for (int entryIx = 0; entryIx < s->nEntries; entryIx++) {
        const CommandEntry& e = s->entries[entryIx];
        if (e.kind == CommandEntryKind::Separator) {
            pendingSeparator = len(s->rows) > 0;
            continue;
        }
        if (e.kind == CommandEntryKind::Item) {
            int itemIx = ungroupedIx++;
            if (!ItemMatchesQuery(s, &e.item, query)) {
                continue;
            }
            flushSeparator();
            addItem(entryIx, 0, IndexPathNew(itemIx).Section(0), e.item);
            continue;
        }

        int section = groupIx + (hasUngrouped ? 1 : 0);
        groupIx++;
        bool any = false;
        for (int i = 0; i < e.group.nItems; i++) {
            if (ItemMatchesQuery(s, &e.group.items[i], query)) {
                any = true;
                break;
            }
        }
        if (!any) {
            continue;
        }
        flushSeparator();
        // The heading is hidden while every item in the group is filtered out,
        // which the check above is.
        if (len(e.group.heading) > 0) {
            CommandRow heading;
            heading.kind = CommandRowKind::Heading;
            heading.heading = e.group.heading;
            VecAppend(s->rows, heading);
        }
        for (int i = 0; i < e.group.nItems; i++) {
            const CommandItem& it = e.group.items[i];
            if (!ItemMatchesQuery(s, &it, query)) {
                continue;
            }
            addItem(entryIx, i, IndexPathNew(i).Section(section), it);
        }
    }

    if (s->selected >= len(s->matched)) {
        s->selected = -1;
    }
}

// What the rows are, whatever they look like: a heading's text and the path
// of an item, in order.
static uint64_t RowsKey(const CommandState* s) {
    uint64_t h = kFnv1aBasis64;
    for (int i = 0; i < len(s->rows); i++) {
        const CommandRow& row = s->rows[i];
        uint8_t kind = (uint8_t)row.kind;
        LayoutHashBytes(&h, &kind, 1);
        if (row.kind == CommandRowKind::Heading) {
            LayoutHashStr(&h, row.heading);
        } else if (row.kind == CommandRowKind::Item) {
            IndexPath path = s->matched[row.match].path;
            LayoutHashBytes(&h, &path.section, (int)sizeof(path.section));
            LayoutHashBytes(&h, &path.row, (int)sizeof(path.row));
        }
    }
    return h;
}

bool CommandSelectedIndex(const CommandState* s, IndexPath* out) {
    if (!s || s->selected < 0 || s->selected >= len(s->matched)) {
        return false;
    }
    const CommandMatch& m = s->matched[s->selected];
    if (m.disabled) {
        return false;
    }
    if (out) {
        *out = m.path;
    }
    return true;
}

int CommandMatchedCount(const CommandState* s) {
    return s ? len(s->matched) : 0;
}

// reset_selection: the highlight moves to the first item that can be
// confirmed.
static void ResetSelection(CommandState* s) {
    s->selected = -1;
    for (int i = 0; i < len(s->matched); i++) {
        if (!s->matched[i].disabled) {
            s->selected = i;
            break;
        }
    }
    s->preserveNoSelection = false;
    s->pendingScroll = s->selected >= 0 ? s->matched[s->selected].row : 0;
}

// The select callback, only when the highlighted path actually changed. Rust
// defers it past the state's own update; a listener here is called once the
// state is done with, which is the same order.
static void FireSelect(CommandState* s, Ctx* cx, bool hadPrev, IndexPath prev) {
    IndexPath now = {};
    bool has = CommandSelectedIndex(s, &now);
    if (has == hadPrev && (!has || now == prev)) {
        return;
    }
    if (!has || !s->onSelect.IsValid()) {
        return;
    }
    CommandEvent ev;
    ev.kind = CommandEventKind::Select;
    ev.path = now;
    ev.data = s->matched[s->selected].data;
    ListenerCall(cx->app, cx->win, s->onSelect, &ev);
}

static El* BuildCommandRow(Ctx* cx, CommandState* s, int rowIx,
                           Entity<CommandState> entity, float itemRadius,
                           bool interactive);

static bool SameStroke(const CommandRowMeasure& measured, bool has,
                       const Keystroke& stroke) {
    if (!measured.set || measured.hasStroke != has) {
        return false;
    }
    if (!has) {
        return true;
    }
    return measured.stroke.ctrl == stroke.ctrl &&
           measured.stroke.alt == stroke.alt &&
           measured.stroke.shift == stroke.shift &&
           measured.stroke.platform == stroke.platform &&
           StrEq(measured.stroke.key, stroke.key);
}

static bool RowBinding(const CommandState* s, int rowIx, Keystroke* out) {
    if (!s || rowIx < 0 || rowIx >= len(s->rows) ||
        s->rows[rowIx].kind != CommandRowKind::Item) {
        return false;
    }
    const CommandItem* item = ItemOfMatch(s, s->rows[rowIx].match);
    if (!item || !item->action) {
        return false;
    }
    return KeystrokeForAction(item->action, item->actionContext, out);
}

// The rows a viewport of `view` shows, plus two past the end, the way
// estimated_visible_rows does. No viewport means every row: a headless
// install has nothing to scroll.
static void VisibleRowRange(const CommandState* s, int* outStart, int* outEnd) {
    int n = len(s->rows);
    if (n == 0) {
        *outStart = 0;
        *outEnd = 0;
        return;
    }
    float view = s->scroll.viewport > 0 ? s->scroll.viewport : s->listMaxH;
    if (view <= 0) {
        *outStart = 0;
        *outEnd = n;
        return;
    }
    if (s->pendingScroll >= 0) {
        int anchor = s->pendingScroll < n ? s->pendingScroll : n - 1;
        int start = anchor;
        float above = 0;
        while (start > 0 && above < view) {
            start--;
            above += s->rowSizes[start];
        }
        int end = anchor;
        float below = 0;
        while (end < n && below < view) {
            below += s->rowSizes[end];
            end++;
        }
        end += 2;
        *outStart = start;
        *outEnd = end < n ? end : n;
        return;
    }
    float top = s->scroll.offset > 0 ? s->scroll.offset : 0;
    float y = 0;
    int start = 0;
    while (start < n && y + s->rowSizes[start] <= top) {
        y += s->rowSizes[start];
        start++;
    }
    int end = start;
    float bottom = top + view;
    while (end < n && y < bottom) {
        y += s->rowSizes[end];
        end++;
    }
    end += 2;
    *outStart = start;
    *outEnd = end < n ? end : n;
}

static float MeasureRowHeight(CommandState* s, Ctx* cx, int rowIx) {
    const CommandRow& row = s->rows[rowIx];
    if (row.kind == CommandRowKind::Separator) {
        return kSeparatorRowH;
    }
    float font = s->listFont > 0
                     ? s->listFont
                     : RuntimeStyleNow(cx ? cx->app : nullptr).fontSize;
    bool canBuild = cx && cx->a && cx->app;
    if (!canBuild) {
        return RowHeight(row);
    }
    PaintCtx* paint = cx->win ? &cx->win->paint : nullptr;
    El* made = BuildCommandRow(cx, s, rowIx, {}, -1, false);
    if (!made) {
        return RowHeight(row);
    }
    El* probe = Div(cx->a)->FlexCol()->Child(made);
    if (s->listW >= 0) {
        probe->W(s->listW);
    }
    float got = MeasureEl(paint, probe, font).h;
    return got > 0 ? got : RowHeight(row);
}

static void RememberRow(CommandState* s, int rowIx, bool has,
                        const Keystroke& stroke) {
    if (rowIx < 0 || rowIx >= len(s->measuredRows)) {
        return;
    }
    CommandRowMeasure& slot = s->measuredRows[rowIx];
    slot.set = true;
    slot.hasStroke = has;
    slot.stroke = stroke;
}

// window.pixel_snap: Rust's virtual list places rows by their heights in whole
// device pixels. The heights are kept that way here, so a row above the
// viewport that is measured again cannot move the ones below it by a pixel.
static float SnapRowHeight(Ctx* cx, float h) {
    float scale = cx && cx->win ? WindowScaleFactor(cx->win) : 0;
    return scale > 0 ? roundf(h * scale) / scale : h;
}

// update_measured_row: lay one row out and keep the height when it differs
// from the template. Answers whether `rowSizes` changed.
static bool UpdateMeasuredRow(CommandState* s, Ctx* cx, int rowIx, bool mark) {
    if (!s || rowIx < 0 || rowIx >= len(s->rows) ||
        s->rows[rowIx].kind == CommandRowKind::Separator) {
        return false;
    }
    Keystroke stroke = {};
    bool has = RowBinding(s, rowIx, &stroke);
    float h = SnapRowHeight(cx, MeasureRowHeight(s, cx, rowIx));
    if (mark) {
        RememberRow(s, rowIx, has, stroke);
    }
    if (rowIx < len(s->rowSizes) && s->rowSizes[rowIx] != h) {
        s->rowSizes[rowIx] = h;
        return true;
    }
    return false;
}

static float TemplateHeight(CommandState* s, Ctx* cx, bool heading) {
    float font = s->listFont > 0
                     ? s->listFont
                     : RuntimeStyleNow(cx ? cx->app : nullptr).fontSize;
    float rem = Rems(cx, 1);
    if (s->templateFont != font || s->templateRem != rem) {
        s->templateHeading = 0;
        s->templateItem = 0;
        s->templateFont = font;
        s->templateRem = rem;
    }
    float* slot = heading ? &s->templateHeading : &s->templateItem;
    if (*slot > 0) {
        return *slot;
    }
    float fallback = heading ? kHeadingRowH : kItemRowH;
    if (!cx || !cx->a || !cx->app) {
        return fallback;
    }
    Arena* a = cx->a;
    El* row = nullptr;
    if (heading) {
        row = Div(a)
                  ->W(kFill)
                  ->PadX(Rems(cx, 0.5f))
                  ->PadY(Rems(cx, 0.375f))
                  ->Child(TextEl(a, StrL("M"))->Font(12)->Medium());
    } else {
        row =
            Div(a)
                ->FlexRowDir(cx->app)
                ->W(kFill)
                ->ItemsCenter()
                ->Gap(Rems(cx, 0.5f))
                ->PadX(Rems(cx, 0.5f))
                ->PadY(Rems(cx, 0.375f))
                ->Child(Div(a)->Flex1()->Child(TextEl(a, StrL("M"))->Font(14)));
    }
    PaintCtx* paint = cx->win ? &cx->win->paint : nullptr;
    float got = MeasureEl(paint, row, font).h;
    if (got <= 0) {
        return fallback;
    }
    *slot = got;
    return got;
}

// seed_row_sizes: every row at its template height, none of them measured.
static void SeedRowSizes(CommandState* s, Ctx* cx) {
    bool needHeading = false;
    bool needItem = false;
    for (int i = 0; i < len(s->rows); i++) {
        if (s->rows[i].kind == CommandRowKind::Heading) {
            needHeading = true;
        } else if (s->rows[i].kind == CommandRowKind::Item) {
            needItem = true;
        }
    }
    float headingH =
        needHeading ? SnapRowHeight(cx, TemplateHeight(s, cx, true)) : 0;
    float itemH =
        needItem ? SnapRowHeight(cx, TemplateHeight(s, cx, false)) : 0;

    s->rowSizes.len = 0;
    for (int i = 0; i < len(s->rows); i++) {
        float h = kSeparatorRowH;
        if (s->rows[i].kind == CommandRowKind::Heading) {
            h = headingH;
        } else if (s->rows[i].kind == CommandRowKind::Item) {
            h = itemH;
        }
        VecAppend(s->rowSizes, h);
    }
}

// measure_rows_in: lay out the rows of a range that are not measured yet.
static void MeasureRowsIn(CommandState* s, Ctx* cx, int start, int end) {
    bool knownWidth = s->listW >= 0;
    for (int i = start; i < end; i++) {
        if (s->rows[i].kind == CommandRowKind::Separator || s->measuredRows[i]
                                                                .set) {
            continue;
        }
        // Before the list width is known, a standard item keeps its template
        // height, but a custom one has a height of its own: without it the
        // list opens at the wrong height and visibly resizes on the next
        // frame. Prepaint measures the row again at the real width, so it
        // stays unmeasured here.
        const CommandItem* item = ItemOfMatch(s, s->rows[i].match);
        bool custom =
            s->rows[i].kind == CommandRowKind::Item && item && item->content;
        if (knownWidth || custom) {
            UpdateMeasuredRow(s, cx, i, knownWidth);
        }
    }
}

// hold_scroll_position: keep the first visible row where it is when the rows
// above it changed height since `previous`.
static void HoldScrollPosition(CommandState* s, const float* previous) {
    float top = s->scroll.offset;
    float bottom = 0;
    float shift = 0;
    for (int i = 0; i < len(s->rowSizes); i++) {
        bottom += previous[i];
        if (bottom > top) {
            break;
        }
        shift += s->rowSizes[i] - previous[i];
    }
    if (shift != 0) {
        s->scroll.offset = top + shift;
    }
}

// measure_rows: seed every row from the template heights, then lay out only
// the rows estimated_visible_rows names. A custom row outside that range is
// not built. A keymap change does not measure the list again; a visible row
// whose hint changed is measured when it is drawn.
//
// When the rows did not change, off-screen rows keep the heights they already
// have. Back at the template height they would move the rows below them under
// an unchanged scroll offset.
static void MeasureRows(CommandState* s, Ctx* cx) {
    float font = s->listFont > 0
                     ? s->listFont
                     : RuntimeStyleNow(cx ? cx->app : nullptr).fontSize;
    float rem = Rems(cx, 1);
    int n = len(s->rows);
    bool sameText = s->measuredRem == rem && s->measuredFont == font;
    bool sameRows = len(s->rowSizes) == n;
    if (!s->needsMeasure && sameRows && s->measuredW == s->listW && sameText) {
        return;
    }
    bool keeps = sameRows && sameText && (!s->needsMeasure || s->keepsRowSizes);
    s->needsMeasure = false;
    s->keepsRowSizes = false;
    s->measuredW = s->listW;
    s->measuredRem = rem;
    s->measuredFont = font;
    s->measureCount++;

    float* kept = nullptr;
    if (keeps && n > 0) {
        kept = (float*)Alloc(GetTempArena(), n * (int)sizeof(float));
        memcpy(kept, s->rowSizes.els, n * sizeof(float));
    } else {
        SeedRowSizes(s, cx);
    }
    VecClear(s->measuredRows);
    for (int i = 0; i < n; i++) {
        CommandRowMeasure slot = {};
        VecAppend(s->measuredRows, slot);
    }

    int start = 0;
    int end = 0;
    VisibleRowRange(s, &start, &end);
    MeasureRowsIn(s, cx, start, end);
    if (!kept) {
        return;
    }
    // Rows that became shorter leave room for more of them.
    for (;;) {
        int nextStart = 0;
        int nextEnd = 0;
        VisibleRowRange(s, &nextStart, &nextEnd);
        if (nextStart == start && nextEnd == end) {
            break;
        }
        MeasureRowsIn(s, cx, nextStart, nextEnd);
        start = nextStart;
        end = nextEnd;
    }
    HoldScrollPosition(s, kept);
}

// render_visible_row's prepaint half: a row the list is about to draw that
// has not been measured, or whose keybinding hint changed, is laid out now.
static void MeasureVisibleRow(CommandState* s, Ctx* cx, int rowIx) {
    if (!s || rowIx < 0 || rowIx >= len(s->rows) ||
        s->rows[rowIx].kind == CommandRowKind::Separator) {
        return;
    }
    Keystroke stroke = {};
    bool has = RowBinding(s, rowIx, &stroke);
    bool fresh = rowIx < len(s->measuredRows) && s->measuredRows[rowIx].set &&
                 SameStroke(s->measuredRows[rowIx], has, stroke);
    if (fresh) {
        return;
    }
    if (UpdateMeasuredRow(s, cx, rowIx, true) && cx && cx->win) {
        if (s->scrolledRow >= 0 && rowIx <= s->scrolledRow) {
            s->pendingScroll = s->scrolledRow;
        }
        WindowRequestAnimationFrame(cx->win);
    }
}

void CommandInstall(CommandState* s, Ctx* cx, const CommandEntry* entries,
                    int nEntries, bool searchable, bool filterable) {
    if (!s) {
        return;
    }
    s->entries = entries;
    s->nEntries = nEntries;
    s->searchable = searchable;
    s->filterable = filterable;
    Str query = TrimQuery(InputValue(&s->query));
    // Rust hears the field's Change event; a change is seen here as the query
    // no longer being the one the matches were worked out for, which is what
    // `applied_query` compares in both.
    bool queryChanged = !SameQuery(query, AppliedQuery(s));

    IndexPath prev = {};
    bool hadPrev = CommandSelectedIndex(s, &prev);
    // The rows are worked out again on every install, which is cheap and
    // keeps what they point into this render's model; it is measuring them
    // that an equal model skips. A new query is new rows.
    uint64_t key = ModelLayoutKey(entries, nEntries, searchable, filterable);
    bool sizesMatchRows = !s->needsMeasure || s->keepsRowSizes;
    bool changed = key == 0 || key != s->layoutKey || queryChanged;
    if (changed) {
        s->needsMeasure = true;
    }
    s->layoutKey = key;
    UpdateMatches(s, query);
    if (changed) {
        // Custom rows cannot be compared, so they are measured again on every
        // host re-render, but the same rows keep their heights.
        uint64_t rowsKey = RowsKey(s);
        s->keepsRowSizes =
            sizesMatchRows && !queryChanged && rowsKey == s->rowsKey;
        s->rowsKey = rowsKey;
    }
    MeasureRows(s, cx);

    if (queryChanged) {
        SetApplied(s, query);
        ResetSelection(s);
        FireSelect(s, cx, hadPrev, prev);
        if (searchable && s->onQuery.IsValid()) {
            CommandEvent ev;
            ev.kind = CommandEventKind::Query;
            ev.query = query;
            ListenerCall(cx->app, cx->win, s->onQuery, &ev);
        }
        return;
    }

    // install_model: the highlight follows the item it was on, by path — the
    // model may have been rebuilt around it — and an owner that cleared it
    // keeps it cleared.
    int preserved = -1;
    if (hadPrev) {
        for (int i = 0; i < len(s->matched); i++) {
            if (!s->matched[i].disabled && s->matched[i].path == prev) {
                preserved = i;
                break;
            }
        }
    }
    if (preserved >= 0) {
        // Preserving the selection is not a navigation: the model reinstalls
        // on every host re-render, so scrolling here would move the list one
        // frame after a hover selection.
        s->selected = preserved;
        s->preserveNoSelection = false;
    } else if (s->preserveNoSelection) {
        s->selected = -1;
        s->pendingScroll = -1;
    } else {
        ResetSelection(s);
    }
    // install_model reports nothing: the highlight a model lands on is not
    // a selection the user made, so on_select waits for one.
}

void CommandSetSelectedIndex(CommandState* s, Ctx* cx, const IndexPath* path) {
    if (!s) {
        return;
    }
    int found = -1;
    if (path) {
        for (int i = 0; i < len(s->matched); i++) {
            if (!s->matched[i].disabled && s->matched[i].path == *path) {
                found = i;
                break;
            }
        }
    }
    if (s->selected == found) {
        s->preserveNoSelection = found < 0;
        return;
    }
    IndexPath prev = {};
    bool hadPrev = CommandSelectedIndex(s, &prev);
    s->selected = found;
    s->preserveNoSelection = found < 0;
    s->pendingScroll = found >= 0 ? s->matched[found].row : -1;
    FireSelect(s, cx, hadPrev, prev);
    Notify(cx);
}

void CommandSetQuery(CommandState* s, Ctx* cx, Str query) {
    if (!s) {
        return;
    }
    if (SameQuery(InputValue(&s->query), query)) {
        return;
    }
    InputSetValue(&s->query, query);
    // The re-filter and the callback are CommandInstall's, at the next
    // render: a programmatic write raises no Change event there either.
    Notify(cx);
}

void CommandSetLoading(CommandState* s, Ctx* cx, bool loading) {
    if (!s || s->loading == loading) {
        return;
    }
    s->loading = loading;
    Notify(cx);
}

// select(): the highlight moves to one match, and the caller hears about it.
// It does not scroll — hover goes through here, and revealing a half-clipped
// edge row would slide the next row under the resting cursor, hover-selecting
// and scrolling in a loop. Keyboard navigation, a query change and the public
// SetSelectedIndex ask for the scroll themselves.
static void SelectMatch(CommandState* s, Ctx* cx, int matchIx) {
    if (s->selected == matchIx) {
        return;
    }
    IndexPath prev = {};
    bool hadPrev = CommandSelectedIndex(s, &prev);
    s->selected = matchIx;
    s->preserveNoSelection = false;
    FireSelect(s, cx, hadPrev, prev);
    Notify(cx);
}

// select_by: `step` items on, wrapping around and skipping the disabled ones.
void CommandSelectBy(CommandState* s, Ctx* cx, int step) {
    int len = s->matched.len;
    if (len == 0) {
        return;
    }
    int next = s->selected;
    if (next < 0) {
        next = step >= 0 ? len - 1 : 0;
    }
    for (int i = 0; i < len; i++) {
        next = ((next + step) % len + len) % len;
        if (!s->matched[next].disabled) {
            // Only a real move scrolls, and only the keyboard path asks.
            if (s->selected != next) {
                s->pendingScroll = s->matched[next].row;
            }
            SelectMatch(s, cx, next);
            return;
        }
    }
}

static void ConfirmMatch(CommandState* s, Ctx* cx, int matchIx) {
    const CommandItem* item = ItemOfMatch(s, matchIx);
    if (!item || item->disabled) {
        return;
    }
    IndexPath path = s->matched[matchIx].path;
    int64_t data = s->matched[matchIx].data;
    // The Action first, as Rust dispatches it before deferring the callback.
    if (item->action && cx->win) {
        WindowDispatchAction(cx->win, item->action, item->actionArg);
    }
    if (s->onConfirm.IsValid()) {
        CommandEvent ev;
        ev.kind = CommandEventKind::Confirm;
        ev.path = path;
        ev.data = data;
        ListenerCall(cx->app, cx->win, s->onConfirm, &ev);
    }
}

void CommandState::OnRowClick(CommandState* self, Ctx* cx, const ClickEvent*,
                              int64_t match) {
    if (!self) {
        return;
    }
    ConfirmMatch(self, cx, (int)match);
    Notify(cx);
}

void CommandState::OnRowHover(CommandState* self, Ctx* cx, const HoverEvent* ev,
                              int64_t match) {
    if (!self || !ev || !ev->hovered) {
        return;
    }
    int m = (int)match;
    if (m < 0 || m >= len(self->matched) || self->matched[m].disabled) {
        return;
    }
    SelectMatch(self, cx, m);
}

void CommandState::OnAction(CommandState* self, Ctx* cx,
                            const ActionEvent* ev) {
    if (!self || !ev) {
        return;
    }
    uint32_t id = ev->action;
    // Both spellings of each chord. A palette's field is focused while it is
    // being typed into, and the innermost key context then is the field's own
    // — "up" there resolves to `input::MoveUp`, which a single-line field
    // does not take, so the action that arrives is the input's rather than
    // the palette's.
    if (id == action::SelectUp() || id == input::MoveUp()) {
        CommandSelectBy(self, cx, -1);
        return;
    }
    if (id == action::SelectDown() || id == input::MoveDown()) {
        CommandSelectBy(self, cx, 1);
        return;
    }
    if (id == action::Confirm() || id == input::Enter()) {
        if (self->selected >= 0) {
            ConfirmMatch(self, cx, self->selected);
            if (cx->win) {
                cx->win->eatReturn = true;
            }
            Notify(cx);
        }
        return;
    }
    if (id == action::Cancel() || id == input::Escape()) {
        // Escape clears a non-empty query first, and only then leaves the
        // palette — the dialog hosting it closes on the second press.
        // A focused field resolves Escape to input::Escape and passes it
        // on; the next binding is this Cancel. Both ids are accepted so a
        // direct dispatch of either still lands here.
        if (self->searchable && len(InputValue(&self->query)) > 0) {
            CommandSetQuery(self, cx, Str{});
            return;
        }
        // The one synchronous callback: propagation carries on in this
        // dispatch, so a hosting dialog sees the escape once and owns the pop.
        if (self->onCancel.IsValid()) {
            CommandEvent e;
            e.kind = CommandEventKind::Cancel;
            ListenerCall(cx->app, cx->win, self->onCancel, &e);
        }
        const_cast<ActionEvent*>(ev)->propagate = true;
        return;
    }
    const_cast<ActionEvent*>(ev)->propagate = true;
}

Command* Command::New(Ctx* cx, Str id, Entity<CommandState> state) {
    Arena* a = cx->a;
    Command* c = ArenaNew<Command>(a);
    c->a = a;
    c->cx = cx;
    c->id = id;
    c->state = state;
    return c;
}
Command* Command::Entries(const CommandEntry* e, int n) {
    entries = e;
    nEntries = n;
    return this;
}
Command* Command::Items(const CommandItem* items, int n) {
    CommandEntry* e =
        (CommandEntry*)Alloc(a, (int)sizeof(CommandEntry) * (n > 0 ? n : 1));
    for (int i = 0; i < n; i++) {
        e[i] = CommandEntryOf(items[i]);
    }
    entries = e;
    nEntries = n;
    return this;
}
Command* Command::Searchable(bool v) {
    searchable = v;
    return this;
}
Command* Command::Filterable(bool v) {
    filterable = v;
    return this;
}
Command* Command::HighlightMatches(bool v) {
    highlightMatches = v;
    return this;
}
Command* Command::Placeholder(Str s) {
    placeholder = s;
    return this;
}
Command* Command::AriaLabel(Str label) {
    ariaLabel = label;
    return this;
}
Command* Command::AccessibilityId(Str value) {
    accessibilityId = value;
    return this;
}
Command* Command::Empty(El* e) {
    empty = e;
    return this;
}
Command* Command::Header(El* e) {
    header = e;
    return this;
}
Command* Command::Header(El* (*build)(Ctx*, const CommandState*)) {
    headerFn = build;
    return this;
}
Command* Command::Footer(El* e) {
    footer = e;
    return this;
}
Command* Command::MaxH(float v) {
    maxH = v;
    return this;
}
Command* Command::WithSize(UiSize value) {
    size = value;
    return this;
}
Command* Command::Bordered(bool v) {
    bordered = v;
    return this;
}
Command* Command::ScrollBounce(bool v) {
    scrollBounce = v ? 1 : 0;
    return this;
}
Command* Command::W(float v) {
    w = v;
    return this;
}
Command* Command::Refine(const Style& s, uint32_t fields) {
    StyleApplyFields(&style, s, fields);
    styleSet |= fields;
    return this;
}
Command* Command::OnQuery(Listener fn) {
    onQuery = fn;
    return this;
}
Command* Command::OnSelect(Listener fn) {
    onSelect = fn;
    return this;
}
Command* Command::OnConfirm(Listener fn) {
    onConfirm = fn;
    return this;
}
Command* Command::OnCancel(Listener fn) {
    onCancel = fn;
    return this;
}

// What Rust's row-builder closure captures. It is frame-owned and carries an
// Entity handle rather than the state itself, so two nested or concurrent
// window renders cannot overwrite each other's command palette.
struct CommandRowContext {
    Entity<CommandState> state = {};
    float itemRadius = 0;
};

// item_radius: row corner radius, concentric with the frame: the list's p_1
// (plus the border when bordered) sits between a row and the frame's
// corner. A borderless command keeps the theme radius, since its frame
// belongs to the host. Command has no `.rounded(..)` here (it is not
// Styled), so Rust's own-radius arms never apply.
static float CommandItemRadius(const Ctx* cx, const Theme& th, bool bordered) {
    if (!bordered) {
        return th.radius;
    }
    return ConcentricRadius(th.radiusLg, Rems(cx, 0.25f) + 1.f);
}

static El* CommandRowEl(void* user, Ctx* cx, int rowIx) {
    CommandRowContext* rowCx = (CommandRowContext*)user;
    Entity<CommandState> entity = rowCx ? rowCx->state : Entity<CommandState>{};
    CommandState* s = entity.Get(cx);
    if (s) {
        MeasureVisibleRow(s, cx, rowIx);
    }
    return BuildCommandRow(cx, s, rowIx, entity, rowCx ? rowCx->itemRadius : -1,
                           true);
}

// render_row: one row as the list shows it. Measuring builds the same row
// without its listeners, which add nothing to its size.
static El* BuildCommandRow(Ctx* cx, CommandState* s, int rowIx,
                           Entity<CommandState> entity, float itemRadius,
                           bool interactive) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    if (!s || rowIx < 0 || rowIx >= len(s->rows)) {
        return Div(a);
    }
    const CommandRow& row = s->rows[rowIx];
    if (row.kind == CommandRowKind::Separator) {
        return Div(a)->W(kFill)->PadY(4)->Child(
            Div(a)->W(kFill)->H(1)->Bg(th.border));
    }
    if (row.kind == CommandRowKind::Heading) {
        return Div(a)
            ->W(kFill)
            ->PadX(Rems(cx, 0.5f))
            ->PadY(Rems(cx, 0.375f))
            ->Child(TextEl(a, row.heading)->Font(12)->Medium()->Fg(th.mutedFg));
    }

    int matchIx = row.match;
    const CommandItem* item = ItemOfMatch(s, matchIx);
    if (!item) {
        return Div(a);
    }
    bool disabled = item->disabled;
    bool selected = s->selected == matchIx && !disabled;
    Rgba iconFg = selected ? th.accentFg : th.mutedFg;
    El* line = Div(a)
                   ->Role(AccessibilityRole::ListBoxOption)
                   ->AriaSelected(selected)
                   ->AriaDisabled(disabled);
    // The row's text is a child that is not an accessibility node, so the
    // row names itself. Custom content with no label stays unnamed.
    if (len(item->label) > 0) {
        line->AriaLabel(item->label);
    }
    line->FlexRowDir(cx->app)
        ->W(kFill)
        ->ItemsCenter()
        ->Gap(Rems(cx, 0.5f))
        ->PadX(Rems(cx, 0.5f))
        ->PadY(Rems(cx, 0.375f))
        ->Radius(itemRadius >= 0 ? itemRadius : th.radius);
    if (selected) {
        line->Bg(th.tokens.accent);
    }
    if (item->content) {
        line->Child(item->content(cx, item));
    } else {
        El* content = Div(a)
                          ->FlexRowDir(cx->app)
                          ->Flex1()
                          ->Gap(Rems(cx, 0.5f))
                          ->ItemsCenter()
                          ->MinW(0);
        if (item->icon != IconName::None) {
            content->Child(IconEl(a, item->icon, Rems(cx, 1))->Fg(iconFg));
        }
        if (len(item->label) > 0) {
            content->Child(
                HighlightedLabel(cx, item->label, s->HighlightedQuery())
                    ->Font(14)
                    ->Fg(disabled ? th.mutedFg
                                  : (selected ? th.accentFg : th.foreground)));
        }
        line->Child(content);
        // The binding owns the trailing slot, so only an item without one
        // shows its check there. A custom row draws its own.
        Kbd* kbd = item->action
                       ? Kbd::ForAction(cx, item->action, item->actionContext)
                       : nullptr;
        if (kbd) {
            line->Child(Div(a)->Flex1());
            line->Child(kbd->IntoEl());
        } else if (item->checked) {
            line->Child(Div(a)->Flex1());
            // `Icon::new(IconName::Check).xsmall()`.
            line->Child(IconEl(a, IconName::Check, UiIconPx(cx, UiSize::XSmall))
                            ->Fg(selected ? th.accentFg : th.foreground));
        }
    }
    if (interactive && !disabled) {
        Listener click = ListenTo(entity, &CommandState::OnRowClick, 0);
        Listener hover = ListenTo(entity, &CommandState::OnRowHover, 0);
        line->HoverBg(th.tokens.accent);
        BindClick(line, StrDup(cx->a, fmt("row-%d", rowIx)),
                  ListenerArg(click, matchIx));
        line->OnHover(ListenerArg(hover, matchIx));
    }
    return line;
}

// The list container's on_prepaint: the width its rows get (less the
// virtual list's p_1 either side) and the font they inherit, which is
// Rust's ListMeasurementKey. A key the rows were not measured with asks for
// one more frame, which measures them again.
struct CommandListProbe {
    Entity<CommandState> state = {};
};

static void CommandListPrePaint(PaintCtx* ctx, El* e, void* user) {
    auto* probe = (CommandListProbe*)user;
    CommandState* s = probe && ctx ? probe->state.Get(ctx->app) : nullptr;
    if (!s) {
        return;
    }
    float w = e->w - WindowRemSize(ctx->window) * 0.5f;
    if (w < 0) {
        w = 0;
    }
    float dw = w - s->listW;
    bool changed = s->listW < 0 || dw > 0.5f || dw < -0.5f;
    if (changed) {
        s->listW = w;
    }
    if (e->laidFont > 0 && e->laidFont != s->listFont) {
        s->listFont = e->laidFont;
        changed = true;
    }
    if (changed && len(s->rows) > 0 && ctx->window) {
        WindowRequestAnimationFrame(ctx->window);
    }
}

static El* DefaultEmpty(Ctx* cx) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    return Div(a)
        ->W(kFill)
        ->PadY(Rems(cx, 1.5f))
        ->ItemsCenter()
        ->JustifyCenter()
        ->TextCenter()
        ->Child(TextEl(a, Tr("Command.empty"))->Font(14)->Fg(th.mutedFg));
}

El* Command::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    CommandState* s = state.Get(cx);
    El* box = Div(a)
                  ->FlexCol()
                  ->W(w)
                  ->ClipY()
                  ->Bg(th.tokens.popover)
                  ->Fg(th.popoverFg);
    if (bordered) {
        box->Radius(th.radiusLg)->Border(1, th.border);
    }
    // `.refine_style(&self.options.style)`: after the surface and the
    // border, so a caller's `rounded` or `min_h` wins over them.
    box->Refine(style, styleSet);
    if (!s) {
        return box;
    }
    s->onQuery = onQuery;
    s->onSelect = onSelect;
    s->onConfirm = onConfirm;
    s->onCancel = onCancel;
    // t!("Command.placeholder") where the caller named none, which is Rust's
    // own `unwrap_or_else` on the same key.
    InputSetPlaceholder(&s->query, len(placeholder) > 0
                                       ? placeholder
                                       : Tr("Command.placeholder"));
    s->highlightMatches = highlightMatches;
    s->listMaxH = maxH >= 0 ? maxH : Rems(cx, 18.75f);
    CommandInstall(s, cx, entries, nEntries, searchable, filterable);
    s->scrolledRow = s->pendingScroll;

    if (headerFn) {
        box->Child(headerFn(cx, s));
    } else if (header) {
        box->Child(header);
    }
    if (searchable) {
        // `div().flex_none().px_3().border_b_1()` around an Input with the
        // search icon as its prefix, no appearance and `p_0`.
        El* field = Div(a)
                        ->FlexRow()
                        ->W(kFill)
                        ->Shrink0()
                        ->PadX(Rems(cx, 0.75f))
                        ->Gap(8)
                        ->ItemsCenter()
                        ->BorderB(1, th.border);
        field->Child(Div(a)->Flex1()->Child(
            Input::New(cx, StrL("query"), &s->query)
                ->WithSize(size)
                ->AriaLabel(ariaLabel)
                ->AccessibilityId(accessibilityId)
                ->Prefix(IconEl(a, IconName::Search)->Fg(th.mutedFg))
                ->Appearance(false)
                ->IntoEl()
                ->Pad(0)));
        // `input.set_loading`: there is no spinner inside a field here, so the
        // palette puts one where the field ends.
        if (s->loading) {
            field->Child(Spinner::New(cx)
                             ->Id(StrL("spinner"))
                             ->WithSize(UiSize::Small)
                             ->IntoEl());
        }
        box->Child(field);
    }

    // The list's p_1, on the virtual list or, empty, on the box around it.
    float inset = Rems(cx, 0.25f);
    float listMaxH = maxH >= 0 ? maxH : Rems(cx, 18.75f);
    El* listBox = Div(a)
                      ->Role(AccessibilityRole::ListBox)
                      ->FlexCol()
                      ->W(kFill)
                      ->MaxH(listMaxH)
                      ->ClipY();
    CommandListProbe* probe = ArenaNew<CommandListProbe>(a);
    probe->state = state;
    listBox->prePaint = &CommandListPrePaint;
    listBox->customUser = probe;
    if (len(s->rows) == 0) {
        // The inset is the list's own; only the empty slot needs it from the
        // box around it, and only while that slot is shown. A search in
        // flight leaves no blank strip under the query.
        if (!s->loading) {
            listBox->Pad(inset);
            listBox->Child(empty ? empty : DefaultEmpty(cx));
        }
    } else {
        float content = VirtualListContentSize(s->rowSizes.els, len(s->rows));
        float viewMax = listMaxH - inset * 2;
        float viewH = content < viewMax ? content : viewMax;
        if (s->pendingScroll >= 0) {
            VirtualListScrollToItemDeferred(&s->scroll, s->pendingScroll,
                                            ScrollStrategy::Top);
            s->pendingScroll = -1;
        }
        CommandRowContext* rowCx = ArenaNew<CommandRowContext>(a);
        rowCx->state = state;
        rowCx->itemRadius = CommandItemRadius(cx, th, bordered);
        El* list = VirtualList::New(cx, len(s->rows))
                       ->Id(StrL("list"))
                       ->Sizes(s->rowSizes.els)
                       ->ViewH(viewH)
                       ->Handle(&s->scroll)
                       ->Axis(ScrollAxis::Vertical)
                       ->Pad(inset)
                       ->Row(CommandRowEl, rowCx)
                       ->IntoEl();
        gpui::ScrollBounce* bounce =
            gpui::ScrollBounce::New(cx, StrL("command-scroll-bounce"),
                                    VirtualListScrollbar(&s->scroll), list);
        if (scrollBounce >= 0) bounce->Enabled(scrollBounce == 1);
        listBox->Child(bounce->IntoEl());
    }
    box->Child(listBox);
    if (footer) {
        box->Child(footer);
    }

    // `.key_context(CONTEXT)` and the handlers under it. The field is inside
    // the palette, so a chord it does not take reaches these on its way out —
    // which is what the pair of action ids each handler answers to is about.
    // Escape is the exception: the field's binding is tried first and passes
    // a plain Escape on, and this context's Cancel binding is the next one.
    CommandInitKeys();
    Listener onAction = ListenTo(state, &CommandState::OnAction);
    box->PathFocus(id)
        ->FocusRing(false)
        ->KeyContext(CommandContext())
        ->OnAction(action::SelectUp(), onAction)
        ->OnAction(action::SelectDown(), onAction)
        ->OnAction(action::Confirm(), onAction)
        ->OnAction(action::Cancel(), onAction)
        ->OnAction(input::MoveUp(), onAction)
        ->OnAction(input::MoveDown(), onAction)
        ->OnAction(input::Enter(), onAction);
    return box;
}

} // namespace component
} // namespace gpui
