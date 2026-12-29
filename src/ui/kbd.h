#ifndef GPUI_UI_KBD_H_
#define GPUI_UI_KBD_H_
/* Themed kbd — crates/ui/src/kbd.rs */

#include "gpui/keymap.h"
#include "ui/sizing.h"

namespace gpui {

namespace component {

// gpui::Keystroke: the modifiers a binding holds down and the key it ends on.
// `key` is the name GPUI uses — "c", "enter", "left", "pagedown" — lowercase,
// which is what `Kbd::format` matches on.
struct Keystroke {
    bool ctrl = false;
    bool alt = false;
    bool shift = false;
    // The platform key: Command on macOS, Windows everywhere else.
    bool platform = false;
    // The fn key. It leads the formatted chord: "fn" on macOS, "Fn" elsewhere.
    bool function = false;
    Str key = {};
};
bool operator==(const Keystroke& a, const Keystroke& b);
inline bool operator!=(const Keystroke& a, const Keystroke& b) {
    return !(a == b);
}

// The keystrokes of one binding: more than one for a sequence, such as
// "ctrl-k v", and none for an action with no binding.
struct BoundKeystrokes {
    Keystroke strokes[kMaxStrokes] = {};
    int n = 0;
};
bool operator==(const BoundKeystrokes& a, const BoundKeystrokes& b);

// Kbd::format: how the platform spells a keystroke. macOS runs the modifiers
// together in ⌃⌥⇧⌘ order and uses its glyphs for the named keys; everything
// else spells them out and joins with "+", in Ctrl+Alt+Shift+Win order. A key
// with no name of its own is capitalised.
//
// Writes into `out` and answers how many bytes it wrote, not counting the
// terminator — which is always written when there is room for it.
int KbdFormat(Keystroke stroke, char* out, int cap);
// The same spelling for an explicit operating system. `apple` is macOS
// and iOS: glyphs, no "+" between the parts. KbdFormat asks the runtime.
int KbdFormatFor(Keystroke stroke, bool apple, char* out, int cap);
// The same, into the frame arena.
Str KbdFormatStr(Ctx* cx, Keystroke stroke);
// Every keystroke of a binding, separated by a space: the first one of a
// sequence alone only starts it, so it would name the wrong shortcut.
Str KbdFormatStr(Ctx* cx, const BoundKeystrokes& keys);
Str KbdFormatStrFor(Arena* a, const BoundKeystrokes& keys, bool apple);

// gpui `Keystroke::parse`: `[secondary-][ctrl-][alt-][shift-][cmd-][fn-]key`,
// modifiers in any case and any order, the key lowercased (a lone capital
// letter is shift plus the letter), and a spec of only modifiers naming the
// first of them as its key. The key is copied into `a`. False for a spec
// gpui refuses, with `KeystrokeParseErrorTemp` the message it gives. A
// `->key_char` suffix is read and dropped; `fn` is kept on `function`.
bool KeystrokeParse(Arena* a, Str source, Keystroke* out);
TempStr KeystrokeParseErrorTemp(Str source);
// gpui `Keystroke::unparse`: `fn-` `ctrl-` `alt-` `win-`/`super-`/`cmd-`
// `shift-` then the key. Writes into `out` and answers the length.
int KeystrokeUnparse(Keystroke stroke, char* out, int cap);

// Kbd::binding_for_action / binding_for_action_in. What is bound to
// `action`, as keystrokes this platform can spell — so a menu row and a
// tooltip show what is actually bound rather than what a caller remembered to
// type. False when nothing is bound to it.
//
// `context` is a key context spelling — "Input", "PopupMenu" — or null to ask
// only about the bindings that named no context.
bool KeystrokesForAction(uint32_t action, const char* context,
                         BoundKeystrokes* out);
// The same lookup against the key-context path registered for an arbitrary
// focus handle in the previous frame. The handle need not itself be focused.
bool KeystrokesForActionAtFocus(Ctx* cx, uint32_t action, FocusHandle focus,
                                BoundKeystrokes* out);

struct Kbd {
    Arena* a = nullptr;
    Ctx* cx = nullptr;
    Str stroke = {};
    bool appearance = true;
    bool outline = false;

    static Kbd* New(Ctx* cx, Str stroke);
    // The keystroke, spelled the way this platform spells it.
    static Kbd* New(Ctx* cx, Keystroke stroke);
    // A literal key hint, such as a range or a choice of keys.
    static Kbd* Label(Ctx* cx, Str label);
    // The keystrokes bound to `action`, or null when nothing is — which is what
    // a menu row with no shortcut shows.
    static Kbd* ForAction(Ctx* cx, uint32_t action,
                          const char* context = nullptr);
    static Kbd* ForActionAtFocus(Ctx* cx, uint32_t action, FocusHandle focus);
    Kbd* Appearance(bool v);
    Kbd* Outline();
    El* IntoEl();
};

} // namespace component
} // namespace gpui
#endif // GPUI_UI_KBD_H_
