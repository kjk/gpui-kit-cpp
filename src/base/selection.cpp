#include "base/selection.h"

namespace gpui {

SelectionKey SelectionKey::Index(int row) {
    SelectionKey key;
    key.kind = SelectionKeyKind::Index;
    key.num = (uint64_t)row;
    return key;
}

SelectionKey SelectionKey::Id(uint64_t id) {
    SelectionKey key;
    key.kind = SelectionKeyKind::Id;
    key.num = id;
    return key;
}

SelectionKey SelectionKey::Name(Str name) {
    SelectionKey key;
    key.kind = SelectionKeyKind::Name;
    key.name = StrDup(name);
    return key;
}

void SelectionKeyFree(SelectionKey* key) {
    if (!key) return;
    if (key->kind == SelectionKeyKind::Name) StrFree(key->name);
    *key = {};
}

SelectionKey SelectionKeyDup(const SelectionKey& key) {
    SelectionKey out = key;
    if (key.kind == SelectionKeyKind::Name) out.name = StrDup(key.name);
    return out;
}

bool SelectionKeyEq(const SelectionKey& a, const SelectionKey& b) {
    if (a.kind != b.kind) return false;
    if (a.kind == SelectionKeyKind::Name) return StrEq(a.name, b.name);
    return a.num == b.num;
}

static uint32_t KeyHash(const SelectionKey& key) {
    uint64_t h = 0xcbf29ce484222325ull;
    h ^= (uint64_t)key.kind;
    h *= 0x100000001b3ull;
    if (key.kind == SelectionKeyKind::Name) {
        for (int i = 0; i < len(key.name); i++) {
            h ^= (unsigned char)key.name.s[i];
            h *= 0x100000001b3ull;
        }
    } else {
        h ^= key.num;
        h *= 0x100000001b3ull;
    }
    return (uint32_t)h;
}

SelectionModel::~SelectionModel() {
    Free();
}

void SelectionModel::Free() {
    indexes.base.rows.Clear();
    indexes.base.all = false;
    indexes.hasRange = false;
    indexes.overlap = 0;
    keys.ClearBase();
    keys.hasRange = false;
    keys.range.keys.Free();
    SelectionKeyFree(&anchorKey);
    SelectionKeyFree(&leadKey);
    hasAnchor = false;
    hasLead = false;
    store = Store::Single;
    singleSelected = false;
    keyed = false;
    rowsStale = false;
    total = 0;
}

SelectionModel& SelectionModel::Multiple(bool multiple) {
    SetMultiple(multiple);
    return *this;
}

SelectionModel& SelectionModel::Keyed(bool keyedNow) {
    bool multiple = IsMultiple();
    keyed = keyedNow;
    indexes.base.Clear();
    indexes.hasRange = false;
    indexes.overlap = 0;
    keys.ClearBase();
    keys.hasRange = false;
    keys.range.keys.Free();
    store = Store::Single;
    singleSelected = false;
    SetMultiple(multiple);
    return *this;
}

bool SelectionModel::IsMultiple() const {
    return store != Store::Single;
}
bool SelectionModel::IsKeyed() const {
    return keyed;
}

static void InsertRange(Vec<SelectionModel::Range>* ranges, int at,
                        SelectionModel::Range range) {
    VecAppend(*ranges, SelectionModel::Range{});
    for (int i = len(*ranges) - 1; i > at; i--) (*ranges)[i] = (*ranges)[i - 1];
    (*ranges)[at] = range;
}

static void EraseRanges(Vec<SelectionModel::Range>* ranges, int lo, int hi) {
    int n = hi - lo;
    if (n <= 0) return;
    for (int i = lo; i + n < len(*ranges); i++) (*ranges)[i] = (*ranges)[i + n];
    ranges->len -= n;
}

void SelectionModel::RangeSet::Clear() {
    VecReset(ranges);
    count = 0;
}

bool SelectionModel::RangeSet::Contains(int row) const {
    int ix = 0;
    while (ix < len(ranges) && ranges[ix].end <= row) ix++;
    return ix < len(ranges) && ranges[ix].start <= row;
}

int SelectionModel::RangeSet::CountIn(int start, int end) const {
    if (start >= end) return 0;
    int ix = 0;
    while (ix < len(ranges) && ranges[ix].end <= start) ix++;
    int n = 0;
    while (ix < len(ranges) && ranges[ix].start < end) {
        int a = ranges[ix].start > start ? ranges[ix].start : start;
        int b = ranges[ix].end < end ? ranges[ix].end : end;
        if (b > a) n += b - a;
        ix++;
    }
    return n;
}

int SelectionModel::RangeSet::Insert(int start, int end) {
    if (start >= end) return 0;
    int lo = 0;
    while (lo < len(ranges) && ranges[lo].end < start) lo++;
    int hi = 0;
    while (hi < len(ranges) && ranges[hi].start <= end) hi++;
    if (lo == hi) {
        count += end - start;
        InsertRange(&ranges, lo, Range{start, end});
        return end - start;
    }
    int mergedStart = start < ranges[lo].start ? start : ranges[lo].start;
    int mergedEnd = end > ranges[hi - 1].end ? end : ranges[hi - 1].end;
    int covered = 0;
    for (int i = lo; i < hi; i++) covered += ranges[i].end - ranges[i].start;
    int added = (mergedEnd - mergedStart) - covered;
    ranges[lo] = Range{mergedStart, mergedEnd};
    EraseRanges(&ranges, lo + 1, hi);
    count += added;
    return added;
}

int SelectionModel::RangeSet::Remove(int start, int end) {
    if (start >= end) return 0;
    int lo = 0;
    while (lo < len(ranges) && ranges[lo].end <= start) lo++;
    int hi = 0;
    while (hi < len(ranges) && ranges[hi].start < end) hi++;
    if (lo >= hi) return 0;
    int removed = 0;
    for (int i = lo; i < hi; i++) {
        int a = ranges[i].start > start ? ranges[i].start : start;
        int b = ranges[i].end < end ? ranges[i].end : end;
        if (b > a) removed += b - a;
    }
    int firstStart = ranges[lo].start;
    int lastEnd = ranges[hi - 1].end;
    EraseRanges(&ranges, lo, hi);
    int at = lo;
    if (firstStart < start) {
        InsertRange(&ranges, at, Range{firstStart, start});
        at++;
    }
    if (lastEnd > end) InsertRange(&ranges, at, Range{end, lastEnd});
    count -= removed;
    return removed;
}

int SelectionModel::RangeSet::Truncate(int end) {
    return Remove(end, 0x7fffffff);
}

bool SelectionModel::RowSet::Contains(int row) const {
    return rows.Contains(row) != all;
}
int SelectionModel::RowSet::Len(int total) const {
    if (all) return total > rows.count ? total - rows.count : 0;
    return rows.count;
}
int SelectionModel::RowSet::CountIn(int start, int end) const {
    int listed = rows.CountIn(start, end);
    if (all) {
        int span = end > start ? end - start : 0;
        return span - listed;
    }
    return listed;
}
void SelectionModel::RowSet::Insert(int start, int end) {
    if (all)
        rows.Remove(start, end);
    else
        rows.Insert(start, end);
}
void SelectionModel::RowSet::Remove(int start, int end) {
    if (all)
        rows.Insert(start, end);
    else
        rows.Remove(start, end);
}
bool SelectionModel::RowSet::IsCleared() const {
    return !all && rows.count == 0;
}
void SelectionModel::RowSet::Clear() {
    all = false;
    rows.Clear();
}
void SelectionModel::RowSet::Fill() {
    all = true;
    rows.Clear();
}

static int KeyProbe(const SelectionModel::KeySet& set, const SelectionKey& key,
                    int* firstTomb) {
    if (firstTomb) *firstTomb = -1;
    if (set.keys.cap <= 0 || len(set.state) == 0) return -1;
    int mask = len(set.state) - 1;
    int ix = (int)(KeyHash(key) & (uint32_t)mask);
    for (int n = 0; n < len(set.state); n++) {
        uint8_t st = set.state[ix];
        if (st == 0) return -1;
        if (st == 2) {
            if (firstTomb && *firstTomb < 0) *firstTomb = ix;
        } else if (SelectionKeyEq(set.keys[ix], key)) {
            return ix;
        }
        ix = (ix + 1) & mask;
    }
    return -1;
}

void SelectionModel::KeySet::Free() {
    for (int i = 0; i < len(state); i++) {
        if (state[i] == 1) SelectionKeyFree(&keys[i]);
    }
    VecReset(keys);
    VecReset(state);
    used = 0;
    all = false;
}

void SelectionModel::KeySet::Clear() {
    Free();
}

bool SelectionModel::KeySet::Contains(const SelectionKey& key) const {
    return (KeyProbe(*this, key, nullptr) >= 0) != all;
}

static void KeyRehash(SelectionModel::KeySet* set, int cap) {
    Vec<SelectionKey> oldKeys;
    Vec<uint8_t> oldState;
    oldKeys = set->keys;
    oldState = set->state;
    VecReset(set->keys);
    VecReset(set->state);
    for (int i = 0; i < cap; i++) {
        VecAppend(set->keys, SelectionKey{});
        VecAppend(set->state, (uint8_t)0);
    }
    set->used = 0;
    for (int i = 0; i < len(oldState); i++) {
        if (oldState[i] != 1) continue;
        int mask = cap - 1;
        int ix = (int)(KeyHash(oldKeys[i]) & (uint32_t)mask);
        while (set->state[ix] == 1) ix = (ix + 1) & mask;
        set->keys[ix] = oldKeys[i];
        set->state[ix] = 1;
        set->used++;
        oldKeys[i] = {};
    }
}

static void KeyGrow(SelectionModel::KeySet* set) {
    int cap = len(set->state) > 0 ? len(set->state) * 2 : 8;
    KeyRehash(set, cap);
}

bool SelectionModel::KeySet::Insert(SelectionKey key) {
    if (all) {
        int tomb = -1;
        int ix = KeyProbe(*this, key, &tomb);
        SelectionKeyFree(&key);
        if (ix < 0) return false;
        SelectionKeyFree(&keys[ix]);
        state[ix] = 2;
        used--;
        return true;
    }
    int tomb = -1;
    int ix = KeyProbe(*this, key, &tomb);
    if (ix >= 0) {
        SelectionKeyFree(&key);
        return false;
    }
    if (len(state) == 0 || (used + 1) * 3 >= len(state) * 2) {
        KeyGrow(this);
        tomb = -1;
        ix = KeyProbe(*this, key, &tomb);
    }
    int at = tomb >= 0 ? tomb : -1;
    if (at < 0) {
        int mask = len(state) - 1;
        at = (int)(KeyHash(key) & (uint32_t)mask);
        while (state[at] == 1) at = (at + 1) & mask;
    }
    keys[at] = key;
    state[at] = 1;
    used++;
    return true;
}

bool SelectionModel::KeySet::Remove(const SelectionKey& key) {
    if (all) {
        SelectionKey owned = SelectionKeyDup(key);
        int tomb = -1;
        int ix = KeyProbe(*this, owned, &tomb);
        if (ix >= 0) {
            SelectionKeyFree(&owned);
            return false;
        }
        if (len(state) == 0 || (used + 1) * 3 >= len(state) * 2) KeyGrow(this);
        int mask = len(state) - 1;
        int at = (int)(KeyHash(owned) & (uint32_t)mask);
        while (state[at] == 1) at = (at + 1) & mask;
        keys[at] = owned;
        state[at] = 1;
        used++;
        return true;
    }
    int ix = KeyProbe(*this, key, nullptr);
    if (ix < 0) return false;
    SelectionKeyFree(&keys[ix]);
    state[ix] = 2;
    used--;
    return true;
}

void SelectionModel::KeySet::Fill() {
    Free();
    all = true;
}

void SelectionModel::KeySet::Union(KeySet* other) {
    if (!all && !other->all) {
        for (int i = 0; i < len(other->state); i++) {
            if (other->state[i] == 1) {
                Insert(other->keys[i]);
                other->keys[i] = {};
                other->state[i] = 0;
            }
        }
        other->used = 0;
        other->Free();
        return;
    }
    if (all && !other->all) {
        for (int i = 0; i < len(other->state); i++) {
            if (other->state[i] == 1) Remove(other->keys[i]);
        }
        other->Free();
        return;
    }
    if (!all && other->all) {
        KeySet excluded;
        for (int i = 0; i < len(other->state); i++) {
            if (other->state[i] == 1 && !Contains(other->keys[i])) {
                excluded.Insert(SelectionKeyDup(other->keys[i]));
            }
        }
        Free();
        all = true;
        keys = (Vec<SelectionKey>&&)excluded.keys;
        state = (Vec<uint8_t>&&)excluded.state;
        used = excluded.used;
        excluded.used = 0;
        other->Free();
        return;
    }
    KeySet keep;
    int mine = used;
    int theirs = other->used;
    if (mine <= theirs) {
        for (int i = 0; i < len(state); i++) {
            if (state[i] == 1 && other->Contains(keys[i])) {
                keep.Insert(keys[i]);
                keys[i] = {};
                state[i] = 0;
            }
        }
    } else {
        for (int i = 0; i < len(other->state); i++) {
            if (other->state[i] == 1 && Contains(other->keys[i])) {
                keep.Insert(SelectionKeyDup(other->keys[i]));
            }
        }
    }
    Free();
    all = true;
    keys = (Vec<SelectionKey>&&)keep.keys;
    state = (Vec<uint8_t>&&)keep.state;
    used = keep.used;
    keep.used = 0;
    other->Free();
}

int SelectionModel::IndexSelection::Count(int total) const {
    int span =
        hasRange && range.end > range.start ? range.end - range.start : 0;
    return base.Len(total) + span - overlap;
}

bool SelectionModel::IndexSelection::Contains(int row) const {
    if (hasRange && row >= range.start && row < range.end) return true;
    return base.Contains(row);
}

static bool RangesNest(int a0, int a1, int b0, int b1) {
    return (a0 <= b0 && b1 <= a1) || (b0 <= a0 && a1 <= b1);
}

static bool SameRange(int old0, int old1, int oldOut, int neu0, int neu1,
                      int neuOut, bool anchorOutside) {
    if (oldOut != neuOut) return false;
    if (old0 >= old1 || RangesNest(old0, old1, neu0, neu1)) return true;
    return neuOut == (anchorOutside ? 1 : 0);
}

static void RangePieces(int a0, int a1, int b0, int b1, int* l0, int* l1,
                        int* r0, int* r1) {
    *l0 = a0;
    *l1 = a1 < b0 ? a1 : b0;
    if (*l1 < *l0) *l1 = *l0;
    *r0 = a0 > b1 ? a0 : b1;
    *r1 = a1;
    if (*r0 > *r1) *r0 = *r1;
}

bool SelectionModel::IndexSelection::Extend(int anchorRow, int start, int end,
                                            bool additive, int total) {
    int old0 = hasRange ? range.start : anchorRow;
    int old1 = hasRange ? range.end : anchorRow;
    if (!additive && !base.IsCleared()) {
        int overlapNow = base.CountIn(start, end);
        int oldCount =
            base.Len(total) + (old1 > old0 ? old1 - old0 : 0) - overlap;
        bool unchanged = oldCount == (end - start) &&
                         overlapNow == base.Len(total) && start <= old0 &&
                         old1 <= end;
        base.Clear();
        overlap = 0;
        hasRange = true;
        range = Range{start, end};
        return !unchanged;
    }
    int oldOutside = (old1 > old0 ? old1 - old0 : 0) - overlap;
    int l0, l1, r0, r1;
    RangePieces(start, end, old0, old1, &l0, &l1, &r0, &r1);
    overlap += base.CountIn(l0, l1);
    overlap += base.CountIn(r0, r1);
    RangePieces(old0, old1, start, end, &l0, &l1, &r0, &r1);
    overlap -= base.CountIn(l0, l1);
    overlap -= base.CountIn(r0, r1);
    int neuOutside = (end - start) - overlap;
    bool unchanged = SameRange(old0, old1, oldOutside, start, end, neuOutside,
                               !base.Contains(anchorRow));
    hasRange = true;
    range = Range{start, end};
    return !unchanged;
}

int SelectionModel::KeyRange::Outside() const {
    int span = rows.end > rows.start ? rows.end - rows.start : 0;
    return span > overlap ? span - overlap : 0;
}

int SelectionModel::KeySelection::BaseLen(int total) const {
    int presentNow = present < 0 ? base.Listed() : present;
    if (base.all) return total > presentNow ? total - presentNow : 0;
    return presentNow;
}

int SelectionModel::KeySelection::CountWith(bool has, const KeyRange* band,
                                            int total) const {
    return BaseLen(total) + (has && band ? band->Outside() : 0);
}

int SelectionModel::KeySelection::Count(int total) const {
    return CountWith(hasRange, &range, total);
}

void SelectionModel::KeySelection::ClearBase() {
    base.Clear();
    present = 0;
}

void SelectionModel::KeySelection::SetSelected(SelectionKey key,
                                               bool selected) {
    int listed = base.Listed();
    if (selected)
        base.Insert(key);
    else {
        base.Remove(key);
        SelectionKeyFree(&key);
    }
    if (present >= 0) {
        int now = base.Listed();
        if (now > listed)
            present++;
        else if (now < listed && present > 0)
            present--;
    }
}

bool SelectionModel::KeySelection::Contains(const SelectionKey& key) const {
    if (hasRange && range.keys.Contains(key)) return true;
    return base.Contains(key);
}

bool SelectionModel::KeySelection::Extend(SelectionModel* model, int anchorRow,
                                          int start, int end, bool additive,
                                          int total,
                                          const SelectionRows& rows) {
    int old0 = hasRange ? range.rows.start : anchorRow;
    int old1 = hasRange ? range.rows.end : anchorRow;
    int oldOutside = hasRange ? range.Outside() : 0;
    int baseLen = BaseLen(total);
    auto keyAt = [&](int row) { return model->KeyOf(row, rows); };
    if (!additive && !base.IsCleared()) {
        int count = baseLen + oldOutside;
        KeySet built;
        int overlapNow = 0;
        for (int row = start; row < end; row++) {
            SelectionKey key = keyAt(row);
            if (base.Contains(key)) overlapNow++;
            built.Insert(key);
        }
        bool unchanged = count == (end - start) && overlapNow == baseLen &&
                         start <= old0 && old1 <= end;
        ClearBase();
        if (hasRange) range.keys.Free();
        range.keys = built;
        built.used = 0;
        range.rows = Range{start, end};
        range.overlap = 0;
        hasRange = true;
        return !unchanged;
    }
    if (hasRange) range.keys.Free();
    KeySet built;
    int overlapNow = 0;
    for (int row = start; row < end; row++) {
        SelectionKey key = keyAt(row);
        if (base.Contains(key)) overlapNow++;
        built.Insert(key);
    }
    range.keys = built;
    built.used = 0;
    range.rows = Range{start, end};
    range.overlap = overlapNow;
    hasRange = true;
    SelectionKey anchor = keyAt(anchorRow);
    bool unchanged = SameRange(old0, old1, oldOutside, start, end,
                               range.Outside(), !base.Contains(anchor));
    SelectionKeyFree(&anchor);
    return !unchanged;
}

SelectionKey SelectionModel::KeyOf(int row, const SelectionRows& rows) const {
    if (keyed && rows.key) {
        SelectionKey key;
        if (rows.key(rows.data, row, &key)) return key;
    }
    return SelectionKey::Index(row);
}

void SelectionModel::SetEndpoints(int row, SelectionKey key) {
    SelectionKeyFree(&anchorKey);
    SelectionKeyFree(&leadKey);
    anchorKey = SelectionKeyDup(key);
    leadKey = key;
    anchorRow = row;
    leadRow = row;
    hasAnchor = true;
    hasLead = true;
    rowsStale = false;
}

void SelectionModel::CommitRange() {
    if (store == Store::Indexes && indexes.hasRange) {
        indexes.base.Insert(indexes.range.start, indexes.range.end);
        indexes.hasRange = false;
        indexes.overlap = 0;
    } else if (store == Store::Keys && keys.hasRange) {
        int count = keys.CountWith(true, &keys.range, total);
        keys.base.Union(&keys.range.keys);
        keys.hasRange = false;
        if (keys.present >= 0) {
            keys.present =
                keys.base.all ? (total > count ? total - count : 0) : count;
        }
    }
}

int SelectionModel::Count() const {
    if (store == Store::Single) return singleSelected ? 1 : 0;
    if (store == Store::Indexes) return indexes.Count(total);
    return keys.Count(total);
}

void SelectionModel::CountPresent(const SelectionRows& rows) const {
    if (store != Store::Keys || keys.present >= 0) return;
    int n = 0;
    int limit = total < rows.Count() ? total : rows.Count();
    for (int row = 0; row < limit; row++) {
        SelectionKey key = KeyOf(row, rows);
        if (keys.base.Contains(key) != keys.base.all && !keys.base.all) {
            // listed membership, not the inverted selection
        }
        bool listed = KeyProbe(keys.base, key, nullptr) >= 0;
        if (listed) n++;
        SelectionKeyFree(&key);
    }
    keys.present = n;
}

bool SelectionModel::Contains(const SelectionKey& key) const {
    if (store == Store::Single) {
        return singleSelected && hasLead && SelectionKeyEq(leadKey, key);
    }
    if (store == Store::Indexes) {
        if (key.kind != SelectionKeyKind::Index) return false;
        int row = (int)key.num;
        return row < total && indexes.Contains(row);
    }
    return keys.Contains(key);
}

bool SelectionModel::IsRowSelected(int row, const SelectionRows& rows) const {
    if (IsMultiple() && row >= total) return false;
    if (store == Store::Single) {
        if (!singleSelected || !hasLead) return false;
        if (rowsStale) {
            SelectionKey key = KeyOf(row, rows);
            bool same = SelectionKeyEq(key, leadKey);
            SelectionKeyFree(&key);
            return same;
        }
        return leadRow == row;
    }
    if (store == Store::Indexes) return indexes.Contains(row);
    SelectionKey key = KeyOf(row, rows);
    bool selected = keys.Contains(key);
    SelectionKeyFree(&key);
    return selected;
}

void SelectionModel::SelectedRows(const SelectionRows& rows,
                                  Vec<int>* out) const {
    if (!out) return;
    VecReset(*out);
    int n = rows.Count();
    if (store == Store::Single) {
        if (!singleSelected) return;
        if (!rowsStale) {
            if (hasLead) VecAppend(*out, leadRow);
            return;
        }
        for (int row = 0; row < n; row++) {
            if (Contains(SelectionKey::Index(row)) && !keyed) {
                VecAppend(*out, row);
                return;
            }
            SelectionKey key = KeyOf(row, rows);
            bool hit = Contains(key);
            SelectionKeyFree(&key);
            if (hit) {
                VecAppend(*out, row);
                return;
            }
        }
        return;
    }
    if (store == Store::Indexes && !indexes.base.all) {
        RangeSet listed = indexes.base.rows;
        if (indexes.hasRange)
            listed.Insert(indexes.range.start, indexes.range.end);
        for (int i = 0; i < len(listed.ranges); i++) {
            for (int row = listed.ranges[i].start; row < listed.ranges[i].end;
                 row++) {
                VecAppend(*out, row);
            }
        }
        return;
    }
    for (int row = 0; row < n; row++) {
        if (IsRowSelected(row, rows)) VecAppend(*out, row);
    }
}

int SelectionModel::SelectedCount(const SelectionRows& rows) const {
    if (store == Store::Single && singleSelected && rowsStale) {
        Vec<int> found;
        SelectedRows(rows, &found);
        return len(found) > 0 ? 1 : 0;
    }
    CountPresent(rows);
    return Count();
}

bool SelectionModel::IsEmpty(const SelectionRows& rows) const {
    return SelectedCount(rows) == 0;
}

bool SelectionModel::HasAnchor() const {
    return hasAnchor;
}
bool SelectionModel::HasLead() const {
    return hasLead;
}
bool SelectionModel::Anchor(SelectionKey* out) const {
    if (!hasAnchor || !out) return false;
    *out = SelectionKeyDup(anchorKey);
    return true;
}
bool SelectionModel::Lead(SelectionKey* out) const {
    if (!hasLead || !out) return false;
    *out = SelectionKeyDup(leadKey);
    return true;
}

int SelectionModel::AnchorRow(const SelectionRows& rows) {
    ResolveRows(rows);
    return hasAnchor ? anchorRow : -1;
}
int SelectionModel::LeadRow(const SelectionRows& rows) {
    ResolveRows(rows);
    return hasLead ? leadRow : -1;
}

bool SelectionModel::SelectOnly(int row, const SelectionRows& rows) {
    total = rows.Count();
    SelectionKey key = KeyOf(row, rows);
    bool unchanged = SelectedCount(rows) == 1 && IsRowSelected(row, rows) &&
                     hasAnchor && SelectionKeyEq(anchorKey, key) && hasLead &&
                     SelectionKeyEq(leadKey, key);
    if (store == Store::Single) {
        singleSelected = true;
    } else if (store == Store::Indexes) {
        indexes.base.Clear();
        indexes.hasRange = true;
        indexes.range = Range{row, row + 1};
        indexes.overlap = 0;
    } else {
        keys.ClearBase();
        if (keys.hasRange) keys.range.keys.Free();
        keys.range.keys.Clear();
        keys.range.keys.Insert(SelectionKeyDup(key));
        keys.range.rows = Range{row, row + 1};
        keys.range.overlap = 0;
        keys.hasRange = true;
    }
    SetEndpoints(row, key);
    return !unchanged;
}

bool SelectionModel::Toggle(int row, const SelectionRows& rows) {
    if (!IsMultiple()) return SelectOnly(row, rows);
    total = rows.Count();
    CommitRange();
    SelectionKey key = KeyOf(row, rows);
    if (store == Store::Indexes) {
        if (indexes.base.Contains(row))
            indexes.base.Remove(row, row + 1);
        else
            indexes.base.Insert(row, row + 1);
    } else if (store == Store::Keys) {
        bool selected = !keys.base.Contains(key);
        keys.SetSelected(SelectionKeyDup(key), selected);
    }
    SetEndpoints(row, key);
    return true;
}

bool SelectionModel::ExtendTo(int row, bool additive,
                              const SelectionRows& rows) {
    if (!IsMultiple()) return SelectOnly(row, rows);
    total = rows.Count();
    bool changed = ResolveRows(rows);
    CountPresent(rows);
    SelectionKey key = KeyOf(row, rows);
    int anchor = anchorRow;
    if (!hasAnchor) {
        anchorKey = SelectionKeyDup(key);
        anchorRow = row;
        hasAnchor = true;
        anchor = row;
        changed = true;
    }
    int start = anchor < row ? anchor : row;
    int end = (anchor > row ? anchor : row) + 1;
    if (store == Store::Indexes) {
        changed =
            indexes.Extend(anchor, start, end, additive, total) || changed;
    } else if (store == Store::Keys) {
        changed =
            keys.Extend(this, anchor, start, end, additive, total, rows) ||
            changed;
    }
    if (!hasLead || !SelectionKeyEq(leadKey, key)) changed = true;
    SelectionKeyFree(&leadKey);
    leadKey = key;
    leadRow = row;
    hasLead = true;
    return changed;
}

bool SelectionModel::SelectAll(const SelectionRows& rows) {
    total = rows.Count();
    bool unchanged = SelectedCount(rows) == total;
    if (store == Store::Single) return false;
    if (store == Store::Indexes) {
        indexes.base.Fill();
        indexes.hasRange = false;
        indexes.overlap = 0;
    } else {
        keys.base.Fill();
        keys.present = 0;
        if (keys.hasRange) keys.range.keys.Free();
        keys.hasRange = false;
    }
    return !unchanged;
}

bool SelectionModel::Clear(const SelectionRows& rows) {
    bool unchanged = IsEmpty(rows);
    if (store == Store::Single)
        singleSelected = false;
    else if (store == Store::Indexes) {
        indexes.base.Clear();
        indexes.hasRange = false;
        indexes.overlap = 0;
    } else {
        keys.ClearBase();
        if (keys.hasRange) keys.range.keys.Free();
        keys.hasRange = false;
    }
    return !unchanged;
}

bool SelectionModel::Reset(const SelectionRows& rows) {
    bool changed = Clear(rows) || hasAnchor || hasLead;
    SelectionKeyFree(&anchorKey);
    SelectionKeyFree(&leadKey);
    hasAnchor = false;
    hasLead = false;
    rowsStale = false;
    return changed;
}

bool SelectionModel::SelectRows(const int* list, int n,
                                const SelectionRows& rows) {
    total = rows.Count();
    if (!IsMultiple()) {
        int last = -1;
        for (int i = 0; i < n; i++) {
            if (list[i] >= 0 && list[i] < total) last = list[i];
        }
        if (last < 0) return Clear(rows);
        return SelectOnly(last, rows);
    }
    int first = -1;
    int last = -1;
    SelectionKey firstKey;
    SelectionKey lastKey;
    bool unchanged = true;
    IndexSelection nextIndex;
    KeySelection nextKeys;
    bool useIndex = store == Store::Indexes;
    for (int i = 0; i < n; i++) {
        int row = list[i];
        if (row < 0 || row >= total) continue;
        SelectionKey key = KeyOf(row, rows);
        unchanged = unchanged && IsRowSelected(row, rows);
        if (useIndex)
            nextIndex.base.Insert(row, row + 1);
        else
            nextKeys.SetSelected(SelectionKeyDup(key), true);
        if (first < 0) {
            first = row;
            firstKey = SelectionKeyDup(key);
        }
        SelectionKeyFree(&lastKey);
        last = row;
        lastKey = key;
    }
    int before = SelectedCount(rows);
    if (useIndex) {
        indexes.base.Clear();
        indexes = nextIndex;
        indexes.hasRange = false;
        store = Store::Indexes;
    } else {
        keys.ClearBase();
        if (keys.hasRange) keys.range.keys.Free();
        keys = nextKeys;
        store = Store::Keys;
    }
    unchanged = unchanged && before == Count();
    if (first >= 0) {
        unchanged = unchanged && hasAnchor &&
                    SelectionKeyEq(anchorKey, firstKey) && hasLead &&
                    SelectionKeyEq(leadKey, lastKey);
        SelectionKeyFree(&anchorKey);
        SelectionKeyFree(&leadKey);
        anchorKey = firstKey;
        leadKey = lastKey;
        anchorRow = first;
        leadRow = last;
        hasAnchor = true;
        hasLead = true;
        rowsStale = false;
    } else {
        SelectionKeyFree(&firstKey);
        SelectionKeyFree(&lastKey);
    }
    return !unchanged;
}

bool SelectionModel::SetMultiple(bool multiple) {
    if (multiple == IsMultiple()) return false;
    int before = Count();
    bool leadSelected = hasLead && Contains(leadKey);
    if (!multiple) {
        if (store == Store::Indexes) {
            indexes.base.Clear();
            indexes.hasRange = false;
        } else if (store == Store::Keys) {
            keys.ClearBase();
            if (keys.hasRange) keys.range.keys.Free();
            keys.hasRange = false;
        }
        store = Store::Single;
        singleSelected = leadSelected;
    } else if (keyed) {
        keys.ClearBase();
        if (leadSelected) {
            keys.SetSelected(SelectionKeyDup(leadKey), true);
            if (rowsStale) keys.present = -1;
        }
        store = Store::Keys;
    } else {
        indexes.base.Clear();
        indexes.hasRange = false;
        indexes.overlap = 0;
        if (leadSelected) indexes.base.Insert(leadRow, leadRow + 1);
        store = Store::Indexes;
    }
    return before != Count();
}

bool SelectionModel::SetKeyed(bool keyedNow, const SelectionRows& rows) {
    if (keyedNow == keyed) return false;
    total = rows.Count();
    bool changed = ResolveRows(rows);
    CountPresent(rows);
    CommitRange();
    int before = Count();
    keyed = true;
    if (store == Store::Indexes) {
        KeySelection next;
        next.base.all = indexes.base.all;
        for (int i = 0; i < len(indexes.base.rows.ranges); i++) {
            Range band = indexes.base.rows.ranges[i];
            for (int row = band.start; row < band.end; row++) {
                next.base.Insert(KeyOf(row, rows));
            }
        }
        next.present = next.base.Listed();
        indexes.base.Clear();
        keys = next;
        store = Store::Keys;
    } else if (store == Store::Keys) {
        keyed = false;
        IndexSelection next;
        next.base.all = keys.base.all;
        for (int row = 0; row < total; row++) {
            SelectionKey key = KeyOf(row, rows);
            bool listed = KeyProbe(keys.base, key, nullptr) >= 0;
            SelectionKeyFree(&key);
            if (listed) next.base.rows.Insert(row, row + 1);
        }
        keys.ClearBase();
        indexes = next;
        store = Store::Indexes;
    }
    keyed = keyedNow;
    if (hasAnchor) {
        SelectionKeyFree(&anchorKey);
        anchorKey = KeyOf(anchorRow, rows);
    }
    if (hasLead) {
        SelectionKeyFree(&leadKey);
        leadKey = KeyOf(leadRow, rows);
    }
    changed = changed || before != Count();
    return changed;
}

bool SelectionModel::InvalidateRows(int rowCount) {
    CommitRange();
    if (keyed) {
        total = rowCount;
        rowsStale = hasAnchor || hasLead;
        if (store == Store::Single) return singleSelected;
        bool hasKeys = keys.base.Listed() > 0;
        keys.present = hasKeys ? -1 : 0;
        return hasKeys || keys.base.all;
    }
    int beforeCount = Count();
    bool beforeAnchor = hasAnchor;
    bool beforeLead = hasLead;
    total = rowCount;
    if (hasAnchor && anchorRow >= rowCount) {
        SelectionKeyFree(&anchorKey);
        hasAnchor = false;
    }
    if (hasLead && leadRow >= rowCount) {
        SelectionKeyFree(&leadKey);
        hasLead = false;
    }
    if (store == Store::Single)
        singleSelected = singleSelected && hasLead;
    else if (store == Store::Indexes)
        indexes.base.rows.Truncate(rowCount);
    return beforeCount != Count() || beforeAnchor != hasAnchor ||
           beforeLead != hasLead;
}

bool SelectionModel::ResolveRows(const SelectionRows& rows) {
    if (!rowsStale) return false;
    rowsStale = false;
    bool anchorFound = !hasAnchor;
    bool leadFound = !hasLead;
    int anchorAt = anchorRow;
    int leadAt = leadRow;
    int n = rows.Count();
    for (int row = 0; row < n && !(anchorFound && leadFound); row++) {
        SelectionKey key = KeyOf(row, rows);
        if (!anchorFound && SelectionKeyEq(anchorKey, key)) {
            anchorAt = row;
            anchorFound = true;
        }
        if (!leadFound && SelectionKeyEq(leadKey, key)) {
            leadAt = row;
            leadFound = true;
        }
        SelectionKeyFree(&key);
    }
    bool changed = !anchorFound || !leadFound;
    if (!anchorFound) {
        SelectionKeyFree(&anchorKey);
        hasAnchor = false;
    } else if (hasAnchor) {
        anchorRow = anchorAt;
    }
    if (!leadFound) {
        SelectionKeyFree(&leadKey);
        hasLead = false;
    } else if (hasLead) {
        leadRow = leadAt;
    }
    if (store == Store::Single) singleSelected = singleSelected && hasLead;
    return changed;
}

} // namespace gpui
