#include "Test.h"

// crates/base/src/selection: the shared model for list, table and tree.

struct SelectionRowsFixture {
    int count = 0;
    int calls = 0;
};

static int SelectionRowCount(void* data) {
    return ((SelectionRowsFixture*)data)->count;
}

static bool SelectionRowKey(void* data, int row, SelectionKey* out) {
    auto* rows = (SelectionRowsFixture*)data;
    rows->calls++;
    *out = SelectionKey::Id((uint64_t)row * 10);
    return true;
}

static SelectionRows SelectionSource(SelectionRowsFixture* rows, bool keyed) {
    SelectionRows source;
    source.count = SelectionRowCount;
    source.key = keyed ? SelectionRowKey : nullptr;
    source.data = rows;
    return source;
}

static bool SelectionIs(SelectionModel* model, const SelectionRows& rows,
                        const int* want, int n, int anchor, int lead) {
    Vec<int> got;
    model->SelectedRows(rows, &got);
    if (model->SelectedCount(rows) != len(got) || len(got) != n) return false;
    for (int i = 0; i < n; i++) {
        if (got[i] != want[i]) return false;
    }
    return model->AnchorRow(rows) == anchor && model->LeadRow(rows) == lead;
}

static void SelectionInteractionRules(bool keyed) {
    SelectionRowsFixture rows;
    rows.count = 20;
    SelectionRows source = SelectionSource(&rows, keyed);
    SelectionModel model;
    model.Multiple(true);
    if (keyed) model.Keyed(true);
    utassert(model.SelectOnly(3, source));
    const int only[] = {3};
    utassert(SelectionIs(&model, source, only, 1, 3, 3));
    utassert(model.Toggle(5, source));
    const int both[] = {3, 5};
    utassert(SelectionIs(&model, source, both, 2, 5, 5));
    utassert(model.Toggle(5, source));
    utassert(SelectionIs(&model, source, only, 1, 5, 5));
    utassert(model.ExtendTo(8, false, source));
    const int span[] = {5, 6, 7, 8};
    utassert(SelectionIs(&model, source, span, 4, 5, 8));
    model.Toggle(11, source);
    utassert(model.ExtendTo(13, true, source));
    const int added[] = {5, 6, 7, 8, 11, 12, 13};
    utassert(SelectionIs(&model, source, added, 7, 11, 13));
    model.SelectOnly(14, source);
    model.ExtendTo(15, false, source);
    model.ExtendTo(16, false, source);
    const int arrows[] = {14, 15, 16};
    utassert(SelectionIs(&model, source, arrows, 3, 14, 16));
    utassert(model.SelectAll(source));
    utassert(model.SelectedCount(source) == 20);
    utassert(model.AnchorRow(source) == 14 && model.LeadRow(source) == 16);
    utassert(model.Clear(source));
    utassert(model.SelectedCount(source) == 0);
    utassert(model.AnchorRow(source) == 14 && model.LeadRow(source) == 16);
    utassert(model.ExtendTo(12, false, source));
    const int back[] = {12, 13, 14};
    utassert(SelectionIs(&model, source, back, 3, 14, 12));
}

static void SelectionSingleModeCollapses() {
    SelectionRowsFixture rows;
    rows.count = 10;
    for (int keyed = 0; keyed < 2; keyed++) {
        SelectionRows source = SelectionSource(&rows, keyed != 0);
        SelectionModel model;
        if (keyed) model.Keyed(true);
        model.SelectOnly(2, source);
        utassert(model.Toggle(4, source));
        const int four[] = {4};
        utassert(SelectionIs(&model, source, four, 1, 4, 4));
        utassert(model.ExtendTo(7, true, source));
        const int seven[] = {7};
        utassert(SelectionIs(&model, source, seven, 1, 7, 7));
        utassert(!model.SelectAll(source));
        utassert(model.IsRowSelected(7, source));
    }
}

static void SelectionUnchangedOperationsReportFalse() {
    SelectionRowsFixture rows;
    rows.count = 10;
    for (int keyed = 0; keyed < 2; keyed++) {
        SelectionRows source = SelectionSource(&rows, keyed != 0);
        SelectionModel model;
        model.Multiple(true);
        if (keyed) model.Keyed(true);
        utassert(!model.Clear(source));
        utassert(model.SelectOnly(0, source));
        utassert(!model.SelectOnly(0, source));
        utassert(!model.ExtendTo(0, false, source));
        utassert(model.ExtendTo(4, false, source));
        utassert(!model.ExtendTo(4, false, source));
        utassert(model.ExtendTo(2, false, source));
        utassert(!model.ExtendTo(2, false, source));
        utassert(model.SelectAll(source));
        utassert(!model.SelectAll(source));
    }
}

void TestSelection() {
    TestSuite("selection");
    SelectionInteractionRules(false);
    SelectionInteractionRules(true);
    SelectionSingleModeCollapses();
    SelectionUnchangedOperationsReportFalse();
}
