/* Ported from crates/ui/src/kbd.rs.
 *
 * `Kbd::format` is the platform's spelling of a keystroke: the modifiers in
 * the order that platform lists them, joined the way it joins them, then the
 * key — named where it has a name, capitalised where it does not. The pinned
 * Rust test has separate macOS and non-macOS answers; keep both here. */

#include "Test.h"

using namespace gpui::component;

enum ExpectedKbd {
    ExpectedCtrlP,
    ExpectedAllModifiers,
    ExpectedShiftPlatformT,
    ExpectedEscape,
    ExpectedBackspace,
    ExpectedLeft,
    ExpectedEnter,
    ExpectedShortBuffer,
};

#if GPUI_OS_MAC || GPUI_OS_IOS
static const char* const kExpected[] = {
    "⌃P", "⌃⌥⇧⌘P", "⇧⌘T", "⎋", "⌫", "←", "⏎", "⌃",
};
static const int kShortBufferCap = 4;
#else
static const char* const kExpected[] = {
    "Ctrl+P",      "Ctrl+Alt+Shift+Win+P",
    "Shift+Win+T", "Esc",
    "Backspace",   "Left",
    "Enter",       "Ctrl+",
};
static const int kShortBufferCap = 6;
#endif

static TempStr KbdFmtTemp(Keystroke k, int cap = 64) {
    TempStr buf = AllocStrTemp(cap - 1);
    buf.len = KbdFormat(k, buf.s, cap);
    return buf;
}

static TempStr KbdFmtForTemp(Keystroke k, bool apple) {
    TempStr buf = AllocStrTemp(63);
    buf.len = KbdFormatFor(k, apple, buf.s, 64);
    return buf;
}

// format_for_os: the same binary spells a chord for the OS it is given.
// iOS uses the Apple glyphs, the same as macOS.
static void FormatFollowsTheOperatingSystemItIsGiven() {
    Keystroke k;
    k.key = StrL("p");
    k.ctrl = true;
    utassert(base::StrEq(KbdFmtForTemp(k, true), StrL("\u2303P")));
    utassert(base::StrEq(KbdFmtForTemp(k, false), StrL("Ctrl+P")));
    utassert(base::StrEq(KbdFmtTemp(k), base::PlatKbdApple() ? StrL("\u2303P")
                                                             : StrL("Ctrl+P")));
}

// kbd.rs forward_delete_has_its_own_keycap.
static void ForwardDeleteHasItsOwnKeycap() {
    Keystroke k;
    k.key = StrL("delete");
    utassert(base::StrEq(KbdFmtForTemp(k, true), StrL("\u2326")));
    utassert(base::StrEq(KbdFmtForTemp(k, false), StrL("Delete")));
    k.shift = true;
    utassert(base::StrEq(KbdFmtForTemp(k, true), StrL("\u21e7\u2326")));
    k.shift = false;
    k.key = StrL("backspace");
    utassert(base::StrEq(KbdFmtForTemp(k, true), StrL("\u232b")));
}

static void TheModifiersComeFirstInPlatformOrder() {
    Keystroke k;
    k.key = StrL("p");
    k.ctrl = true;
    utassert(base::StrEq(KbdFmtTemp(k), kExpected[ExpectedCtrlP]));

    k = Keystroke{};
    k.key = StrL("p");
    k.ctrl = true;
    k.alt = true;
    k.shift = true;
    k.platform = true;
    // Ctrl, then Alt, then Shift, then the platform key — Rust's order,
    // spelled as symbols with no separators on macOS.
    utassert(base::StrEq(KbdFmtTemp(k), kExpected[ExpectedAllModifiers]));

    k = Keystroke{};
    k.key = StrL("t");
    k.shift = true;
    k.platform = true;
    utassert(base::StrEq(KbdFmtTemp(k), kExpected[ExpectedShiftPlatformT]));
}

static void FnLeadsTheOtherModifiers() {
    Arena* arena = ArenaNew();
    Keystroke k;
    utassert(KeystrokeParse(arena, StrL("fn-a"), &k));
    utassert(k.function && base::StrEq(k.key, StrL("a")));
#if GPUI_OS_MAC || GPUI_OS_IOS
    utassert(base::StrEq(KbdFmtTemp(k), StrL("fnA")));
#else
    utassert(base::StrEq(KbdFmtTemp(k), StrL("Fn+A")));
#endif
    utassert(KeystrokeParse(arena, StrL("fn-ctrl-a"), &k));
#if GPUI_OS_MAC || GPUI_OS_IOS
    utassert(base::StrEq(KbdFmtTemp(k), StrL("fn\u2303A")));
#else
    utassert(base::StrEq(KbdFmtTemp(k), StrL("Fn+Ctrl+A")));
#endif
    ArenaDelete(arena);
}

