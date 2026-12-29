/* Ported from crates/component/src/shortcut_input.rs.
 *
 * While the input is focused the next key with its modifiers becomes the
 * value, and the application's bindings do not run. A held key repeats
 * nothing, Backspace clears, Escape leaves, and Tab moves on. */

#include "Test.h"

using namespace gpui::component;

static int gNewTabs = 0;
static uint32_t gNewTabAction = 0;

static void OnNewTab(Window*, ActionEvent*) {
    gNewTabs++;
}

struct ShortcutChange {
    bool hasValue = false;
    Keystroke value = {};
};

struct ShortcutSettings {
    Entity<ShortcutInputState> state = {};
    Vec<ShortcutChange> changes;
    bool shown = true;
    bool disabled = false;
    FocusHandle closesTo = {};
    FocusHandle next = {};
    Subscription sub = {};

    static El* Render(ShortcutSettings* self, Ctx* cx);
    static void OnChange(ShortcutSettings* self, Ctx* cx,
                         const ShortcutInputEvent* ev);
    static void OnCloseTo(ShortcutSettings* self, Ctx* cx,
                          const MouseDownEvent* ev);
    ~ShortcutSettings();
};

ShortcutSettings::~ShortcutSettings() {
    for (int i = 0; i < len(changes); i++) {
        StrFree(changes[i].value.key);
    }
    VecReset(changes);
}

void ShortcutSettings::OnCloseTo(ShortcutSettings* self, Ctx* cx,
                                 const MouseDownEvent*) {
    if (cx && cx->win && self->closesTo.IsValid()) {
        FocusHandleFocus(cx->win, self->closesTo);
    }
}

void ShortcutSettings::OnChange(ShortcutSettings* self, Ctx*,
                                const ShortcutInputEvent* ev) {
    ShortcutChange change;
    change.hasValue = ev && ev->hasValue;
    if (change.hasValue) {
        change.value = ev->value;
        change.value.key = StrDup(ev->value.key);
    }
    VecAppend(self->changes, change);
}

El* ShortcutSettings::Render(ShortcutSettings* self, Ctx* cx) {
    El* root = Div(cx->a)->SizeFull();
    if (self->shown) {
        El* wrap = Div(cx->a);
        if (self->closesTo.IsValid()) {
            wrap->OnMouseDownOut(Listen(cx, &ShortcutSettings::OnCloseTo));
        }
        wrap->Child(ShortcutInput::New(cx, self->state)
                        ->Disabled(self->disabled)
                        ->IntoEl());
        root->Child(wrap);
    }
    root->Child(Div(cx->a)
                    ->Click(2)
                    ->TrackFocus(self->next)
                    ->TabStop(true)
                    ->FocusOnPress(true)
                    ->W(20)
                    ->H(20));
    return root;
}

struct ShortcutDialog {
    Entity<ShortcutInputState> state = {};

    static void Close(ShortcutDialog*, Ctx* cx, const ClickEvent*) {
        WindowCloseDialog(cx);
    }

    static El* Render(ShortcutDialog* self, Ctx* cx) {
        // Rust's dialog closes on Escape by default. Here that close is the
        // OnClose the window layer runs.
        return component::Dialog::New(cx)
            ->Open(true)
            ->OnClose(Listen(cx, &ShortcutDialog::Close))
            ->Body(ShortcutInput::New(cx, self->state)->IntoEl())
            ->IntoEl(WindowSize(cx->win));
    }
};

struct Fixture {
    App* app = nullptr;
    Window* win = nullptr;
    Entity<ShortcutSettings> settings = {};

    Fixture() {
        gNewTabs = 0;
        app = TestAppNew();
        Init(app);
        gNewTabAction = ActionOf(StrL("shortcut_input_tests::NewTab"));
        AppOnAction(gNewTabAction, &OnNewTab);
        KeyBinding binds[3] = {
            {"ctrl-shift-t", gNewTabAction, nullptr},
            {"shift", gNewTabAction, nullptr},
            {"ctrl-k ctrl-s", gNewTabAction, nullptr},
        };
        KeymapBind(binds, 3);
        settings = EntityNew<ShortcutSettings>(app);
        win = WindowAlloc(app, WinOpts{});
        win->paint.dpi = 96;
        win->paint.viewW = 400;
        win->paint.viewH = 400;
        win->root = gpui::Root::New(app, win, settings.id).id;
        ShortcutSettings* view = settings.Get(app);
        view->state = ShortcutInputState::New(app, win);
        view->next = FocusHandleNew(app);
        view->sub = SubscribeTo(app, view->state, settings,
                                &ShortcutSettings::OnChange);
        TestDraw(win);
        TestSetWindowActive(win, true);
        TestRunUntilParked(app);
    }

