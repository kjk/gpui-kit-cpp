/* Ported from crates/base/src/input/base/undo_manager.rs, mod tests.
 *
 * All four Rust cases are here. Rust's `undo()` clones the change list out;
 * this one hands back the transaction that moved to the other stack, so a
 * case that asserts on `.len()` asserts on `->len` and one that reads a
 * change reads it in place. */

#include "Test.h"

static Change TypingChange(int offset, const char* text) {
    Str s = Str(text);
    int end = offset + len(s);
    Change c = {};
    c.oldRange = SelectionAt(offset);
    c.oldText = StrDup(Str{});
    c.newRange = Selection{offset, end};
    c.newText = StrDup(s);
    c.selBefore = SelectionAt(offset);
    c.selAfter = SelectionAt(end);
    return c;
}

static void AdjacentTypingTransactionsCoalesce() {
    UndoManager m;
    UndoRecordTransaction(&m, TypingChange(0, "a"), EditIntent::Typing);
    UndoRecordTransaction(&m, TypingChange(1, "b"), EditIntent::Typing);

    // The run is kept as one insertion, so undo replays a single change
    // (#3260).
    const UndoTransaction* t = UndoPopUndo(&m);
    utassert(t && t->len == 1);
    utassert(t && StrEq(t->changes[0].newText, StrL("ab")));
    utassert(t && t->changes[0].oldRange.IsEmpty() &&
             t->changes[0].oldRange.start == 0);
    utassert(t && t->changes[0].newRange.start == 0 &&
             t->changes[0].newRange.end == 2);
    utassert(t && t->changes[0].selAfter.start == 2);
    utassert(UndoPopUndo(&m) == nullptr);
}

// undo_manager.rs group_interval_coalesces_typing_within_the_interval and
// typing_after_the_group_interval_starts_a_new_transaction.
static void AdjacentTypingRespectsTheGroupInterval() {
    for (bool expired : {false, true}) {
        App* app = TestAppNew();
        UndoManager manager;
        UndoSetGroupInterval(&manager, 1000);
        UndoRecordTransaction(&manager, TypingChange(0, "a"),
                              EditIntent::Typing);
        TestAdvanceClock(app, expired ? 2000 : 500);
        UndoRecordTransaction(&manager, TypingChange(1, "b"),
                              EditIntent::Typing);

        const UndoTransaction* latest = UndoPopUndo(&manager);
        utassert(latest && latest->len == 1 &&
                 StrEq(latest->changes[0].newText, expired ? "b" : "ab"));
        if (expired) {
            const UndoTransaction* first = UndoPopUndo(&manager);
            utassert(first && first->len == 1 &&
                     StrEq(first->changes[0].newText, "a"));
        }
        utassert(UndoPopUndo(&manager) == nullptr);
        TestAppFree(app);
    }
}

static bool IsRunOfA(const UndoTransaction* t, int offset, int n) {
    if (!t || t->len != 1) {
        return false;
    }
    const Change& c = t->changes[0];
    if (len(c.newText) != n || c.newRange.start != offset ||
        c.newRange.end != offset + n) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (c.newText.s[i] != 'a') {
            return false;
        }
    }
    return true;
}

static void ExplicitTransactionCollectsMultipleChanges() {
    UndoManager m;
    UndoBeginTransaction(&m);
    UndoRecordTransaction(&m, TypingChange(0, "a"), EditIntent::Typing);
    UndoRecordTransaction(&m, TypingChange(1, "b"), EditIntent::Typing);
    UndoCommitTransaction(&m);

    // One undo entry that holds both changes; the caller replays them in
    // reverse application order.
    const UndoTransaction* t = UndoPopUndo(&m);
    utassert(t && t->len == 2);
    utassert(t && StrEq(t->changes[0].newText, StrL("a")));
    utassert(t && StrEq(t->changes[1].newText, StrL("b")));
    utassert(UndoPopUndo(&m) == nullptr);
}

static void LimitsTheNumberOfRetainedTransactions() {
    UndoManager m;
    for (int offset = 0; offset < 1100; offset++) {
        UndoRecordTransaction(&m, TypingChange(offset, "a"),
                              EditIntent::Atomic);
    }
    // MAX_UNDO_TRANSACTIONS is 1000; the oldest fall off the front.
    for (int i = 0; i < 1000; i++) {
        utassert(UndoPopUndo(&m) != nullptr);
    }
    utassert(UndoPopUndo(&m) == nullptr);
}

static void SplitsACoalescedTransactionBeforeItGrowsTooLarge() {
    UndoManager m;
    for (int offset = 0; offset < 1100; offset++) {
        UndoRecordTransaction(&m, TypingChange(offset, "a"),
                              EditIntent::Typing);
    }
    // MAX_CHANGES_PER_TRANSACTION is 1000: the run splits at 1000, and the
    // remaining 100 make the second transaction, popped first. Each run is
    // merged into one insertion, but the split still happens after the same
    // number of keystrokes.
    const UndoTransaction* t = UndoPopUndo(&m);
    utassert(IsRunOfA(t, 1000, 100));
    t = UndoPopUndo(&m);
    utassert(IsRunOfA(t, 0, 1000));
    utassert(UndoPopUndo(&m) == nullptr);
}

// Not a Rust case: a no-op edit records nothing but still breaks the run, so
// the history it already had survives. state.rs's
// `test_undo_manager_noop_edit_breaks_coalescing_without_clearing_history`
// asserts the same thing through a whole InputState.
static void NoopEditBreaksCoalescingWithoutClearingHistory() {
    UndoManager m;
    UndoRecordTransaction(&m, TypingChange(0, "a"), EditIntent::Typing);

    Change noop = {};
    noop.oldRange = SelectionAt(1);
    noop.newRange = SelectionAt(1);
    noop.oldText = StrDup(Str{});
    noop.newText = StrDup(Str{});
    UndoRecordTransaction(&m, noop, EditIntent::Typing);

    UndoRecordTransaction(&m, TypingChange(1, "b"), EditIntent::Typing);

    // The boundary split them, so they are two steps rather than one.
    const UndoTransaction* t = UndoPopUndo(&m);
    utassert(t && t->len == 1);
    t = UndoPopUndo(&m);
    utassert(t && t->len == 1);
    utassert(UndoPopUndo(&m) == nullptr);
}

void TestUndoManager() {
    TestSuite("undo_manager");
    AdjacentTypingTransactionsCoalesce();
    AdjacentTypingRespectsTheGroupInterval();
    ExplicitTransactionCollectsMultipleChanges();
    LimitsTheNumberOfRetainedTransactions();
    SplitsACoalescedTransactionBeforeItGrowsTooLarge();
    NoopEditBreaksCoalescingWithoutClearingHistory();
}