static void ANamedKeyKeepsItsName() {
    Keystroke k;
    k.key = StrL("escape");
    utassert(base::StrEq(KbdFmtTemp(k), kExpected[ExpectedEscape]));
    k.key = StrL("backspace");
    utassert(base::StrEq(KbdFmtTemp(k), kExpected[ExpectedBackspace]));
    k.key = StrL("pagedown");
    utassert(base::StrEq(KbdFmtTemp(k), StrL("Page Down")));
    k.key = StrL("pageup");
    utassert(base::StrEq(KbdFmtTemp(k), StrL("Page Up")));
    k.key = StrL("left");
    utassert(base::StrEq(KbdFmtTemp(k), kExpected[ExpectedLeft]));
    k.key = StrL("enter");
    utassert(base::StrEq(KbdFmtTemp(k), kExpected[ExpectedEnter]));
}

static void AnythingElseIsCapitalised() {
    Keystroke k;
    // One character is upper-cased...
    k.key = StrL("c");
    utassert(base::StrEq(KbdFmtTemp(k), StrL("C")));
    // ...and a symbol is left as it is.
    k.key = StrL("/");
    utassert(base::StrEq(KbdFmtTemp(k), StrL("/")));
    k.key = StrL("-");
    utassert(base::StrEq(KbdFmtTemp(k), StrL("-")));
    // A longer name keeps its spelling with the first letter raised, which is
    // how the keys with no table entry of their own read.
    k.key = StrL("home");
    utassert(base::StrEq(KbdFmtTemp(k), StrL("Home")));
    k.key = StrL("f12");
    utassert(base::StrEq(KbdFmtTemp(k), StrL("F12")));
    k.key = StrL("space");
    utassert(base::StrEq(KbdFmtTemp(k), StrL("Space")));
}

static void ABufferTooSmallStillEndsTheString() {
    Keystroke k;
    k.ctrl = true;
    k.key = StrL("c");
    TempStr buf = KbdFmtTemp(k, kShortBufferCap);
    int n = len(buf);
    Str expected = Str(kExpected[ExpectedShortBuffer]);
    utassert(n == len(expected));
    utassert(buf.s[n] == 0);
    utassert(base::StrEq(buf, expected));
}

// Kbd::binding_for_action_in: the shortcut a row shows is looked up in the
// keymap rather than typed by the caller, so it cannot drift from what is
// actually bound. The input's chords are the ones a menu shows most.
static void AShortcutComesFromTheBinding() {
    InputInitKeys();
    BoundKeystrokes keys;
    // The field's actions live in its own key context, and asking without one
    // finds nothing — which is the same rule the matcher applies.
    utassert(!KeystrokesForAction(input::Copy(), nullptr, &keys));
    utassert(KeystrokesForAction(input::Copy(), "Input", &keys));
    utassert(keys.n == 1);
    Keystroke k = keys.strokes[0];
    utassert(base::StrEq(k.key, StrL("c")));
#if GPUI_OS_MAC || GPUI_OS_IOS
    utassert(k.platform && !k.ctrl);
#else
    utassert(k.ctrl && !k.platform);
#endif

    // And it spells out the way this platform spells it.
    TempStr buf = KbdFmtTemp(k, 32);
    utassert(buf);
#if GPUI_OS_MAC || GPUI_OS_IOS
    utassert(base::StrEq(buf, StrL("\u2318C")));
#else
    utassert(base::StrEq(buf, StrL("Ctrl+C")));
#endif

    // An action nothing binds has no shortcut to show, which is a row with
    // nothing on its right rather than a blank box.
    utassert(
        !KeystrokesForAction(ActionOf(StrL("t::NoSuchThing")), "Input", &keys));
}

