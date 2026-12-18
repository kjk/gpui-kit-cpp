#ifndef GPUI_BASE_SELECTION_H_
#define GPUI_BASE_SELECTION_H_

// Shared multiple selection for lists, tables and trees.
// crates/base/src/selection.

#include "base.h"

namespace gpui {

enum class SelectionKeyKind : uint8_t {
    Index,
    Id,
    Name
};

// A stable identity of a selectable item. A name is an owned heap string.
struct SelectionKey {
    SelectionKeyKind kind = SelectionKeyKind::Index;
    uint64_t num = 0;
    Str name = {};

    static SelectionKey Index(int row);
    static SelectionKey Id(uint64_t id);
    static SelectionKey Name(Str name);
};

void SelectionKeyFree(SelectionKey* key);
SelectionKey SelectionKeyDup(const SelectionKey& key);
bool SelectionKeyEq(const SelectionKey& a, const SelectionKey& b);

// The rows a selection reads, in display order. `key` is null when items
// are identified by row. A key callback owns the name it writes.
struct SelectionRows {
    int (*count)(void* data) = nullptr;
    bool (*key)(void* data, int row, SelectionKey* out) = nullptr;
    void* data = nullptr;

    int Count() const { return count ? count(data) : 0; }
};

// Selection of one list, table or tree. Mutators return whether the
// selection, anchor or lead changed. Not copied: it owns its storage.
struct SelectionModel {
    SelectionModel() = default;
    ~SelectionModel();
    SelectionModel(const SelectionModel&) = delete;
    SelectionModel& operator=(const SelectionModel&) = delete;

    void Free();
    SelectionModel& Multiple(bool multiple);
    SelectionModel& Keyed(bool keyed);

    bool IsMultiple() const;
    bool IsKeyed() const;
    int SelectedCount(const SelectionRows& rows) const;
    bool IsEmpty(const SelectionRows& rows) const;
    bool HasAnchor() const;
    bool HasLead() const;
    bool Anchor(SelectionKey* out) const;
    bool Lead(SelectionKey* out) const;
    int AnchorRow(const SelectionRows& rows);
    int LeadRow(const SelectionRows& rows);
    bool Contains(const SelectionKey& key) const;
    bool IsRowSelected(int row, const SelectionRows& rows) const;
    void SelectedRows(const SelectionRows& rows, Vec<int>* out) const;

    bool SelectOnly(int row, const SelectionRows& rows);
    bool Toggle(int row, const SelectionRows& rows);
    bool ExtendTo(int row, bool additive, const SelectionRows& rows);
    bool SelectAll(const SelectionRows& rows);
    bool Clear(const SelectionRows& rows);
    bool Reset(const SelectionRows& rows);
    // `n` rows, ignored when they are past the row count. Single mode
    // keeps the last one.
    bool SelectRows(const int* list, int n, const SelectionRows& rows);
    bool SetMultiple(bool multiple);
    bool SetKeyed(bool keyed, const SelectionRows& rows);
    bool InvalidateRows(int rowCount);
    bool ResolveRows(const SelectionRows& rows);

    struct Range {
        int start = 0;
        int end = 0;
    };
    struct RangeSet {
        Vec<Range> ranges;
        int count = 0;
        void Clear();
        bool Contains(int row) const;
        int CountIn(int start, int end) const;
        int Insert(int start, int end);
        int Remove(int start, int end);
        int Truncate(int end);
    };
    struct RowSet {
        bool all = false;
        RangeSet rows;
        bool Contains(int row) const;
        int Len(int total) const;
        int CountIn(int start, int end) const;
        void Insert(int start, int end);
        void Remove(int start, int end);
        bool IsCleared() const;
        void Clear();
        void Fill();
    };
    struct KeySet {
        bool all = false;
        Vec<SelectionKey> keys;
        Vec<uint8_t> state;
        int used = 0;
        void Clear();
        void Free();
        bool Contains(const SelectionKey& key) const;
        bool Insert(SelectionKey key);
        bool Remove(const SelectionKey& key);
        int Listed() const { return used; }
        bool IsCleared() const { return !all && used == 0; }
        void Fill();
        void Union(KeySet* other);
    };
    struct IndexSelection {
        RowSet base;
        bool hasRange = false;
        Range range;
        int overlap = 0;
        int Count(int total) const;
        bool Contains(int row) const;
        bool Extend(int anchorRow, int start, int end, bool additive,
                    int total);
    };
    struct KeyRange {
        Range rows;
        KeySet keys;
        int overlap = 0;
        int Outside() const;
    };
    friend struct KeySelection;
    struct KeySelection {
        KeySet base;
        bool hasRange = false;
        KeyRange range;
        // -1 until the next read counts keys that belong to current rows.
        mutable int present = 0;
        int Count(int total) const;
        int CountWith(bool hasRange, const KeyRange* range, int total) const;
        int BaseLen(int total) const;
        void ClearBase();
        void SetSelected(SelectionKey key, bool selected);
        bool Contains(const SelectionKey& key) const;
        bool Extend(SelectionModel* model, int anchorRow, int start, int end,
                    bool additive, int total, const SelectionRows& rows);
    };

    enum class Store : uint8_t {
        Single,
        Indexes,
        Keys
    };

    bool keyed = false;
    Store store = Store::Single;
    bool singleSelected = false;
    IndexSelection indexes;
    KeySelection keys;
    bool hasAnchor = false;
    bool hasLead = false;
    SelectionKey anchorKey;
    SelectionKey leadKey;
    int anchorRow = 0;
    int leadRow = 0;
    bool rowsStale = false;
    int total = 0;

    SelectionKey KeyOf(int row, const SelectionRows& rows) const;
    void SetEndpoints(int row, SelectionKey key);
    void CommitRange();
    int Count() const;
    void CountPresent(const SelectionRows& rows) const;
    bool SameLead(int row, const SelectionKey& key,
                  const SelectionRows& rows) const;
};

} // namespace gpui

#endif // GPUI_BASE_SELECTION_H_
