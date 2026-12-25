#ifndef GPUI_UI_INSPECTOR_H_
#define GPUI_UI_INSPECTOR_H_
/* Themed inspector — crates/ui/src/inspector.rs

   GPUI's inspector picks an element out of the window and shows what it is,
   and then lets you edit its style live. Rust offers two editors over the
   same `StyleRefinement`, one spelling it as Rust source and one as JSON, both
   with LSP completions; there is no reflection table here and no language
   server, so what is ported is the JSON half over a subset written out by
   hand — `StyleField` in gpui.h — with the same shape around it: the editor,
   the parse error under it, and Reset. What is not ported is the Rust-source
   editor and the `#[track_caller]` source location Rust leads the panel
   with. */

#include "ui/sizing.h"

namespace gpui {

namespace component {

// The width Rust's inspector docks at.
const float kInspectorWidth = 320;

// The style of a picked element as the editor shows it, and the parse back.
// Only the fields `StyleField` names are written; `fields` says which of them
// the text actually named, so an override leaves the rest of the element's
// own style alone.
Str StyleToJson(Arena* a, const Style& style);
bool StyleFromJson(Arena* a, Str text, Style* style, uint32_t* fields,
                   Str* error);

// One line of a node's details beside its role, name and focus.
enum class AccessibilityDetailKind : uint8_t {
    Description,
    Value,
    Placeholder,
    Expanded,
    Selected,
    Toggled,
    Actions
};

struct AccessibilityDetail {
    AccessibilityDetailKind kind = AccessibilityDetailKind::Description;
    // What Expanded and Selected say; the others say `text`.
    bool on = false;
    Str text = {};
};

// What assistive technology is told about one element. Rust reads the debug
// accessibility tree as JSON; the window's own nodes say the same, except for
// a keyboard shortcut, which they do not carry. The text belongs to the arena
// the snapshot was read into.
struct InspectorAccessibilityNode {
    // The window's id for the node, which it keeps from frame to frame.
    uint32_t accesskitId = 0;
    int depth = 0;
    AccessibilityRole role = AccessibilityRole::None;
    Str label = {};
    bool focusable = false;
    bool focused = false;
    bool activeDescendant = false;
    bool picked = false;
    // Its place among the focusable nodes in tree order, from 1; 0 for a node
    // that takes no focus.
    int focusOrder = 0;
    ArenaVec<AccessibilityDetail> details;
    Str elementId = {};

    // A node assistive technology can only announce by its role.
    bool IsUnlabeledControl() const;
    bool IsFocusedOrActive() const { return focused || activeDescendant; }
    El* DetailsList(Ctx* cx) const;
};

// The window's accessibility tree as the panel lists it: preorder, without
// the panel's own nodes.
struct AccessibilitySnapshot {
    ArenaVec<InspectorAccessibilityNode> nodes;
    // 0 for none. The focused one is the active descendant when there is one.
    uint32_t pickedAccesskitId = 0;
    uint32_t focusedAccesskitId = 0;
    int focusableCount = 0;
    int unlabeledCount = 0;

    // `focusId` is the window's focused handle and `pickedPath` the picked
    // element's InspectorPick::accessibilityPath; 0 for neither.
    static AccessibilitySnapshot Read(Arena* a,
                                      const Vec<AccessibilityNode>& nodes,
                                      int focusId, uint32_t pickedPath);
    bool Equals(const AccessibilitySnapshot& other) const;
    const InspectorAccessibilityNode* NodeByAccesskitId(uint32_t id) const;
    const InspectorAccessibilityNode* PickedNode() const;
    const InspectorAccessibilityNode* FocusedNode() const;
};

// The state behind the Accessibility tab: a keyed entity beside the panel,
// which also owns the last snapshot.
struct AccessibilityInspector {
    bool showAccessibility = false;
    bool showFocusableOnly = false;
    // The picked element the selection and the snapshot belong to.
    bool hasPick = false;
    int pickId = 0;
    uint32_t pickPath = 0;
    Bounds pickBounds = {};
    // The row selected in the tree, 0 for none.
    uint32_t selectedAccesskitId = 0;
    bool hasSnapshot = false;
    AccessibilitySnapshot snapshot;
    // The snapshot's text lives in the first; the next one is read into the
    // other and the two swap when it differs.
    Arena* arenas[2] = {};
    // ScrollHandles of the details and of the tree.
    float detailsScrollY = 0;
    float treeScrollY = 0;

    ~AccessibilityInspector();

    void SyncPicked(const InspectorState* st);
    // Reads the window's tree again; false when nothing changed.
    bool ReadSnapshot(const Window* win);
    const InspectorAccessibilityNode* InspectedNode(
        const AccessibilitySnapshot& snapshot) const;
    El* RenderNodeRow(const InspectorAccessibilityNode& node, bool isSelected,
                      Ctx* cx);
    El* RenderAccessibility(Ctx* cx);

    static void OnTab(AccessibilityInspector* self, Ctx* cx, const ClickEvent*,
                      int64_t ix);
    static void OnMode(AccessibilityInspector* self, Ctx* cx, const ClickEvent*,
                       int64_t ix);
    static void OnNode(AccessibilityInspector* self, Ctx* cx, const ClickEvent*,
                       int64_t id);
    static void OnDetailsScroll(AccessibilityInspector* self, Ctx* cx,
                                const ScrollEvent* ev);
    static void OnTreeScroll(AccessibilityInspector* self, Ctx* cx,
                             const ScrollEvent* ev);
    static void OnNextFrame(AccessibilityInspector* self, Ctx* cx, const void*);
};

// The inspected element's persistent editor view. Rust owns one DivInspector
// entity beside the outer Inspector panel; the C++ panel obtains this state as
// a keyed entity, so its input, initial style and parse error survive frame
// arenas in the same way. The JSON editor is the complete dependency-free
// editing path. Rust's second editor is source reflection plus an LSP
// completion provider, covered by the repository's standing LSP exclusion.
struct DivInspector {
    int inspectorId = 0;
    Style initialStyle = {};
    Str applied = {};
    Str error = {};
    InputState jsonInput;

    ~DivInspector();

    void UpdateInspectedElement(const InspectorPick& pick, Ctx* cx);
    bool EditJson(Str code, Ctx* cx);
    void Reset(Ctx* cx);
    El* Render(const InspectorPick& pick, Ctx* cx);

    static void OnReset(DivInspector* self, Ctx* cx, const ClickEvent*);
    static void OnFocus(DivInspector* self, Ctx* cx, const ClickEvent*);
};

struct Inspector {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    float width = kInspectorWidth;

    static Inspector* New(Ctx* cx);
    Inspector* W(float v);
    // Null when the inspector is off, so a caller can hand the answer
    // straight to Child().
    El* IntoEl();
};

} // namespace component
} // namespace gpui
#endif // GPUI_UI_INSPECTOR_H_