    ~Fixture() {
        KeymapClear();
        TestAppFree(app);
    }

    ShortcutSettings* View() { return settings.Get(app); }
    ShortcutInputState* State() { return View()->state.Get(app); }
};

static void ClickInput(Fixture* f) {
    TestSimulateClick(f->win, {10, 10});
}

static bool ParseStroke(Arena* a, const char* spec, Keystroke* out) {
    return KeystrokeParse(a, Str(spec), out);
}

static bool ValueIs(Fixture* f, const char* spec) {
    ShortcutInputState* state = f->State();
    if (!spec) {
        return state && !state->Value();
    }
    Arena* a = ArenaNew();
    Keystroke want;
    bool ok = state && state->Value() && ParseStroke(a, spec, &want) &&
              *state->Value() == want;
    ArenaDelete(a);
    return ok;
}

static bool ChangeIs(const ShortcutChange& change, const char* spec) {
    if (!spec) {
        return !change.hasValue;
    }
    Arena* a = ArenaNew();
    Keystroke want;
    bool ok =
        change.hasValue && ParseStroke(a, spec, &want) && change.value == want;
    ArenaDelete(a);
    return ok;
}

static void ClearChanges(ShortcutSettings* view) {
    for (int i = 0; i < len(view->changes); i++) {
        StrFree(view->changes[i].value.key);
    }
    VecClear(view->changes);
}

static void RecordsTheNextKeystrokeInsteadOfRunningItsBinding() {
    Fixture f;
    TestSimulateKeystrokes(f.win, "ctrl-shift-t");
    utassert(gNewTabs == 1);

    ClickInput(&f);
    TestSimulateKeystrokes(f.win,
                           "ctrl-shift-t f11 f11 ctrl-k ctrl-s enter space");
    ShortcutSettings* view = f.View();
    utassert(gNewTabs == 1);
    utassert(len(view->changes) == 6);
    utassert(ChangeIs(view->changes[0], "ctrl-shift-t"));
    utassert(ChangeIs(view->changes[1], "f11"));
    utassert(ChangeIs(view->changes[2], "ctrl-k"));
    utassert(ChangeIs(view->changes[3], "ctrl-s"));
    utassert(ChangeIs(view->changes[4], "enter"));
    utassert(ChangeIs(view->changes[5], "space"));

    TestSimulateKeystrokes(f.win, "ctrl-shift-t");
    const Keystroke* recorded = f.State()->Value();
    utassert(recorded);
    char buf[64];
    int n = KeystrokeUnparse(*recorded, buf, (int)sizeof(buf));
    KeyChord chord = {};
    utassert(KeyChordParse(Str(buf, n), &chord));
    KeyMatch matched = KeymapMatch(chord, nullptr, 0);
    utassert(matched.action == gNewTabAction && !matched.pending);
    KeymapClearPending();

    TestSimulateKeystrokes(f.win, "escape ctrl-shift-t");
    utassert(gNewTabs == 2);
}

