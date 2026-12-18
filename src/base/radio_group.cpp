#include "base/radio_group.h"
#include "base/layout_direction.h"

namespace gpui {

El* RadioGroup::New(Ctx* cx, Str id, Axis axis) {
    if (cx->win) cx->win->hasRovingRadios = true;
    El* group =
        Div(cx->a)
            ->Id(id)
            ->Role(AccessibilityRole::RadioGroup)
            ->AriaOrientation(axis == Axis::Vertical
                                  ? AccessibilityOrientation::Vertical
                                  : AccessibilityOrientation::Horizontal);
    group->managesRadioFocus = true;
    return group;
}

struct RadioFocusEntry {
    int id;
    bool disabled;
    Listener onChange;
};

struct RadioGroupNavigation {
    Vec<RadioFocusEntry> entries;
    int tabStop = 0;

    static void OnKeyDown(RadioGroupNavigation* self, Ctx* cx,
                          const KeyEvent* event);
};

void RadioGroupNavigation::OnKeyDown(RadioGroupNavigation* self, Ctx* cx,
                                     const KeyEvent* event) {
    Window* win = cx->win;
    if (!event || !win || win->defaultPrevented || event->shift ||
        event->ctrl || event->alt || event->platform || event->function) {
        return;
    }
    int previous = KeyLeft;
    int next = KeyRight;
    if (LayoutIsRtl(cx->app)) std::swap(previous, next);
    int direction = 0;
    if (event->vk == KeyUp || event->vk == previous) direction = -1;
    if (event->vk == KeyDown || event->vk == next) direction = 1;
    if (!direction) return;

    int count = len(self->entries);
    int index = 0;
    while (index < count && self->entries[index].id != win->focusId) {
        ++index;
    }
    if (index == count) return;
    for (int i = 0; i < count; ++i) {
        index = (index + direction + count) % count;
        const RadioFocusEntry target = self->entries[index];
        if (target.disabled) continue;

        // The next Tab can arrive before another frame is drawn.
        for (FocusRect& focus : win->focusEls) {
            if (focus.id == self->tabStop) focus.tabStop = false;
            if (focus.id == target.id) focus.tabStop = true;
        }
        self->tabStop = target.id;
        const_cast<KeyEvent*>(event)->propagate = false;
        WindowPreventDefault(cx);
        FocusHandleFocus(win, FocusHandle{target.id});
        if (target.onChange.IsValid()) {
            // Upstream uses a default KeyboardClickEvent for arrow selection.
            ClickEvent click;
            click.keyboard = true;
            click.keyboardKey = KeyReturn;
            ListenerCall(cx->app, win, target.onChange, &click);
        }
        return;
    }
}

struct RadioStopCandidates {
    El* focused = nullptr;
    El* checked = nullptr;
    El* first = nullptr;
};

static void CollectRadioCandidates(Window* win, El* group,
                                   RadioGroupNavigation* state,
                                   RadioStopCandidates* stops, bool* sized) {
    for (El* child = group->first; child; child = child->next) {
        if (child->managesRadioFocus) continue;
        const int id = child->style.focusId;
        if (child->isRadioControl && id) {
            // The declared total belongs to the group. It may be showing
            // only part of the set, so the total is the one the radio
            // named. Position stays on the radio. The value is the
            // platform's 1-based position; AccessKit stores it 0-based.
            if (child->accessibility.hasSizeOfSet) {
                if (sized && !*sized) {
                    group->AriaSizeOfSet(child->accessibility.sizeOfSet);
                    *sized = true;
                }
                child->accessibility.hasSizeOfSet = false;
                child->accessibility.sizeOfSet = 0;
            }
            const bool disabled = child->accessibility.disabled;
            const bool checked = child->accessibility.selected;
            child->TabIndex(0)->TabStop(false);
            VecAppend(state->entries,
                      RadioFocusEntry{id, disabled,
                                      checked ? Listener{} : child->listener});
            if (!disabled) {
                if (win->focusId == id) stops->focused = child;
                if (checked && !stops->checked) stops->checked = child;
                if (!stops->first) stops->first = child;
            }
        }
        CollectRadioCandidates(win, child, state, stops, sized);
    }
}

void RadiosPrepareFocus(Window* win, El* root) {
    if (!root) return;
    if (root->managesRadioFocus) {
        Ctx cx = {win->app, win, win->frameArena, win->root};
        auto navigation = KeyedEntity<RadioGroupNavigation>(
            &cx, KeyedKey(root->pathId,
                          HashClickId(StrL("gpui::RadioGroupNavigation"))));
        if (auto* state = navigation.Get(&cx)) {
            VecClear(state->entries);
            RadioStopCandidates stops;
            bool sized = false;
            CollectRadioCandidates(win, root, state, &stops, &sized);
            El* stop = stops.focused   ? stops.focused
                       : stops.checked ? stops.checked
                                       : stops.first;
            state->tabStop = stop ? stop->style.focusId : 0;
            if (stop) {
                stop->TabStop(true);
                root->OnKeyDown(
                    ListenTo(navigation, &RadioGroupNavigation::OnKeyDown));
            }
        }
    }
    for (El* child = root->first; child; child = child->next) {
        RadiosPrepareFocus(win, child);
    }
}
} // namespace gpui
