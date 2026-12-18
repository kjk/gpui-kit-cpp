#include "ui/tree.h"
#include "base/list_settings.h"
#include "base/scroll_bounce.h"
#include "ui/menu.h"

namespace gpui {

namespace component {

Tree* Tree::New(Ctx* cx, Str id, Entity<TreeState> state) {
    Arena* a = cx->a;
    Tree* t = ArenaNew<Tree>(a);
    t->a = a;
    t->cx = cx;
    t->id = id;
    t->state = state;
    return t;
}
Tree* Tree::H(float v) {
    h = v;
    return this;
}
Tree* Tree::ScrollBounce(bool v) {
    scrollBounce = v ? 1 : 0;
    return this;
}
Tree* Tree::Icons(bool v) {
    icons = v;
    return this;
}
Tree* Tree::ContextMenu(TreeContextMenuFn fn, void* user) {
    contextMenu = fn;
    contextMenuUser = user;
    return this;
}

struct TreeMenuTarget {
    Entity<TreeState> tree;
    Str entryId;
    int row;
};

static bool CanOpenTreeMenu(Ctx* cx, void* data, Entity<PopupMenuState>) {
    const auto* target = (const TreeMenuTarget*)data;
    TreeEntry entry = TreeEntryAt(target->tree.Get(cx), target->row);
    return entry.item && !entry.IsDisabled() &&
           StrEq(entry.item->id, target->entryId);
}

// The themed row — crates/ui/src/tree.rs. tree_story.rs's row is an icon and
// a label and nothing else: File for a leaf, FolderOpen for an open folder
// and Folder for a shut one.
static El* TreeRow(void* user, Ctx* cx, int ix, const TreeEntry& entry,
                   TreeEntryState entryState) {
    Tree* self = (Tree*)user;
    const Theme& th = ThemeNow(cx->app);
    TreeState* s = self->state.Get(cx);
    const TreeItem* it = entry.item;
    if (!it) {
        return nullptr;
    }
    Arena* a = cx->a;
    El* row = Div(a)
                  ->FlexRow()
                  ->W(kFill)
                  ->H(s->rowH)
                  // ListItem is px_3, and the story's row adds
                  // `pl(px(16.) * entry.depth() + px(12.))` on top of it,
                  // which is the whole of the indent: there is no spacer
                  // child and no chevron column.
                  ->PadR(Rems(cx, 0.75f))
                  ->PadL(12 + (float)it->depth * 16)
                  ->Gap(Rems(cx, 0.5f))
                  ->ItemsCenter()
                  ->Radius(th.radius);
    if (entryState.IsSelected() &&
        (entryState.IsPreviousSelected() || entryState.IsNextSelected())) {
        float r = th.radius;
        bool prev = entryState.IsPreviousSelected();
        bool next = entryState.IsNextSelected();
        row->Corners(prev ? 0.f : r, prev ? 0.f : r, next ? 0.f : r,
                     next ? 0.f : r);
    }
    // The story's row is a ListItem: no hover background while it is
    // selected or right-clicked, the selection filled, and a right-clicked
    // row outlined in `selection` over whatever fill it has (upstream #3155).
    bool active = entryState.IsSelected() || entryState.IsRightClicked();
    if (!it->disabled && !active) {
        row->HoverBg(th.tokens.listHover);
    }
    if (entryState.IsSelected()) {
        row->Bg(th.tokens.accent);
    }
    if (!it->disabled && entryState.IsRightClicked()) {
        row->Child(ListActiveOverlay(a, th.selection, th.radius));
    }
    if (self->icons) {
        IconName ic = !TreeItemIsFolder(it) ? IconName::File
                      : it->expanded        ? IconName::FolderOpen
                                            : IconName::Folder;
        row->Child(IconEl(a, ic, Rems(cx, 1.f))
                       ->Fg(it->disabled ? th.mutedFg : th.foreground));
    }
    // ListItem is text_base, not text_sm.
    row->Child(TextEl(a, it->label)
                   ->Font(16)
                   ->Fg(it->disabled ? th.mutedFg : th.foreground));
    // div().child(item).context_menu(..): the builder sees the row's entry,
    // and a disabled row has no menu.
    if (self->contextMenu && !it->disabled) {
        Str entryId = StrDup(a, it->id);
        IdScope treeScope(cx, self->id);
        IdScope entryScope(cx, entryId);
        PopupMenu* menu = PopupMenu::New(cx, StrL("row-menu"));
        menu = self->contextMenu(self->contextMenuUser, cx, ix, entry, menu);
        if (menu) {
            auto* contextMenu =
                ContextMenuExt::Wrap(cx, StrL("context-menu"), row, menu);
            if (auto* context = contextMenu->state.Get(cx)) {
                context->canOpen = nullptr;
                context->openData = nullptr;
                if (len(menu->items)) {
                    context->canOpen = &CanOpenTreeMenu;
                    context->openData = ArenaNew<TreeMenuTarget>(
                        a, TreeMenuTarget{self->state, entryId, ix});
                }
            }
            if (entryState.IsSelected()) {
                self->selectedMenu = contextMenu->state;
                self->selectedMenuItem = entryId;
            }
            return contextMenu->IntoEl();
        }
    }
    return row;
}

static void TreeShowContextMenu(TreeState* state, Ctx* cx,
                                const ActionEvent* ev, int64_t frame) {
    const auto* tree = reinterpret_cast<const Tree*>((intptr_t)frame);
    TreeEntry entry = TreeEntryAt(state, state->selected);
    // Focus lives on the tree, not on its rows. Delegate to the selected
    // row's trigger from this rendering, if that entry is still selected.
    if (!entry.item || entry.IsDisabled() ||
        !StrEq(entry.item->id, tree->selectedMenuItem) ||
        !ContextMenuOpenFromKeyboard(cx, tree->selectedMenu)) {
        const_cast<ActionEvent*>(ev)->propagate = true;
    }
}

El* Tree::IntoEl() {
    TreeState* s = state.Get(cx);
    if (!s) {
        return Div(a)->W(kFill)->H(h > 0 ? h : kFill);
    }
    El* list = TreeList::New(cx, id, state, h, &TreeRow, this);
    if (contextMenu) {
        list->OnAction(menu::ShowContextMenu(),
                       ListenTo(state, &TreeShowContextMenu, (intptr_t)this));
    }
    s->contentH = (float)len(s->entries) * s->rowH;
    s->bounce.offset = &s->scrollY;
    s->bounce.viewport = &s->viewportH;
    s->bounce.content = &s->contentH;
    gpui::ScrollBounce* bounce =
        gpui::ScrollBounce::New(cx, StrL("tree-scroll-bounce"),
                                PositiveScrollHandle(&s->bounce), list)
            ->Measure(&s->bounce)
            ->OnScroll(ListenTo(state, &TreeState::OnScroll));
    if (scrollBounce >= 0) bounce->Enabled(scrollBounce == 1);
    return bounce->IntoEl();
}

} // namespace component
} // namespace gpui