static void HeldKeyRepeatsNothing() {
    Fixture f;
    ShortcutInputState* state = f.State();
    ClickInput(&f);
    Modifiers controlShift;
    controlShift.control = true;
    controlShift.shift = true;
    Modifiers control;
    control.control = true;

    TestSimulateModifiersChange(f.win, controlShift);
    TestSimulateKeystrokes(f.win, "ctrl-shift-t ctrl-shift-t");
    TestSimulateModifiersChange(f.win, control);
    TestSimulateKeystrokes(f.win, "ctrl-t");
    TestSimulateModifiersChange(f.win, {});
    TestSimulateKeystrokes(f.win, "t t");
    utassert(len(f.View()->changes) == 1);
    utassert(ChangeIs(f.View()->changes[0], "ctrl-shift-t"));

    Ctx cx = {f.app, f.win, nullptr, f.settings.id};
    state->SetValue(nullptr, &cx);
    ClearChanges(f.View());
    TestSimulateKeystrokes(f.win, "t");
    utassert(len(f.View()->changes) == 0);

    WindowKeyUp(f.win, 'T', false, false, false, false, false);
    TestSimulateKeystrokes(f.win, "t");
    utassert(len(f.View()->changes) == 1);
    utassert(ChangeIs(f.View()->changes[0], "t"));

    WindowKeyUp(f.win, 'T', false, false, false, false, false);
    ClearChanges(f.View());
    Modifiers released[2] = {control, {}};
    released[1].shift = true;
    for (int i = 0; i < 2; i++) {
        TestSimulateModifiersChange(f.win, controlShift);
        TestSimulateKeystrokes(f.win, "ctrl-! ctrl-!");
        TestSimulateModifiersChange(f.win, released[i]);
        TestSimulateKeystrokes(f.win, released[i].shift ? "!" : "ctrl-1");
        TestSimulateModifiersChange(f.win, {});
        TestSimulateKeystrokes(f.win, "1 1");
        WindowKeyUp(f.win, '1', false, false, false, false, false);
        utassert(len(f.View()->changes) == 1);
        utassert(ChangeIs(f.View()->changes[0], "ctrl-!"));
        state->SetValue(nullptr, &cx);
        ClearChanges(f.View());
    }

    Modifiers commandShift;
    commandShift.platform = true;
    commandShift.shift = true;
    Modifiers command;
    command.platform = true;
    TestSimulateModifiersChange(f.win, commandShift);
    TestSimulateKeystrokes(f.win, "cmd-shift-k");
    TestSimulateModifiersChange(f.win, command);
    TestSimulateKeystrokes(f.win, "cmd-k cmd-backspace");
    TestSimulateModifiersChange(f.win, {});
    TestSimulateKeystrokes(f.win, "backspace");
    utassert(len(f.View()->changes) == 4);
    utassert(ChangeIs(f.View()->changes[0], "cmd-shift-k"));
    utassert(ChangeIs(f.View()->changes[1], "cmd-k"));
    utassert(ChangeIs(f.View()->changes[2], "cmd-backspace"));
    utassert(ChangeIs(f.View()->changes[3], nullptr));
}

static void PressElsewhereGivesTheKeysBack() {
    Fixture f;
    ClickInput(&f);
    TestSimulateKeystrokes(f.win, "ctrl-j");
    TestSimulateClick(f.win, {10, 300});
    utassert(!FocusHandleIsFocused(f.win, f.State()->focus));
    TestSimulateKeystrokes(f.win, "ctrl-shift-t");
    utassert(gNewTabs == 1);
    utassert(ValueIs(&f, "ctrl-j"));
}

static void PressThatClosesItsPopoverKeepsTheRestoredFocus() {
    Fixture f;
    FocusHandle editor = FocusHandleNew(f.app);
    f.View()->closesTo = editor;
    NotifyEntity(f.app, f.settings.id, f.win);
    TestDraw(f.win);
    FocusHandleFocus(f.win, f.State()->focus);
    TestDraw(f.win);
    TestSimulateClick(f.win, {10, 300});
    utassert(FocusHandleIsFocused(f.win, editor));
}

static void PressShift(Fixture* fx) {
    Modifiers shift;
    shift.shift = true;
    TestSimulateModifiersChange(fx->win, shift);
    TestSimulateModifiersChange(fx->win, {});
}

static void ModifierAloneWaitsForAKey() {
    Fixture f;
    PressShift(&f);
    TestAdvanceClock(f.app, 2000);
    utassert(gNewTabs == 1);

    ClickInput(&f);
    PressShift(&f);
    utassert(gNewTabs == 1);
    utassert(len(f.View()->changes) == 0);
    utassert(FocusHandleIsFocused(f.win, f.State()->focus));
}

