#ifndef GPUI_SRC_UI_SHORTCUT_INPUT_H_
#define GPUI_SRC_UI_SHORTCUT_INPUT_H_
/* Themed shortcut input — crates/ui/src/shortcut_input.rs */

#include "ui/kbd.h"

namespace gpui {

namespace component {

// ShortcutInputEvent::Change(Option<Keystroke>). hasValue false is None.
struct ShortcutInputEvent {
    bool hasValue = false;
    Keystroke value = {};
};

// State of a ShortcutInput: the shortcut it holds and its focus.
struct ShortcutInputState {
    FocusHandle focus = {};
    bool hasValue = false;
    Keystroke value = {};
    // The last key taken, until it is released.
    bool hasHeld = false;
    Keystroke heldKey = {};
    Modifiers heldModifiers = {};
    bool modifierReleased = false;
    Entity<ShortcutInputState> self = {};
    App* app = nullptr;
    Window* win = nullptr;
    Listener interceptor = {};
    Subscription blur = {};

    static Entity<ShortcutInputState> New(App* app, Window* win);
    // Set the initial shortcut. The character a key types is no part of it.
    void DefaultValue(Keystroke stroke);
    void DefaultValue(Str spec);
    const Keystroke* Value() const;
    // Set the shortcut, or clear it with a null stroke, without emitting.
    void SetValue(const Keystroke* stroke, Ctx* cx);
    void SetValue(Str spec, Ctx* cx);

    static void OnKeystroke(ShortcutInputState* self, Ctx* cx,
                            const KeystrokeEvent* ev);
    static void OnBlur(ShortcutInputState* self, Ctx* cx,
                       const FocusHandle* lost);
    static void OnKeyUp(ShortcutInputState* self, Ctx* cx, const KeyEvent* ev);
    static void OnModifiersChanged(ShortcutInputState* self, Ctx* cx,
                                   const ModifiersChangedEvent* ev);
    static void OnMouseDownOut(ShortcutInputState* self, Ctx* cx,
                               const MouseDownEvent* ev);
    static void OnAccessibilityClick(ShortcutInputState* self, Ctx* cx,
                                     const ClickEvent* ev);
    static void OnDeferredBlur(ShortcutInputState* self, Ctx* cx,
                               const TickEvent* ev);

    ~ShortcutInputState();
};

// An input that records a keyboard shortcut: while it is focused, the next
// key pressed with its modifiers becomes its value.
struct ShortcutInput {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Entity<ShortcutInputState> state = {};
    UiSize size = UiSize::Medium;
    bool disabled = false;
    Str placeholder = {};
    Str accessibilityLabel = {};
    float width = kFill;
    bool hasWidth = false;

    static ShortcutInput* New(Ctx* cx, Entity<ShortcutInputState> state);
    ShortcutInput* Placeholder(Str text);
    ShortcutInput* AccessibilityLabel(Str label);
    ShortcutInput* Disabled(bool v);
    ShortcutInput* WithSize(UiSize s);
    ShortcutInput* W(float px);
    El* IntoEl();
};

} // namespace component

template <>
struct EventEmitter<component::ShortcutInputState,
                    component::ShortcutInputEvent> {};

} // namespace gpui
#endif // GPUI_SRC_UI_SHORTCUT_INPUT_H_