// kbd.rs test_from_keybinding_keystroke.
static void AShortcutKeepsItsBoundSymbolAndModifiers() {
    uint32_t shifted = ActionOf(StrL("kbd_test::ShiftEqual"));
    uint32_t plus = ActionOf(StrL("kbd_test::Plus"));
    KeyBinding bindings[] = {{"alt-shift-=", shifted, "KbdEqual"},
                             {"alt-+", plus, "KbdPlus"}};
    KeymapBind(bindings, 2);
    BoundKeystrokes keys;
    utassert(KeystrokesForAction(shifted, "KbdEqual", &keys));
    Keystroke stroke = keys.strokes[0];
    utassert(stroke.alt && stroke.shift && StrEq(stroke.key, StrL("=")));
    utassert(KeystrokesForAction(plus, "KbdPlus", &keys));
    stroke = keys.strokes[0];
    utassert(stroke.alt && !stroke.shift && StrEq(stroke.key, StrL("+")));
    KeyChord lhs, rhs;
    utassert(KeyChordParse(StrL("alt-shift-="), &lhs));
    utassert(KeyChordParse(StrL("alt-+"), &rhs));
    utassert(KeyChordEq(lhs, rhs));
}

static void AnUnfocusedTriggerResolvesItsContextBinding() {
    KeymapClear();
    uint32_t copy = ActionOf(StrL("kbd_test::Copy"));
    KeyBinding binding = {"ctrl-c", copy, "KbdTrigger"};
    KeymapBind(&binding, 1);

    Arena* a = ArenaNew();
    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {};
    cx.app = &app;
    cx.win = win;
    FocusHandle trigger = FocusHandleNew(&app);
    El* root =
        Div(a)
            ->Child(Div(a)
                        ->KeyContext(StrL("KbdTrigger"))
                        ->Child(Div(a)->TrackFocus(trigger)->TabStop(false)))
            ->Child(Div(a));
    FocusCollect(win, root);

    BoundKeystrokes keys;
    utassert(WindowFocusedId(win) == 0);
    utassert(KeystrokesForActionAtFocus(&cx, copy, trigger, &keys));
    Keystroke k = keys.strokes[0];
    utassert(base::StrEq(k.key, StrL("c")) && k.ctrl);

    delete win;
    ArenaDelete(a);
    KeymapClear();
}

// kbd.rs binding_shows_every_keystroke_of_a_chord.
static void ABindingShowsEveryKeystroke() {
    Arena* a = ArenaNew();
    uint32_t action = ActionOf(StrL("kbd_test::Chord"));
    auto shows = [&](const char* spec, bool apple, Str want) {
        KeymapClear();
        KeyBinding binding = {spec, action, nullptr};
        KeymapBind(&binding, 1);
        BoundKeystrokes keys;
        return KeystrokesForAction(action, nullptr, &keys) &&
               StrEq(KbdFormatStrFor(a, keys, apple), want);
    };
    utassert(shows("ctrl-a", true, StrL("⌃A")));
    utassert(shows("ctrl-a", false, StrL("Ctrl+A")));
    utassert(shows("ctrl-k v", true, StrL("⌃K V")));
    utassert(shows("ctrl-k v", false, StrL("Ctrl+K V")));
    utassert(shows("ctrl-k ctrl-shift-s", false, StrL("Ctrl+K Ctrl+Shift+S")));
    KeymapClear();
    ArenaDelete(a);
}

// kbd.rs label_shows_its_text_as_given.
static void LabelShowsItsTextAsGiven() {
    Arena* arena = ArenaNew();
    App app;
    Ctx cx = {&app, nullptr, arena};
    for (Str label : {StrL("Esc"), StrL("⌘1–9"), StrL("↑↓"),
                      StrL("Enter / Tab"), StrL("cmd-a")}) {
        utassert(StrEq(Kbd::Label(&cx, label)->IntoEl()->first->text, label));
        utassert(StrEq(
            Kbd::Label(&cx, label)->Appearance(false)->IntoEl()->text, label));
    }
    Keystroke stroke;
    utassert(KeystrokeParse(arena, StrL("cmd-a"), &stroke));
    utassert(StrEq(Kbd::New(&cx, stroke)->IntoEl()->first->text,
                   KbdFormatStr(&cx, stroke)));
    ArenaDelete(arena);
    AppGlobalClear(&app);
}

void TestKbd() {
    TestSuite("kbd");
    AShortcutComesFromTheBinding();
    AShortcutKeepsItsBoundSymbolAndModifiers();
    AnUnfocusedTriggerResolvesItsContextBinding();
    FormatFollowsTheOperatingSystemItIsGiven();
    TheModifiersComeFirstInPlatformOrder();
    ForwardDeleteHasItsOwnKeycap();
    FnLeadsTheOtherModifiers();
    ANamedKeyKeepsItsName();
    AnythingElseIsCapitalised();
    ABufferTooSmallStillEndsTheString();
    ABindingShowsEveryKeystroke();
    LabelShowsItsTextAsGiven();
}