static void BackspaceClearsEscapeLeavesAndTabMovesOn() {
    Fixture f;
    ShortcutInputState* state = f.State();
    Ctx cx = {f.app, f.win, nullptr, f.settings.id};
    state->SetValue(StrL("cmd-k"), &cx);
    utassert(ValueIs(&f, "cmd-k"));
    utassert(len(f.View()->changes) == 0);

    state->SetValue(StrL("a->ä"), &cx);
    utassert(ValueIs(&f, "a"));
    state->SetValue(StrL("cmd-k"), &cx);

    ClickInput(&f);
    TestSimulateKeystrokes(f.win, "backspace backspace");
    state->SetValue(StrL("cmd-k"), &cx);
    TestSimulateKeystrokes(f.win,
                           "delete ctrl-backspace shift-escape ctrl-tab");
    ShortcutSettings* view = f.View();
    utassert(len(view->changes) == 5);
    utassert(ChangeIs(view->changes[0], nullptr));
    utassert(ChangeIs(view->changes[1], nullptr));
    utassert(ChangeIs(view->changes[2], "ctrl-backspace"));
    utassert(ChangeIs(view->changes[3], "shift-escape"));
    utassert(ChangeIs(view->changes[4], "ctrl-tab"));

    TestSimulateKeystrokes(f.win, "escape");
    utassert(!FocusHandleIsFocused(f.win, state->focus));
    utassert(ValueIs(&f, "ctrl-tab"));

    ClickInput(&f);
    TestSimulateKeystrokes(f.win, "tab");
    utassert(!FocusHandleIsFocused(f.win, state->focus));
    TestSimulateKeystrokes(f.win, "shift-tab");
    utassert(FocusHandleIsFocused(f.win, state->focus));
    utassert(ValueIs(&f, "ctrl-tab"));

    state->SetValue(nullptr, &cx);
    utassert(!state->Value());
    utassert(len(f.View()->changes) == 5);
}

static void DisablingWhileFocusedGivesTheKeysBack() {
    Fixture f;
    ClickInput(&f);
    utassert(FocusHandleIsFocused(f.win, f.State()->focus));
    f.View()->disabled = true;
    NotifyEntity(f.app, f.settings.id, f.win);
    TestDraw(f.win);
    TestRunUntilParked(f.app);
    utassert(!FocusHandleIsFocused(f.win, f.State()->focus));
    ClickInput(&f);
    utassert(!FocusHandleIsFocused(f.win, f.State()->focus));
    TestSimulateKeystrokes(f.win, "ctrl-shift-t");

    f.View()->disabled = false;
    NotifyEntity(f.app, f.settings.id, f.win);
    TestDraw(f.win);
    TestRunUntilParked(f.app);
    utassert(!FocusHandleIsFocused(f.win, f.State()->focus));
    TestSimulateKeystrokes(f.win, "ctrl-shift-t");
    utassert(gNewTabs == 2);
    utassert(len(f.View()->changes) == 0);
}

static void RemovingTheFocusedInputGivesTheKeysBack() {
    Fixture f;
    ClickInput(&f);
    f.View()->shown = false;
    NotifyEntity(f.app, f.settings.id, f.win);
    TestDraw(f.win);
    TestRunUntilParked(f.app);
    TestSimulateKeystrokes(f.win, "ctrl-shift-t");
    utassert(gNewTabs == 1);
    utassert(len(f.View()->changes) == 0);
}

static void EscapeEndsTheRecordingBeforeItClosesTheDialog() {
    Fixture f;
    f.View()->shown = false;
    NotifyEntity(f.app, f.settings.id, f.win);
    TestDraw(f.win);
    Entity<ShortcutDialog> dialog = EntityNew<ShortcutDialog>(f.app);
    dialog.Get(f.app)->state = f.View()->state;
    Ctx cx = {f.app, f.win, nullptr, f.settings.id};
    WindowOpenDialog(&cx, dialog);
    TestDraw(f.win);
    TestRunUntilParked(f.app);
    FocusHandleFocus(f.win, f.State()->focus);
    TestDraw(f.win);
    TestRunUntilParked(f.app);

    TestSimulateKeystrokes(f.win, "ctrl-j escape");
    utassert(ValueIs(&f, "ctrl-j"));
    utassert(!FocusHandleIsFocused(f.win, f.State()->focus));
    utassert(WindowHasActiveDialog(&cx));

    TestSimulateKeystrokes(f.win, "escape");
    utassert(!WindowHasActiveDialog(&cx));
}

void TestShortcutInput() {
    TestSuite("shortcut_input");
    RecordsTheNextKeystrokeInsteadOfRunningItsBinding();
    HeldKeyRepeatsNothing();
    PressElsewhereGivesTheKeysBack();
    PressThatClosesItsPopoverKeepsTheRestoredFocus();
    ModifierAloneWaitsForAKey();
    BackspaceClearsEscapeLeavesAndTabMovesOn();
    DisablingWhileFocusedGivesTheKeysBack();
    RemovingTheFocusedInputGivesTheKeysBack();
    EscapeEndsTheRecordingBeforeItClosesTheDialog();
}
