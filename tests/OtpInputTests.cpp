/* Ported from crates/base/src/otp_input.rs edit_value.
 *
 * Rust's own cases there drive a window; edit_value is the pure half and is
 * where the rules are — digits only, backspace pops, full-width digits fold
 * onto plain ones, and a full code refuses more. */

#include "Test.h"

struct OtpRecorder {
    OtpEventKind events[8] = {};
    int count = 0;

    static void OnEvent(OtpRecorder* self, Ctx*, const OtpEvent* ev) {
        if (self->count <
            (int)(sizeof(self->events) / sizeof(self->events[0]))) {
            self->events[self->count++] = ev->kind;
        }
    }
};

static void OnlyDigitsAreTaken() {
    OtpState s;
    utassert(OtpEditValue(&s, 0, '1'));
    utassert(OtpEditValue(&s, 0, '2'));
    utassert(base::StrEqI(OtpValue(&s), "12"));
    // A letter, a space and a symbol all leave the value where it was.
    utassert(!OtpEditValue(&s, 0, 'a'));
    utassert(!OtpEditValue(&s, 0, ' '));
    utassert(!OtpEditValue(&s, 0, '-'));
    utassert(base::StrEqI(OtpValue(&s), "12"));
}

static void FullWidthDigitsFoldOntoPlainOnes() {
    OtpState s;
    // U+FF13 and U+FF17, which an IME produces.
    utassert(OtpEditValue(&s, 0, 0xFF13));
    utassert(OtpEditValue(&s, 0, 0xFF17));
    utassert(base::StrEqI(OtpValue(&s), "37"));
    utassert(OtpDigitChar(0xFF10) == '0');
    utassert(OtpDigitChar(0xFF19) == '9');
    utassert(OtpDigitChar(0xFF1A) == 0);
}

static void BackspacePopsTheLastDigit() {
    OtpState s;
    OtpEditValue(&s, 0, '4');
    OtpEditValue(&s, 0, '5');
    utassert(OtpEditValue(&s, KeyBack, 0));
    utassert(base::StrEqI(OtpValue(&s), "4"));
    utassert(OtpEditValue(&s, KeyBack, 0));
    utassert(base::StrEqI(OtpValue(&s), ""));
    // Nothing left to pop.
    utassert(!OtpEditValue(&s, KeyBack, 0));
}

static void AFullCodeRefusesMore() {
    OtpState s;
    s.length = 4;
    utassert(OtpEditValue(&s, 0, '1'));
    utassert(OtpEditValue(&s, 0, '2'));
    utassert(OtpEditValue(&s, 0, '3'));
    utassert(OtpEditValue(&s, 0, '4'));
    utassert(base::StrEqI(OtpValue(&s), "1234"));
    // The run is not shifted along; the digit is simply dropped.
    utassert(!OtpEditValue(&s, 0, '5'));
    utassert(base::StrEqI(OtpValue(&s), "1234"));
    utassert(s.len == 4);
}

// OtpState::new takes any length and set_value any string: a code longer
// than 64 cells fills to its own length, and set_value keeps the whole of
// what it is handed.
static void ALongCodeFillsToItsOwnLength() {
    OtpState s;
    s.length = 100;
    for (int i = 0; i < 100; i++) {
        utassert(OtpEditValue(&s, 0, (uint32_t)('0' + i % 10)));
    }
    utassert(!OtpEditValue(&s, 0, '1'));
    utassert(s.len == 100 && len(OtpValue(&s)) == 100);
    utassert(OtpValue(&s).s[99] == '9' && OtpValue(&s).s[100] == 0);
    utassert(OtpEditValue(&s, KeyBack, 0));
    utassert(len(OtpValue(&s)) == 99);

    char big[200];
    for (int i = 0; i < 200; i++) {
        big[i] = (char)('0' + i % 10);
    }
    OtpSetValue(&s, Str(big, 200));
    utassert(s.len == 200 && OtpValue(&s).s[199] == '9');
    OtpSetValue(&s, Str{});
    utassert(s.len == 0 && base::StrEqI(OtpValue(&s), ""));
}

static void EditingEmitsChangeAndThenComplete() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Entity<OtpState> otp = EntityNewState<OtpState>(&app);
    Entity<OtpRecorder> recorder = EntityNewState<OtpRecorder>(&app);
    SubscribeTo(&app, otp, recorder, &OtpRecorder::OnEvent);
    OtpState* state = otp.Get(&app);
    state->self = otp;
    state->length = 2;
    state->focused = true;
    Ctx cx = {&app, win, nullptr, otp.id};
    KeyEvent one = {};
    one.vk = '1';
    OtpKeyDown(state, &cx, &one);
    KeyEvent two = {};
    two.vk = '2';
    OtpKeyDown(state, &cx, &two);

    OtpRecorder* seen = recorder.Get(&app);
    utassert(seen->count == 3);
    utassert(seen->events[0] == OtpEventKind::Change);
    utassert(seen->events[1] == OtpEventKind::Change);
    utassert(seen->events[2] == OtpEventKind::Complete);

    delete win;
    EntityDropAll(&app);
}

