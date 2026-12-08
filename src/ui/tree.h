#ifndef GPUI_SRC_UI_TREE_H_
#define GPUI_SRC_UI_TREE_H_
/* Themed tree — crates/ui/src/tree.rs

   crates/ui's Tree is the base tree with the gallery's row: an indent per
   depth, a chevron for a folder, an icon and a label. The rows come from a
   TreeState and only the visible ones are built, which is what makes it a
   virtualized tree rather than a list of every node. */

#include "ui/sizing.h"

namespace gpui {

namespace component {

struct PopupMenu;
struct ContextMenuState;

// Tree::context_menu's builder: handed the row's index and entry and a
// fresh menu, it answers the menu to show for that entry. Use cx for the
// caller's listeners and menu->cx to build submenus. Menu ids are scoped to
// the tree and entry, so the same submenu id can be used on each row.
using TreeContextMenuFn = PopupMenu* (*)(void* user, Ctx* cx, int ix,
                                         const TreeEntry& entry,
                                         PopupMenu* menu);

struct Tree {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str id = {};
    Entity<TreeState> state = {};
    // A fixed height; 0 fills the box the tree is given (TreeList::New).
    float h = 0;
    // Whether a row shows a file / folder icon beside its chevron.
    bool icons = true;
    // None defers to ScrollBounce::EnabledByDefault. 0 off, 1 on.
    int scrollBounce = -1;
    TreeContextMenuFn contextMenu = nullptr;
    void* contextMenuUser = nullptr;
    Entity<ContextMenuState> selectedMenu = {};
    Str selectedMenuItem = {};

    static Tree* New(Ctx* cx, Str id, Entity<TreeState> state);
    Tree* H(float v);
    Tree* Icons(bool v);
    // Bounce at the vertical boundaries. On by default on iOS, Android and
    // macOS, off elsewhere.
    Tree* ScrollBounce(bool v);
    Tree* ContextMenu(TreeContextMenuFn fn, void* user = nullptr);
    El* IntoEl();
};

} // namespace component
} // namespace gpui
#endif // GPUI_SRC_UI_TREE_H_
