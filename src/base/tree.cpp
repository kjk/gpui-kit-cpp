#include "base/tree.h"
#include "base/actions.h"
#include "base/input_keys.h"
#include "base/layout_direction.h"
#include "gpui/keymap.h"

namespace gpui {

Str TreeContext() {
    return StrL("Tree");
}

void TreeInitKeys() {
    static uint32_t bound = 0;
    if (bound == KeymapGeneration()) {
        return;
    }
    bound = KeymapGeneration();
    const char* ctx = "Tree";
    KeyBinding bindings[] = {
        {"up", action::SelectUp(), ctx},
        {"down", action::SelectDown(), ctx},
        {"left", action::SelectLeft(), ctx},
        {"right", action::SelectRight(), ctx},
        {"home", action::SelectFirst(), ctx},
        {"end", action::SelectLast(), ctx},
        {"enter", action::Confirm(), ctx},
        {"shift-up", action::ExtendSelectionUp(), ctx},
        {"shift-down", action::ExtendSelectionDown(), ctx},
        {"secondary-a", input::SelectAll(), ctx},
    };
    KeymapBind(bindings, (int)(sizeof(bindings) / sizeof(bindings[0])));
}

void tree::init() {
    TreeInitKeys();
}

TreeAction TreeActionOf(uint32_t id) {
    if (id == action::SelectUp()) {
        return TreeAction::SelectPrev;
    }
    if (id == action::SelectDown()) {
        return TreeAction::SelectNext;
    }
    if (id == action::SelectLeft()) {
        return TreeAction::Collapse;
    }
    if (id == action::SelectRight()) {
        return TreeAction::Expand;
    }
    if (id == action::Confirm()) {
        return TreeAction::Confirm;
    }
    if (id == action::ExtendSelectionUp()) {
        return TreeAction::ExtendUp;
    }
    if (id == action::ExtendSelectionDown()) {
        return TreeAction::ExtendDown;
    }
    if (id == input::SelectAll()) {
        return TreeAction::SelectAll;
    }
    if (id == action::SelectFirst()) {
        return TreeAction::SelectFirst;
    }
    if (id == action::SelectLast()) {
        return TreeAction::SelectLast;
    }
    return TreeAction::None;
}

static int TreeEntryCount(void* data) {
    return len(((TreeState*)data)->entries);
}

static bool TreeEntryKey(void* data, int row, SelectionKey* out) {
    const TreeItem* it = TreeEntryItem((TreeState*)data, row);
    if (!it || !out) {
        return false;
    }
    *out = SelectionKey::Name(it->id);
    return true;
}

static SelectionRows TreeRowsOf(const TreeState* s) {
    SelectionRows rows;
    rows.count = TreeEntryCount;
    rows.key = TreeEntryKey;
    rows.data = const_cast<TreeState*>(s);
    return rows;
}

static void TreeNoteSelection(TreeState* s, Ctx* cx, bool changed) {
    if (!changed || !cx || !s->onSelectionChange.IsValid()) {
        return;
    }
    ListenerCall(cx->app, cx->win, s->onSelectionChange, nullptr);
}

void TreeSetMultiple(TreeState* s, bool multiple) {
    if (!s) {
        return;
    }
    if (multiple) {
        if (!s->selection.IsKeyed()) {
            s->selection.Keyed(true);
        }
        s->selection.Multiple(true);
    } else {
        s->selection.Multiple(false);
    }
    s->multiple = multiple;
}

bool TreeIsEntrySelected(const TreeState* s, int entryIx) {
    const TreeItem* it = TreeEntryItem(s, entryIx);
    if (!s || !it || it->disabled) {
        return false;
    }
    if (!s->multiple) {
        return s->selected == entryIx;
    }
    return s->selection.IsRowSelected(entryIx, TreeRowsOf(s));
}

void TreeSelectedIndices(const TreeState* s, Vec<int>* out) {
    if (!out) {
        return;
    }
    VecClear(*out);
    if (!s) {
        return;
    }
    if (!s->multiple) {
        if (TreeIsEntrySelected(s, s->selected)) {
            VecAppend(*out, s->selected);
        }
        return;
    }
    Vec<int> rows;
    s->selection.SelectedRows(TreeRowsOf(s), &rows);
    for (int i = 0; i < len(rows); i++) {
        if (TreeIsEntrySelected(s, rows[i])) {
            VecAppend(*out, rows[i]);
        }
    }
}

void TreeSetSelectedIndices(TreeState* s, Ctx* cx, const int* indices, int n) {
    if (!s) {
        return;
    }
    if (!s->multiple) {
        int last = -1;
        for (int i = 0; i < n; i++) {
            const TreeItem* it = TreeEntryItem(s, indices ? indices[i] : -1);
            if (it && !it->disabled) {
                last = indices[i];
            }
        }
        if (last != s->selected) {
            TreeSetSelected(s, cx, last);
        }
        return;
    }
    bool changed = s->selection.SelectRows(indices, n, TreeRowsOf(s));
    s->selected = s->selection.LeadRow(TreeRowsOf(s));
    TreeNoteSelection(s, cx, changed);
    if (cx) {
        Notify(cx);
    }
}

int TreeSelectPrev(int selected, int count) {
    if (count <= 0) {
        return -1;
    }
    int ix = selected < 0 ? 0 : selected;
    return ix == 0 ? count - 1 : ix - 1;
}

int TreeSelectNext(int selected, int count) {
    if (count <= 0) {
        return -1;
    }
    return selected >= 0 && selected < count - 1 ? selected + 1 : 0;
}

bool TreeCollapses(bool isFolder, bool isExpanded) {
    return isFolder && isExpanded;
}

bool TreeExpands(bool isFolder, bool isExpanded) {
    return isFolder && !isExpanded;
}

int TreeAddItem(TreeState* s, Str id, Str label, int parent) {
    TreeItem it;
    // Copies, owned by the state and freed with it — the convention
    // InputSetPlaceholder set. The strings used to be stored as handed in,
    // which left the caller's heap copies to leak: nothing freed them, and
    // nothing could have without also freeing a caller's literal. One
    // allocation: id and label are always a pair.
    StrDup2(id, label, it.id, it.label);
    it.parent = parent;
    int ix = len(s->items);
    if (parent >= 0 && parent < ix) {
        it.depth = s->items[parent].depth + 1;
        // A folder is an item something else calls its parent.
        s->items[parent].folder = true;
    }
    VecAppend(s->items, it);
    return ix;
}

// add_entry: the item, then the children of an expanded one.
static void TreeAddEntry(TreeState* s, int item) {
    VecAppend(s->entries, item);
    if (!s->items[item].expanded) {
        return;
    }
    for (int i = item + 1; i < len(s->items); i++) {
        if (s->items[i].parent == item) {
            TreeAddEntry(s, i);
        }
    }
}

void TreeRebuild(TreeState* s) {
    // Rebuilding can insert or remove entries before the selected and
    // right-clicked ones, so keep those by id instead of by index.
    Str selectedId = {};
    Str rightClickedId = {};
    if (s->selected >= 0 && s->selected < len(s->entries)) {
        selectedId = s->items[s->entries[s->selected]].id;
    }
    if (s->rightClicked >= 0 && s->rightClicked < len(s->entries)) {
        rightClickedId = s->items[s->entries[s->rightClicked]].id;
    }
    s->entries.len = 0;
    for (int i = 0; i < len(s->items); i++) {
        if (s->items[i].parent < 0) {
            TreeAddEntry(s, i);
        }
    }
    s->selected = selectedId.s ? TreeIndexOf(s, selectedId) : -1;
    s->rightClicked = rightClickedId.s ? TreeIndexOf(s, rightClickedId) : -1;
    if (s->multiple) {
        s->selection.InvalidateRows(len(s->entries));
    }
}

const TreeItem* TreeEntryItem(const TreeState* s, int entryIx) {
    if (entryIx < 0 || entryIx >= len(s->entries)) {
        return nullptr;
    }
    return &s->items[s->entries[entryIx]];
}

TreeEntry TreeEntryAt(const TreeState* s, int entryIx) {
    TreeEntry entry;
    if (!s || entryIx < 0 || entryIx >= len(s->entries)) {
        return entry;
    }
    entry.itemIx = s->entries[entryIx];
    entry.item = &s->items[entry.itemIx];
    entry.depth = entry.item->depth;
    return entry;
}

void TreeSetItems(TreeState* s, Ctx* cx, const TreeItem* items, int count) {
    if (!s) {
        return;
    }
    bool had = s->multiple &&
               (!s->selection.IsEmpty(TreeRowsOf(s)) || s->selection.HasLead());
    // The state owns every item's strings (see TreeAddItem): the old ones go
    // with the old items, and the new ones come in as copies.
    for (int i = 0; i < len(s->items); i++) {
        StrFree(s->items[i].id);
    }
    s->items.len = 0;
    if (items && count > 0) {
        for (int i = 0; i < count; i++) {
            TreeItem it = items[i];
            StrDup2(items[i].id, items[i].label, it.id, it.label);
            VecAppend(s->items, it);
        }
    }
    s->selected = -1;
    s->rightClicked = -1;
    if (s->multiple) {
        s->selection.Free();
        s->selection.Keyed(true);
        s->selection.Multiple(true);
    }
    TreeRebuild(s);
    if (had) {
        TreeNoteSelection(s, cx, true);
    }
    if (cx) {
        Notify(cx);
    }
}

int TreeIndexOf(const TreeState* s, Str id) {
    for (int i = 0; i < len(s->entries); i++) {
        if (base::StrEq(s->items[s->entries[i]].id, id)) {
            return i;
        }
    }
    return -1;
}

// cx.emit(TreeEvent::..) — see the note on ListEmit.
static void TreeEmit(TreeState* s, Ctx* cx, TreeEventKind kind, Str id,
                     int ix) {
    TreeEvent ev = {kind, id, ix};
    if (s->onEvent.IsValid()) {
        ListenerCall(cx->app, cx->win, s->onEvent, &ev);
    }
    EntityEmit(cx->app, cx->win, s->self, &ev);
}

bool TreeToggleExpandAt(TreeState* s, int entryIx, bool* expandedOut) {
    if (entryIx < 0 || entryIx >= len(s->entries)) {
        return false;
    }
    TreeItem& it = s->items[s->entries[entryIx]];
    if (!TreeItemIsFolder(&it) || it.disabled) {
        return false;
    }
    it.expanded = !it.expanded;
    if (expandedOut) {
        *expandedOut = it.expanded;
    }
    // A right-click marks a row, and the rows move when a folder opens.
    s->rightClicked = -1;
    TreeRebuild(s);
    return true;
}

void TreeToggleExpand(TreeState* s, Ctx* cx, int entryIx) {
    if (entryIx < 0 || entryIx >= len(s->entries)) {
        return;
    }
    Str id = s->items[s->entries[entryIx]].id;
    bool expanded = false;
    if (!TreeToggleExpandAt(s, entryIx, &expanded)) {
        return;
    }
    TreeEmit(s, cx,
             expanded ? TreeEventKind::Expanded : TreeEventKind::Collapsed, id,
             entryIx);
    Notify(cx);
}

// Which of the caller's items has `id`, in item order (not entry order: a
// collapsed item has no entry). -1 for none.
static int TreeItemById(const TreeState* s, Str id) {
    for (int i = 0; i < len(s->items); i++) {
        if (base::StrEq(s->items[i].id, id)) {
            return i;
        }
    }
    return -1;
}

int TreeRevealItem(TreeState* s, Str id) {
    int item = TreeItemById(s, id);
    if (item < 0) {
        return -1;
    }
    for (int p = s->items[item].parent; p >= 0; p = s->items[p].parent) {
        s->items[p].expanded = true;
    }
    TreeRebuild(s);
    return TreeIndexOf(s, id);
}

static void TreeExpandAncestors(TreeState* s, Ctx* cx, int item) {
    // ancestors() returns nearest parent to root and expand_ancestors walks
    // it in reverse, so observers see the root before its descendant.
    Vec<int> ancestors;
    for (int p = s->items[item].parent; p >= 0; p = s->items[p].parent) {
        VecAppend(ancestors, p);
    }
    for (int i = len(ancestors) - 1; i >= 0; i--) {
        TreeItem& ancestor = s->items[ancestors[i]];
        if (!ancestor.expanded) {
            ancestor.expanded = true;
            if (cx) {
                TreeEmit(s, cx, TreeEventKind::Expanded, ancestor.id, -1);
            }
        }
    }
    VecReset(ancestors);
}

int TreeRevealItem(TreeState* s, Ctx* cx, Str id, ScrollStrategy strategy) {
    if (!s) {
        return -1;
    }
    int item = TreeItemById(s, id);
    if (item < 0) {
        return -1;
    }

    TreeExpandAncestors(s, cx, item);
    TreeRebuild(s);
    int ix = TreeIndexOf(s, id);
    TreeScrollToItem(s, ix, strategy);
    if (cx) {
        Notify(cx);
    }
    return ix;
}

void TreeScrollToItem(TreeState* s, int entryIx, ScrollStrategy strategy) {
    if (s->viewportH <= 0) {
        return;
    }
    s->scrollY = VirtualListScrollToRow(len(s->entries), s->rowH, entryIx,
                                        s->scrollY, s->viewportH, strategy);
}

void TreeSetSelected(TreeState* s, Ctx* cx, int entryIx) {
    if (s->multiple) {
        bool changed = false;
        if (entryIx >= 0 && entryIx < len(s->entries)) {
            changed = s->selection.SelectOnly(entryIx, TreeRowsOf(s));
            s->selected = entryIx;
        } else {
            changed = s->selection.Clear(TreeRowsOf(s));
        }
        TreeNoteSelection(s, cx, changed);
        Notify(cx);
        return;
    }
    s->selected = entryIx;
    Notify(cx);
}

void TreeSetSelectedItem(TreeState* s, Ctx* cx, Str id) {
    if (!s) {
        return;
    }
    if (!id.s) {
        s->selected = -1;
    } else {
        int ix = TreeIndexOf(s, id);
        if (ix < 0) {
            int item = TreeItemById(s, id);
            if (item >= 0) {
                TreeExpandAncestors(s, cx, item);
                TreeRebuild(s);
                ix = TreeIndexOf(s, id);
            }
        }
        s->selected = ix;
    }
    if (cx) {
        Notify(cx);
    }
}

void TreeClick(TreeState* s, Ctx* cx, int entryIx, bool secondary, bool shift) {
    const TreeItem* it = TreeEntryItem(s, entryIx);
    if (!s || !it || it->disabled) {
        return;
    }
    s->rightClicked = -1;
    if (s->multiple) {
        SelectionRows rows = TreeRowsOf(s);
        bool changed = false;
        if (shift) {
            changed = s->selection.ExtendTo(entryIx, secondary, rows);
        } else if (secondary) {
            changed = s->selection.Toggle(entryIx, rows);
        } else {
            changed = s->selection.SelectOnly(entryIx, rows);
        }
        s->selected = entryIx;
        TreeNoteSelection(s, cx, changed);
        if (shift || secondary) {
            Notify(cx);
            return;
        }
    } else {
        s->selected = entryIx;
    }
    TreeToggleExpand(s, cx, entryIx);
    Notify(cx);
}

void TreeClickEntry(TreeState* s, Ctx* cx, int entryIx) {
    TreeClick(s, cx, entryIx, false, false);
}

// Selects only the entry at `ix` from the keyboard and scrolls it into view
// at the edge it was reached from.
static void TreeSelectEntry(TreeState* s, Ctx* cx, int ix, bool forward) {
    if (s->multiple) {
        bool changed = s->selection.SelectOnly(ix, TreeRowsOf(s));
        TreeNoteSelection(s, cx, changed);
    }
    s->selected = ix;
    // Rust scrolls to the top for Up and the bottom for Down; both
    // strategies come down to the same "move as little as you can" in
    // the list, which is what keeps the row that arrived on screen.
    TreeScrollToItem(s, ix,
                     forward ? ScrollStrategy::Bottom : ScrollStrategy::Top);
}

// The closest ancestor that can be selected, as the sidebar menu does: the
// entries above at a smaller depth, nearest first. -1 is none.
static int TreeSelectableAncestor(const TreeState* s, int ix) {
    int ancestorDepth = TreeEntryAt(s, ix).depth;
    for (int i = ix - 1; i >= 0; i--) {
        TreeEntry entry = TreeEntryAt(s, i);
        if (entry.depth >= ancestorDepth) {
            continue;
        }
        ancestorDepth = entry.depth;
        if (!entry.IsDisabled()) {
            return i;
        }
    }
    return -1;
}

void TreePerform(TreeState* s, Ctx* cx, TreeAction act) {
    const TreeItem* sel = TreeEntryItem(s, s->selected);
    switch (act) {
        case TreeAction::SelectPrev:
        case TreeAction::SelectNext: {
            // Skip disabled entries, wrapping at the ends. When every entry
            // is disabled the selection stays where it is.
            bool forward = act == TreeAction::SelectNext;
            int count = len(s->entries);
            if (count <= 0) {
                s->selected = -1;
                break;
            }
            int step = forward ? 1 : count - 1;
            int ix = s->selected >= 0 && s->selected < count
                         ? (s->selected + step) % count
                         : (forward ? 0 : count - 1);
            int chosen = -1;
            for (int n = 0; n < count; n++) {
                const TreeItem* it = TreeEntryItem(s, ix);
                if (it && !it->disabled) {
                    chosen = ix;
                    break;
                }
                ix = (ix + step) % count;
            }
            if (chosen < 0) {
                return;
            }
            TreeSelectEntry(s, cx, chosen, forward);
            break;
        }
        case TreeAction::ExtendUp:
        case TreeAction::ExtendDown: {
            bool forward = act == TreeAction::ExtendDown;
            int count = len(s->entries);
            if (s->selected < 0 || s->selected >= count) {
                TreePerform(
                    s, cx,
                    forward ? TreeAction::SelectNext : TreeAction::SelectPrev);
                return;
            }
            int next = -1;
            if (forward) {
                for (int ix = s->selected + 1; ix < count; ix++) {
                    const TreeItem* it = TreeEntryItem(s, ix);
                    if (it && !it->disabled) {
                        next = ix;
                        break;
                    }
                }
            } else {
                for (int ix = s->selected - 1; ix >= 0; ix--) {
                    const TreeItem* it = TreeEntryItem(s, ix);
                    if (it && !it->disabled) {
                        next = ix;
                        break;
                    }
                }
            }
            if (next < 0) {
                return;
            }
            bool changed = s->selection.ExtendTo(next, false, TreeRowsOf(s));
            s->selected = next;
            TreeScrollToItem(
                s, next,
                forward ? ScrollStrategy::Bottom : ScrollStrategy::Top);
            TreeNoteSelection(s, cx, changed);
            break;
        }
        case TreeAction::SelectFirst:
        case TreeAction::SelectLast: {
            bool last = act == TreeAction::SelectLast;
            int count = len(s->entries);
            int chosen = -1;
            if (last) {
                for (int ix = count - 1; ix >= 0; ix--) {
                    const TreeItem* it = TreeEntryItem(s, ix);
                    if (it && !it->disabled) {
                        chosen = ix;
                        break;
                    }
                }
            } else {
                for (int ix = 0; ix < count; ix++) {
                    const TreeItem* it = TreeEntryItem(s, ix);
                    if (it && !it->disabled) {
                        chosen = ix;
                        break;
                    }
                }
            }
            if (chosen < 0) {
                return;
            }
            TreeSelectEntry(s, cx, chosen, last);
            break;
        }
        case TreeAction::SelectAll: {
            bool adds = false;
            SelectionRows rows = TreeRowsOf(s);
            for (int i = 0; i < len(s->entries); i++) {
                const TreeItem* it = TreeEntryItem(s, i);
                if (it && !it->disabled &&
                    !s->selection.IsRowSelected(i, rows)) {
                    adds = true;
                    break;
                }
            }
            bool changed = s->selection.SelectAll(rows) && adds;
            TreeNoteSelection(s, cx, changed);
            if (changed) {
                Notify(cx);
            }
            return;
        }
        case TreeAction::Collapse: {
            if (!sel) {
                return;
            }
            if (TreeCollapses(TreeItemIsFolder(sel), sel->expanded)) {
                TreeToggleExpand(s, cx, s->selected);
                return;
            }
            // A leaf, or a folder that is already closed, moves the selection
            // to its parent instead, as a tree view does.
            int parent = TreeSelectableAncestor(s, s->selected);
            if (parent < 0) {
                return;
            }
            TreeSelectEntry(s, cx, parent, false);
            break;
        }
        case TreeAction::Expand:
            if (sel && TreeExpands(TreeItemIsFolder(sel), sel->expanded)) {
                TreeToggleExpand(s, cx, s->selected);
            }
            return;
        case TreeAction::Confirm:
            if (sel && TreeItemIsFolder(sel)) {
                TreeToggleExpand(s, cx, s->selected);
            }
            return;
        default:
            return;
    }
    Notify(cx);
}

FocusHandle TreeState::FocusHandleOf(App* app) {
    if (!focus.IsValid()) {
        focus = FocusHandleNew(app);
    }
    return focus;
}

void TreeState::OnRowClick(TreeState* self, Ctx* cx, const ClickEvent* ev,
                           int64_t entryIx) {
    // A right click records rightClicked from the press and does not select.
    if (ev && ev->button != MouseButton::Left) {
        return;
    }
    if (ev) {
        TreeClick(self, cx, (int)entryIx, ev->modifiers.Secondary(),
                  ev->modifiers.shift);
    }
}

void TreeState::OnRowMouseDown(TreeState* self, Ctx* cx,
                               const MouseDownEvent* ev, int64_t entryIx) {
    if (ev->button != MouseButton::Right) {
        return;
    }
    const TreeItem* it = TreeEntryItem(self, (int)entryIx);
    if (!it || it->disabled) {
        return;
    }
    self->rightClicked = (int)entryIx;
    Notify(cx);
}

void TreeState::OnMouseDownOut(TreeState* self, Ctx* cx,
                               const MouseDownEvent*) {
    if (self && self->rightClicked >= 0) {
        self->rightClicked = -1;
        Notify(cx);
    }
}

void TreeState::OnScroll(TreeState* self, Ctx* cx, const ScrollEvent* ev) {
    self->scrollY = ev->offsetY;
    Notify(cx);
}

El* Tree::New(Ctx* cx) {
    Arena* a = cx->a;
    return Div(a);
}

// The viewport a tree that fills its box builds with before it has been laid
// out: Rust's tree story and the registered Tree's default.
static const float kTreeDefaultH = 320;

// uniform_list: only the rows a viewport `viewH` tall can show are built,
// and the two spacers stand in for the rest so the scrollbar spans the whole
// tree.
static El* TreeRows(Ctx* cx, Entity<TreeState> state, TreeRowFn row, void* user,
                    float viewH) {
    Arena* a = cx->a;
    TreeState* s = state.Get(cx);
    El* list = Div(a)->FlexCol()->W(kFill);
    if (!s) {
        return list;
    }
    s->viewportH = viewH;
    VirtualRange range =
        VirtualListVisibleRows(len(s->entries), s->rowH, s->scrollY, viewH);
    if (range.first > 0) {
        list->Child(Div(a)->W(kFill)->H((float)range.first * s->rowH));
    }
    Listener click = ListenTo(state, &TreeState::OnRowClick, 0);
    Listener down = ListenTo(state, &TreeState::OnRowMouseDown, 0);
    for (int i = range.first; i < range.end; i++) {
        TreeEntry entry = TreeEntryAt(s, i);
        const TreeItem* it = entry.item;
        if (!it) {
            break;
        }
        El* wrap = TreeItemEl::New(cx, ElementIdInteger(a, (uint64_t)i),
                                   ListenerArg(click, i))
                       // The enclosing tree takes focus on a row press.
                       ->FocusOnPress(false)
                       ->FlexCol()
                       ->W(kFill);
        // The left button selects on a full click (the OnClick above), the
        // way a list row does. The press only records a right click, so a
        // drag that starts on the row leaves the entry alone.
        if (!it->disabled) {
            wrap->OnMouseDown(ListenerArg(down, i));
        }
        bool selected = TreeIsEntrySelected(s, i);
        bool joined = selected && s->multiple;
        TreeEntryState entryState = {
            selected, i == s->rightClicked,
            joined && i > 0 && TreeIsEntrySelected(s, i - 1),
            joined && i + 1 < len(s->entries) && TreeIsEntrySelected(s, i + 1)};
        if (El* built = row(user, cx, i, entry, entryState)) {
            wrap->Child(built);
        }
        list->Child(wrap);
    }
    if (range.end < len(s->entries)) {
        list->Child(Div(a)->W(kFill)->H((float)(len(s->entries) - range.end) *
                                        s->rowH));
    }
    return list;
}

// What TreeRows is built from again when the box comes out another height.
struct TreeRowsRebuild {
    Entity<TreeState> state = {};
    TreeRowFn row = nullptr;
    void* user = nullptr;
};

static bool TreeRowsAt(void* data, Ctx* cx, El* box, float height) {
    auto* r = (TreeRowsRebuild*)data;
    box->first = nullptr;
    box->last = nullptr;
    box->Child(TreeRows(cx, r->state, r->row, r->user, height));
    return true;
}

El* TreeList::New(Ctx* cx, Str id, Entity<TreeState> state, float h,
                  TreeRowFn row, void* user) {
    Arena* a = cx->a;
    TreeState* s = state.Get(cx);
    if (!s || !row) {
        return Div(a)->W(kFill)->H(h > 0 ? h : kFill);
    }
    s->self = state;
    // uniform_list virtualizes at prepaint from the bounds layout gave it.
    // The rows here are built with the height the tree was laid out at last
    // frame (UseLaidOutHeight) -- the caller's height, or 320 for a tree that
    // fills its box, on the first -- and a box that comes out another height
    // builds them again at prepaint (TreeRowsAt). It is also what
    // scroll_to_item measures against.
    float first = h > 0 ? h : kTreeDefaultH;
    LaidOutHeight* laid = UseLaidOutHeight(cx, id, first);
    if (laid) {
        laid->contentBox = true;
    }
    float viewH = laid ? laid->built : first;
    El* list = TreeRows(cx, state, row, user, viewH);

    El* box = Tree::New(cx)
                  // The tree's own name, so its rows are `("row", ix)` rather
                  // than spelling it out again in each of them.
                  ->PathClick(id)
                  ->FlexCol()
                  ->W(kFill)
                  // `size_full()` unless the caller fixed the height.
                  ->H(h > 0 ? h : kFill)
                  ->ClipY()
                  ->ScrollY(s->scrollY)
                  ->ScrollFromPath()
                  ->OnScroll(ListenTo(state, &TreeState::OnScroll));
    box->Child(list);
    // A press outside the tree dismisses the row menu, the way List does.
    // Installed only while a row is outlined, so an idle tree stays quiet.
    if (s->rightClicked >= 0) {
        box->OnMouseDownOut(ListenTo(state, &TreeState::OnMouseDownOut));
    }
    // Rust tracks focus on the same element that declares its key context.
    box->TrackFocus(s->FocusHandleOf(cx->app))
        ->FocusRing(false)
        ->FocusOnPress();
    TreeBindKeys(cx, box, state);
    auto* rebuild = ArenaNew<TreeRowsRebuild>(a);
    if (rebuild) {
        rebuild->state = state;
        rebuild->row = row;
        rebuild->user = user;
    }
    TrackLaidOutHeight(cx, box, laid, rebuild ? &TreeRowsAt : nullptr, rebuild);
    return box;
}

El* TreeItemEl::New(Ctx* cx, Str id, Listener onClick) {
    Arena* a = cx->a;
    El* e = Div(a);
    if (id.s) {
        // The row takes focus on a press, which is what puts the tree's key
        // context on the focused ancestry — a tree with a row selected is one
        // the arrows can walk. Not a tab stop: Tab reaches the tree itself,
        // not each of its hundreds of rows.
        e->PathId(id)
            ->TabStop(false)
            // The selected row is drawn by the tree itself; a ring around the
            // last one pressed is not something Rust's tree shows.
            ->FocusRing(false)
            // tree.rs `focus()` on a row press.
            ->FocusOnPress();
    }
    if (onClick.IsValid()) {
        e->OnClick(onClick);
    }
    return e;
}
void TreeOnAction(TreeState* self, Ctx* cx, const ActionEvent* ev) {
    if (!self) {
        return;
    }
    TreeAction act = TreeActionOf(ev->action);
    if (LayoutIsRtl(cx->app)) {
        if (act == TreeAction::Collapse)
            act = TreeAction::Expand;
        else if (act == TreeAction::Expand)
            act = TreeAction::Collapse;
    }
    if (act == TreeAction::None) {
        const_cast<ActionEvent*>(ev)->propagate = true;
        return;
    }
    TreePerform(self, cx, act);
}

void TreeBindKeys(Ctx* cx, El* root, Entity<TreeState> state) {
    if (!cx || !root || !state.IsValid()) {
        return;
    }
    TreeInitKeys();
    Listener onAction = ListenTo(state, &TreeOnAction);
    root->KeyContext(TreeContext())
        ->OnAction(action::SelectUp(), onAction)
        ->OnAction(action::SelectDown(), onAction)
        ->OnAction(action::SelectLeft(), onAction)
        ->OnAction(action::SelectRight(), onAction)
        ->OnAction(action::SelectFirst(), onAction)
        ->OnAction(action::SelectLast(), onAction)
        ->OnAction(action::Confirm(), onAction)
        ->OnAction(action::ExtendSelectionUp(), onAction)
        ->OnAction(action::ExtendSelectionDown(), onAction)
        ->OnAction(input::SelectAll(), onAction);
}

} // namespace gpui
