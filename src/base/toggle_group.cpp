#include "base/toggle_group.h"
#include "base/layout_direction.h"

namespace gpui {

El* ToggleGroup::New(Ctx* cx, Str id, Axis axis) {
    if (cx->win) cx->win->hasRovingToggles = true;
    El* group =
        Div(cx->a)
            ->Id(id)
            ->Role(AccessibilityRole::Toolbar)
            ->AriaOrientation(axis == Axis::Vertical
                                  ? AccessibilityOrientation::Vertical
                                  : AccessibilityOrientation::Horizontal);
    group->managesToggleFocus = true;
    return group;
}

struct ToggleFocusEntry {
    El* el = nullptr;
    int id = 0;
    bool pressed = false;
    bool disabled = false;
    bool tabStop = false;
};

struct ToggleGroupNavigation {
    Vec<ToggleFocusEntry> entries;
    int tabStop = 0;
    bool vertical = false;

    static void OnKeyDown(ToggleGroupNavigation* self, Ctx* cx,
                          const KeyEvent* event);
};

static bool ToggleCanBeStop(const ToggleFocusEntry& entry) {
    return entry.tabStop && !entry.disabled;
}

// The enabled item this step reaches, wrapping at either end. Step is
// 0 next, 1 previous, 2 first, 3 last.
static int ToggleStepTarget(int step, int current, int count,
                            const Vec<ToggleFocusEntry>& entries) {
    if (count <= 0) return -1;
    if (step == 2) {
        for (int i = 0; i < count; i++) {
            if (!entries[i].disabled) return i;
        }
        return -1;
    }
    if (step == 3) {
        for (int i = count - 1; i >= 0; i--) {
            if (!entries[i].disabled) return i;
        }
        return -1;
    }
    int direction = step == 0 ? 1 : -1;
    int index = current;
    for (int i = 0; i < count; i++) {
        index = (index + direction + count) % count;
        if (!entries[index].disabled) return index;
    }
    return -1;
}

void ToggleGroupNavigation::OnKeyDown(ToggleGroupNavigation* self, Ctx* cx,
                                      const KeyEvent* event) {
    Window* win = cx->win;
    if (!event || !win || win->defaultPrevented || event->shift ||
        event->ctrl || event->alt || event->platform || event->function) {
        return;
    }
    int previous = self->vertical ? KeyUp : KeyLeft;
    int next = self->vertical ? KeyDown : KeyRight;
    if (!self->vertical && LayoutIsRtl(cx->app)) {
        int swap = previous;
        previous = next;
        next = swap;
    }
    int step = -1;
    if (event->vk == next) step = 0;
    if (event->vk == previous) step = 1;
    if (event->vk == KeyHome) step = 2;
    if (event->vk == KeyEnd) step = 3;
    if (step < 0) return;

    int count = len(self->entries);
    int current = 0;
    while (current < count && self->entries[current].id != win->focusId) {
        current++;
    }
    if (current == count) return;
    int target = ToggleStepTarget(step, current, count, self->entries);
    if (target < 0) return;

    const int id = self->entries[target].id;
    // The next Tab can arrive before another frame is drawn. A toggle that
    // opted out of the stop can take focus, and the stop stays where it was.
    if (self->tabStop && ToggleCanBeStop(self->entries[target])) {
        for (FocusRect& focus : win->focusEls) {
            if (focus.id == self->tabStop) focus.tabStop = false;
            if (focus.id == id) focus.tabStop = true;
        }
        self->tabStop = id;
    }
    const_cast<KeyEvent*>(event)->propagate = false;
    WindowPreventDefault(cx);
    FocusHandleFocus(win, FocusHandle{id});
}

// The focused toggle while the group has focus, otherwise the first pressed
// one, otherwise the first that can be the stop.
static int ToggleTabStop(const Vec<ToggleFocusEntry>& entries, int focused) {
    if (focused >= 0 && ToggleCanBeStop(entries[focused])) return focused;
    for (int i = 0; i < len(entries); i++) {
        if (entries[i].pressed && ToggleCanBeStop(entries[i])) return i;
    }
    for (int i = 0; i < len(entries); i++) {
        if (ToggleCanBeStop(entries[i])) return i;
    }
    return -1;
}

static void CollectToggleEntries(Window* win, El* group,
                                 ToggleGroupNavigation* state, int* focused) {
    for (El* child = group->first; child; child = child->next) {
        // A nested group or a toolbar owns the toggles under it.
        if (child->managesToggleFocus || child->isToolbar) continue;
        if (child->isToggle) {
            const int id = child->style.focusId;
            if (id) {
                ToggleFocusEntry entry;
                entry.el = child;
                entry.id = id;
                entry.pressed = child->accessibility
                                    .toggled == AccessibilityToggled::True;
                entry.disabled = child->accessibility.disabled;
                entry.tabStop = child->style.tabStop;
                // The group decides the stop. A toggle's own tab index does
                // not apply inside it.
                child->TabIndex(0)->TabStop(false);
                if (win->focusId == id) *focused = len(state->entries);
                VecAppend(state->entries, entry);
            }
        }
        CollectToggleEntries(win, child, state, focused);
    }
}

static void PrepareToggleGroups(Window* win, El* root, bool inToolbar) {
    if (!root) return;
    if (root->isToolbar) inToolbar = true;
    if (root->managesToggleFocus && !inToolbar) {
        Ctx cx = {win->app, win, win->frameArena, win->root};
        auto navigation = KeyedEntity<ToggleGroupNavigation>(
            &cx, KeyedKey(root->pathId,
                          HashClickId(StrL("gpui::ToggleGroupNavigation"))));
        if (auto* state = navigation.Get(&cx)) {
            VecClear(state->entries);
            state->vertical = root->accessibility.orientation ==
                              AccessibilityOrientation::Vertical;
            int focused = -1;
            CollectToggleEntries(win, root, state, &focused);
            int stop = ToggleTabStop(state->entries, focused);
            state->tabStop = stop >= 0 ? state->entries[stop].id : 0;
            if (stop >= 0 && state->entries[stop].el) {
                state->entries[stop].el->TabStop(true);
            }
            // Focus that moves draws again before the next key, so only a
            // group that has it needs to listen.
            if (focused >= 0) {
                root->OnKeyDown(
                    ListenTo(navigation, &ToggleGroupNavigation::OnKeyDown));
            }
        }
    }
    for (El* child = root->first; child; child = child->next) {
        PrepareToggleGroups(win, child, inToolbar);
    }
}

void ToggleGroupsPrepareFocus(Window* win, El* root) {
    PrepareToggleGroups(win, root, false);
}
} // namespace gpui