// component/input/otp_input.rs groups_split_the_digits_evenly.
static void GroupsSplitTheDigitsEvenly() {
    App app = {};
    component::Init(&app);
    Arena* arena = ArenaNew();
    Ctx cx = {&app, nullptr, arena, {}};
    auto verify = [&](int digits, int groups, int expectedGroups) {
        El* row = component::OtpInput::New(&cx, nullptr, 0)
                      ->Slots(digits)
                      ->Groups(groups)
                      ->IntoEl();
        int index = 0;
        int total = 0;
        for (const El* group = row->first; group; group = group->next) {
            int count = 0;
            for (const El* cell = group->first; cell; cell = cell->next)
                count++;
            int expected = digits / expectedGroups +
                           (index < digits % expectedGroups ? 1 : 0);
            utassert(count == expected);
            index++;
            total += count;
        }
        utassert(index == expectedGroups && total == digits);
    };
    verify(0, 0, 1);
    verify(0, 8, 1);
    verify(4, 8, 4);
    for (int digits = 1; digits <= 12; digits++) {
        for (int groups = 1; groups <= digits; groups++) {
            verify(digits, groups, groups);
        }
    }
    ArenaDelete(arena);
    AppGlobalClear(&app);
}

// otp_input.rs tab_reaches_the_input_unless_it_is_disabled.
struct OtpFields {
    Entity<OtpState> otp = {};
    FocusHandle next = {};
    bool disabled = false;

    static El* Render(OtpFields* self, Ctx* cx) {
        return Div(cx->a)
            ->Child(component::OtpInput::New(cx, StrL("otp"), self->otp)
                        ->Disabled(self->disabled)
                        ->IntoEl())
            ->Child(Div(cx->a)->W(20)->H(20)->TrackFocus(self->next));
    }
};

static void TabReachesTheInputUnlessItIsDisabled() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<OtpFields>(app);
    OtpFields* fields = view.Get(app);
    fields->otp = EntityNewState<OtpState>(app);
    fields->next = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, view, 400, 200);
    auto focusNext = [&]() {
        TestDraw(win);
        WindowSetFocusId(win, 0);
        FocusNext(win, 0, false);
        TestDraw(win);
    };
    focusNext();
    utassert(FocusHandleIsFocused(win, fields->otp.Get(app)->focus));
    utassert(!FocusHandleIsFocused(win, fields->next));

    fields->disabled = true;
    AppInvalidate(win);
    focusNext();
    utassert(!FocusHandleIsFocused(win, fields->otp.Get(app)->focus));
    utassert(FocusHandleIsFocused(win, fields->next));
    TestAppFree(app);
}

// otp_input.rs a_shortcut_with_a_digit_is_not_typed.
static void AShortcutWithADigitIsNotTyped() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<OtpFields>(app);
    OtpFields* fields = view.Get(app);
    fields->otp = EntityNewState<OtpState>(app);
    fields->next = FocusHandleNew(app);
    OtpState* otp = fields->otp.Get(app);
    otp->length = 6;
    utassert(OtpEditValue(otp, '1', 0) && OtpEditValue(otp, '2', 0));
    Window* win = TestWindowOpen(app, view, 400, 200);
    TestDraw(win);
    FocusHandleFocus(win, otp->focus);
    TestDraw(win);

    for (const char* shortcut : {"ctrl-1", "alt-2", "cmd-3", "ctrl-shift-4"}) {
        TestSimulateKeystrokes(win, shortcut);
        utassert(StrEq(OtpValue(otp), StrL("12")));
    }
    TestSimulateKeystrokes(win, "3");
    utassert(StrEq(OtpValue(otp), StrL("123")));
    TestSimulateKeystrokes(win, "ctrl-backspace");
    utassert(StrEq(OtpValue(otp), StrL("12")));
    TestAppFree(app);
}

void TestOtpInput() {
    TestSuite("otp_input");
    OnlyDigitsAreTaken();
    FullWidthDigitsFoldOntoPlainOnes();
    BackspacePopsTheLastDigit();
    AFullCodeRefusesMore();
    ALongCodeFillsToItsOwnLength();
    EditingEmitsChangeAndThenComplete();
    GroupsSplitTheDigitsEvenly();
    TabReachesTheInputUnlessItIsDisabled();
    AShortcutWithADigitIsNotTyped();
}
