/* Ported from crates/base/src/calendar.rs.
 *
 * The month steps and the year grid's paging are the state's, and its own
 * tests there drive them through a window. The grid arithmetic is
 * days_in_month, which is what keeps a six-week month six weeks. */

#include "Test.h"

#include <ctime>

static void SteppingAMonthCarriesIntoTheYear() {
    CalendarState s;
    s.currentYear = 2026;
    s.currentMonth = 1;
    CalendarPrevMonth(&s);
    utassert(s.currentYear == 2025 && s.currentMonth == 12);
    CalendarNextMonth(&s);
    utassert(s.currentYear == 2026 && s.currentMonth == 1);

    s.currentMonth = 12;
    CalendarNextMonth(&s);
    utassert(s.currentYear == 2027 && s.currentMonth == 1);

    // An ordinary step touches the year not at all.
    s.currentYear = 2026;
    s.currentMonth = 6;
    CalendarNextMonth(&s);
    utassert(s.currentYear == 2026 && s.currentMonth == 7);
    CalendarPrevMonth(&s);
    utassert(s.currentYear == 2026 && s.currentMonth == 6);
}

static void TheYearGridPagesAndStopsAtItsEnds() {
    CalendarState s;
    s.yearPageCount = 3;
    utassert(!CalendarHasPrevYearPage(&s));
    utassert(CalendarHasNextYearPage(&s));
    // The movers answer whether they moved, so a header can leave an arrow
    // disabled at the ends.
    utassert(!CalendarPrevYearPage(&s));
    utassert(CalendarNextYearPage(&s));
    utassert(s.yearPage == 1);
    utassert(CalendarNextYearPage(&s));
    utassert(s.yearPage == 2);
    utassert(!CalendarNextYearPage(&s));
    utassert(s.yearPage == 2);
    utassert(CalendarPrevYearPage(&s));
    utassert(s.yearPage == 1);
}

static void YearViewOpensOnThePageOfTheShownYear() {
    auto shown = [](const CalendarState& s, int year) {
        int first = s.yearMin + s.yearPage * 20;
        return year >= first && year < first + 20;
    };
    CalendarState s;
    CalendarStateSetYearRange(&s, 1976, 2076);
    s.currentYear = 1990;
    CalendarStateSetView(&s, CalendarView::Year);
    utassert(s.view == CalendarView::Year && shown(s, 1990));

    // Paging the year grid away and reopening it comes back too.
    utassert(CalendarNextYearPage(&s));
    utassert(!shown(s, 1990));
    CalendarStateSetView(&s, CalendarView::Day);
    CalendarStateSetView(&s, CalendarView::Year);
    utassert(shown(s, 1990));

    // A year outside the range leaves the page alone.
    s.currentYear = 1900;
    s.yearPage = 2;
    CalendarStateSetView(&s, CalendarView::Year);
    utassert(s.yearPage == 2);
}

static void TheGridStartsOnTheWeekAndRunsInWholeWeeks() {
    // A month starting on Sunday needs no lead-in.
    utassert(CalendarGridOffset(0) == 0);
    // One starting on Wednesday backs up three days to the Sunday.
    utassert(CalendarGridOffset(3) == 3);
    utassert(CalendarGridOffset(6) == 6);

    // February of a common year starting on a Sunday is exactly four weeks.
    utassert(CalendarGridCells(0, 28) == 28);
    // A 31-day month starting on Saturday spills into a sixth week.
    utassert(CalendarGridCells(6, 31) == 42);
    // And a 30-day month starting on Sunday needs five.
    utassert(CalendarGridCells(0, 30) == 35);
}

static LocalDate CalDate(int year, int month, int day) {
    return {year, month, day};
}

static bool BlocksFourth(LocalDate date) {
    return date.day == 4;
}

struct ToggleOrder {
    CalendarItemKind kinds[4] = {};
    int count = 0;

    static El* Item(void* user, Ctx*, El* item, const CalendarItemState& st) {
        auto* self = (ToggleOrder*)user;
        if (self->count < 4 && (st.kind == CalendarItemKind::MonthToggle ||
                                st.kind == CalendarItemKind::YearToggle)) {
            self->kinds[self->count++] = st.kind;
        }
        return item;
    }
};

struct CalendarTestView {
    Entity<CalendarState> calendar;
    bool themed = false;
    bool yearFirst = false;
    ToggleOrder* order = nullptr;

    static El* Render(CalendarTestView* self, Ctx* cx) {
        if (self->themed) {
            return component::Calendar::New(cx, self->calendar)->IntoEl();
        }
        if (self->order) {
            self->order->count = 0;
        }
        Calendar* calendar =
            Calendar::New(cx, StrL("calendar"), self->calendar);
        if (self->yearFirst) {
            calendar->YearFirst(true);
        }
        if (self->order) {
            calendar->Item(&ToggleOrder::Item, self->order);
        }
        return calendar->IntoEl();
    }
};

// calendar.rs today_follows_the_system_clock.
static void TodayFollowsTheSystemClock() {
    App* app = TestAppNew();
    auto entity = EntityNew<CalendarTestView>(app);
    Ctx cx = {app, nullptr, nullptr, entity.id};
    auto calendar = CalendarStateNew(&cx);
    entity.Get(app)->calendar = calendar;
    TestWindowOpen(app, entity, 400, 320);

    int64_t before = DatePickerDateKey(DateToday());
    int64_t today = DatePickerDateKey(calendar.Get(app)->Today());
    int64_t after = DatePickerDateKey(DateToday());
    utassert(today == before || today == after);
    TestAppFree(app);
}

static LocalDate DateAtOffsetMinutes(int minutes) {
    time_t now = time(nullptr);
    int64_t shifted = (int64_t)now + (int64_t)minutes * 60;
    time_t stamp = (time_t)shifted;
    struct tm* gt = gmtime(&stamp);
    LocalDate out;
    if (!gt) {
        return out;
    }
    out.year = gt->tm_year + 1900;
    out.month = gt->tm_mon + 1;
    out.day = gt->tm_mday;
    return out;
}

static bool DateIsEither(LocalDate today, LocalDate before, LocalDate after) {
    int64_t key = DatePickerDateKey(today);
    return key == DatePickerDateKey(before) || key == DatePickerDateKey(after);
}

// calendar.rs today_follows_the_time_zone. Offsets are minutes east of UTC.
static void TodayFollowsTheTimeZone() {
    App* app = TestAppNew();
    auto entity = EntityNew<CalendarTestView>(app);
    Ctx cx = {app, nullptr, nullptr, entity.id};
    auto calendar = CalendarStateNew(&cx);
    CalendarState* state = calendar.Get(app);
    int offsets[] = {14 * 60, -12 * 60};
    LocalDate days[2];
    for (int i = 0; i < 2; i++) {
        LocalDate before = DateAtOffsetMinutes(offsets[i]);
        CalendarStateSetTimeZone(state, true, offsets[i], &cx);
        LocalDate today = state->Today();
        LocalDate after = DateAtOffsetMinutes(offsets[i]);
        utassert(DateIsEither(today, before, after));
        days[i] = today;
    }
    utassert(DatePickerDateKey(days[0]) != DatePickerDateKey(days[1]));

    CalendarStateSetTimeZone(state, false, 0, &cx);
    int64_t before = DatePickerDateKey(DateToday());
    int64_t today = DatePickerDateKey(state->Today());
    int64_t after = DatePickerDateKey(DateToday());
    utassert(today == before || today == after);
    TestAppFree(app);
}

// calendar.rs a_new_today_moves_only_a_calendar_with_no_date.
static void ANewTodayMovesOnlyACalendarWithNoDate() {
    App* app = TestAppNew();
    auto entity = EntityNew<CalendarTestView>(app);
    Ctx cx = {app, nullptr, nullptr, entity.id};
    CalendarState* s = CalendarStateNew(&cx).Get(app);
    LocalDate before = CalDate(2026, 12, 31);
    LocalDate after = CalDate(2027, 1, 1);
    s->currentYear = 2026;
    s->currentMonth = 12;
    CalendarStateFollowToday(s, before, after);
    utassert(s->currentYear == 2027 && s->currentMonth == 1);

    s->currentYear = 2026;
    s->currentMonth = 6;
    CalendarStateFollowToday(s, before, after);
    utassert(s->currentYear == 2026 && s->currentMonth == 6);

    utassert(CalendarStateApplyDate(s, Date::Single(CalDate(2026, 12, 10))));
    CalendarStateFollowToday(s, before, after);
    utassert(s->currentYear == 2026 && s->currentMonth == 12);
    TestAppFree(app);
}

static void DateAndMatcherRetainTheirPayloadSemantics() {
    Date empty = Date::Single();
    Date single = Date::Single(CalDate(2025, 4, 4));
    Date partial = Date::Range(CalDate(2025, 4, 4));
    Date range = Date::Range(CalDate(2025, 4, 4), CalDate(2025, 4, 8));
    utassert(!empty.IsSome() && !empty.IsComplete());
    utassert(single.IsSome() && single.IsComplete() && single.IsSingle());
    utassert(partial.IsSome() && !partial.IsComplete());
    utassert(range.IsComplete() && !range.IsSingle());
    utassert(range.IsActive(CalDate(2025, 4, 4)));
    utassert(range.IsActive(CalDate(2025, 4, 8)));
    utassert(range.IsInRange(CalDate(2025, 4, 6)));
    utassert(!range.IsInRange(CalDate(2025, 4, 9)));

    Matcher custom = DateMatcherCustom(&BlocksFourth);
    // Matcher::is_match ignores incomplete ranges, but checks either endpoint
    // of a complete one.
    utassert(!MatcherMatches(custom, partial));
    utassert(MatcherMatches(custom, range));
    utassert(DateMatcherMatches(custom, CalDate(2025, 5, 4)));
}

namespace {
struct CalendarSink {
    int events = 0;
    Date last = {};

    static void OnSelected(CalendarSink* self, Ctx*, const CalendarEvent* ev) {
        self->events++;
        self->last = ev->date;
    }
};

struct WeekdayLabels {
    int values[7] = {};
    int count = 0;
};
} // namespace

// calendar.rs calendar_keyboard_moves_pages_and_selects.
static void CalendarKeyboardMovesPagesAndSelects() {
    App* app = TestAppNew();
    auto entity = EntityNew<CalendarTestView>(app);
    Ctx cx = {app, nullptr, nullptr, entity.id};
    auto calendar = CalendarStateNew(&cx, Date::Single(CalDate(2026, 1, 30)));
    entity.Get(app)->calendar = calendar;
    auto sink = EntityNewState<CalendarSink>(app);
    SubscribeTo(app, calendar, sink, &CalendarSink::OnSelected);
    Window* win = TestWindowOpen(app, entity, 400, 320);
    CalendarState* state = calendar.Get(app);
    TestFocus(win, state->focus);

    TestSimulateKeystrokes(win, "right right");
    utassert(DatePickerDateKey(state->focusedDay) == 20260201);
    utassert(state->currentYear == 2026 && state->currentMonth == 2);
    TestSimulateKeystrokes(win, "up");
    utassert(DatePickerDateKey(state->focusedDay) == 20260125);
    TestSimulateKeystrokes(win, "pagedown");
    utassert(DatePickerDateKey(state->focusedDay) == 20260225);
    TestSimulateKeystrokes(win, "shift-pageup");
    utassert(DatePickerDateKey(state->focusedDay) == 20250225);
    TestSimulateKeystrokes(win, "home");
    utassert(DatePickerDateKey(state->focusedDay) == 20250223);
    TestSimulateKeystrokes(win, "end");
    utassert(DatePickerDateKey(state->focusedDay) == 20250301);
    TestSimulateKeystrokes(win, "enter");
    utassert(state->date.IsSingle() && state->date
                                           .IsActive(CalDate(2025, 3, 1)));
    utassert(sink.Get(app)->events == 1);
    utassert(sink.Get(app)->last.IsActive(CalDate(2025, 3, 1)));

    TestSimulateKeystrokes(win, "a");
    utassert(!WindowDefaultPrevented(win));
    TestSimulateKeystrokes(win, "ctrl-right");
    utassert(DatePickerDateKey(state->focusedDay) == 20250301);
    state->view = CalendarView::Month;
    TestDraw(win);
    TestSimulateKeystrokes(win, "right");
    utassert(!WindowDefaultPrevented(win));
    utassert(DatePickerDateKey(state->focusedDay) == 20250301);

    component::Init(app);
    entity.Get(app)->themed = true;
    state->view = CalendarView::Day;
    TestDraw(win);
    FocusHandle prev = {HashClickId(StrL("cal-prev"))};
    TestFocus(win, prev);
    TestSimulateKeystrokes(win, "enter");
    WindowKeyUp(win, KeyReturn, false, false, false, false, false);
    utassert(state->currentYear == 2025 && state->currentMonth == 2);
    utassert(sink.Get(app)->events == 1);

    TestAppFree(app);
}

// calendar.rs calendar_arrow_keys_follow_the_mirrored_week_in_rtl.
static void CalendarArrowKeysFollowTheMirroredWeekInRtl() {
    App* app = TestAppNew();
    LayoutDirectionSetGlobal(app, LayoutDirection::Rtl);
    auto entity = EntityNew<CalendarTestView>(app);
    Ctx cx = {app, nullptr, nullptr, entity.id};
    auto calendar = CalendarStateNew(&cx, Date::Single(CalDate(2026, 1, 15)));
    entity.Get(app)->calendar = calendar;
    Window* win = TestWindowOpen(app, entity, 400, 320);
    CalendarState* state = calendar.Get(app);
    TestFocus(win, state->focus);
    // The week runs right to left, so the next day is on the left.
    TestSimulateKeystrokes(win, "left");
    utassert(DatePickerDateKey(state->focusedDay) == 20260116);
    TestSimulateKeystrokes(win, "right right");
    utassert(DatePickerDateKey(state->focusedDay) == 20260114);
    // Home and End still go to the week's first and last day.
    TestSimulateKeystrokes(win, "home");
    utassert(DatePickerDateKey(state->focusedDay) == 20260111);
    TestSimulateKeystrokes(win, "end");
    utassert(DatePickerDateKey(state->focusedDay) == 20260117);
    TestAppFree(app);
}

// calendar.rs
// calendar_keyboard_starts_from_the_selected_day_after_the_view_moves.
static void CalendarKeyboardStartsFromTheSelectedDayAfterTheViewMoves() {
    App* app = TestAppNew();
    auto entity = EntityNew<CalendarTestView>(app);
    Ctx cx = {app, nullptr, nullptr, entity.id};
    auto calendar = CalendarStateNew(&cx, Date::Single(CalDate(2026, 1, 15)));
    entity.Get(app)->calendar = calendar;
    Window* win = TestWindowOpen(app, entity, 400, 320);
    CalendarState* state = calendar.Get(app);
    TestFocus(win, state->focus);
    TestSimulateKeystrokes(win, "right");
    utassert(DatePickerDateKey(state->focusedDay) == 20260116);

    // The app selects a day in another month: the view follows it, and the
    // keyboard starts from it, not from the 1st.
    CalendarStateApplyDate(state, Date::Single(CalDate(2026, 3, 10)));
    utassert(state->currentMonth == 3);
    TestDraw(win);
    TestSimulateKeystrokes(win, "right");
    utassert(DatePickerDateKey(state->focusedDay) == 20260311);
    TestAppFree(app);
}

static Str CaptureWeekday(void* user, Ctx*, CalendarItemKind kind, int value) {
    WeekdayLabels* labels = (WeekdayLabels*)user;
    if (kind == CalendarItemKind::Weekday && labels->count < 7) {
        labels->values[labels->count++] = value;
    }
    return {};
}

static void RetainedStateOwnsSelectionEventsAndRendering() {
    App app = {};
    Window* win = new Window();
    win->app = &app;
    Arena* a = ArenaNew();
    Ctx cx = {&app, win, a, {}};

    Entity<CalendarState> calendar = CalendarStateNew(&cx, Date::Range());
    Entity<CalendarSink> sink = EntityNewState<CalendarSink>(&app);
    SubscribeTo(&app, calendar, sink, &CalendarSink::OnSelected);
    CalendarState* state = calendar.Get(&app);
    utassert(state && state->focus.id != 0);
    utassert(state && state->self.id == calendar.id);

    bool first = CalendarStateSelectDate(state, CalDate(2025, 4, 4), &cx);
    utassert(!first && sink.Get(&app)->events == 0);
    bool second = CalendarStateSelectDate(state, CalDate(2025, 4, 8), &cx);
    utassert(second && sink.Get(&app)->events == 1);
    utassert(sink.Get(&app)->last.IsComplete());

    CalendarStateSetDisabledMatcher(state, DateMatcherCustom(&BlocksFourth));
    CalendarStateSetDate(state, Date::Single(CalDate(2025, 5, 4)), &cx);
    utassert(state->date.kind == DateKind::Range);

    CalendarStateSetDate(state, Date::Single(CalDate(2024, 8, 1)), &cx);
    WeekdayLabels labels;
    Style refined = {};
    refined.height = 333;
    El* root = Calendar::New(&cx, StrL("state-calendar"), calendar)
                   ->NumberOfMonths(2)
                   ->FirstDayOfWeek(1)
                   ->Label(&CaptureWeekday, &labels)
                   ->Refine(refined, StyleFieldHeight)
                   ->IntoEl();
    utassert(root && root->style.focusId == state->focus.id);
    utassert(root && root->style.height == 333);
    utassert(state->numberOfMonths == 2);
    utassert(labels.count == 7);
    // The callback records at most seven: Monday first, Sunday last.
    utassert(labels.values[0] == 1 && labels.values[6] == 0);

    ArenaDelete(a);
    delete win;
    EntityDropAll(&app);
}

// calendar.rs a_disabled_calendar_item_marks_its_node_disabled.
static void ADisabledCalendarItemMarksItsNodeDisabled() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<CalendarTestView>(app);
    Ctx cx = {app, nullptr, nullptr, entity.id};
    auto calendar = CalendarStateNew(&cx, Date::Single(CalDate(2026, 1, 1)));
    CalendarStateSetDisabledMatcher(calendar.Get(app),
                                    DateMatcherCustom(&BlocksFourth));
    auto* view = entity.Get(app);
    view->calendar = calendar;
    Window* win = TestWindowOpen(app, entity, 400, 320);

    for (bool themed : {false, true}) {
        view->themed = themed;
        TestDraw(win);
        for (bool disabled : {false, true}) {
            Str date = disabled ? StrL("2026-01-04") : StrL("2026-01-05");
            const AccessibilityNode* match = nullptr;
            for (const AccessibilityNode& node : win->accessibility) {
                if (StrEq(node.info.label, date)) {
                    match = &node;
                    break;
                }
            }
            utassert(match && match->info.role == AccessibilityRole::Button);
            bool isDisabled = match && match->info.disabled != 0u;
            utassert(isDisabled == disabled);
            bool canActivate =
                match && (match->actions & AccessibilityActionDefault) != 0u;
            utassert(canActivate != disabled);
        }
    }
    TestAppFree(app);
}

struct CalendarLimitView {
    Entity<CalendarState> calendar;
    El* root = nullptr;

    static El* Render(CalendarLimitView* self, Ctx* cx) {
        self->root = Calendar::New(cx, StrL("calendar"), self->calendar)
                         ->IntoEl();
        return self->root;
    }
};

static int CountIdPrefix(El* el, Str prefix) {
    if (!el) {
        return 0;
    }
    int n = el->id.s && StrStartsWith(el->id, prefix) ? 1 : 0;
    for (El* child = el->first; child; child = child->next) {
        n += CountIdPrefix(child, prefix);
    }
    return n;
}

// calendar.rs months_at_the_date_limits_render_without_panicking.
static void MonthsAtTheDateLimitsDrawNoGridOutsideTheRange() {
    App* app = TestAppNew();
    auto entity = EntityNew<CalendarLimitView>(app);
    Ctx cx = {app, nullptr, nullptr, entity.id};
    auto calendar = CalendarStateNew(&cx, Date::Single(CalDate(9999, 12, 31)));
    CalendarState* state = calendar.Get(app);
    state->numberOfMonths = 2;
    entity.Get(app)->calendar = calendar;
    Window* win = TestWindowOpen(app, entity, 800, 480);
    TestDraw(win);

    El* root = entity.Get(app)->root;
    for (int day = 1; day <= 31; day++) {
        TempStr id = fmt("date-9999-12-%02d", day);
        utassert(CountIdPrefix(root, id) == 1);
    }
    utassert(CountIdPrefix(root, StrL("date-10000-")) == 0);

    state->numberOfMonths = 1;
    CalendarNextMonth(state);
    Notify(&cx);
    TestDraw(win);
    utassert(CountIdPrefix(entity.Get(app)->root, StrL("date-")) == 0);

    CalendarStateSetDate(state, Date::Single(CalDate(-9999, 1, 1)), &cx);
    TestDraw(win);
    root = entity.Get(app)->root;
    for (int day = 1; day <= 31; day++) {
        TempStr id = fmt("date--9999-01-%02d", day);
        utassert(CountIdPrefix(root, id) == 1);
    }
    utassert(CountIdPrefix(root, StrL("date--10000-")) == 0);
    TestAppFree(app);
}

// calendar.rs year_first_puts_the_year_toggle_before_the_month_toggle.
static void YearFirstPutsTheYearToggleBeforeTheMonthToggle() {
    for (int pass = 0; pass < 2; pass++) {
        App* app = TestAppNew();
        auto entity = EntityNew<CalendarTestView>(app);
        Ctx cx = {app, nullptr, nullptr, entity.id};
        CalendarTestView* view = entity.Get(app);
        view->calendar = CalendarStateNew(&cx);
        view->yearFirst = pass == 1;
        ToggleOrder order;
        view->order = &order;
        Window* win = TestWindowOpen(app, entity, 400, 320);
        TestDraw(win);
        utassert(order.count == 2);
        if (view->yearFirst) {
            utassert(order.kinds[0] == CalendarItemKind::YearToggle &&
                     order.kinds[1] == CalendarItemKind::MonthToggle);
        } else {
            utassert(order.kinds[0] == CalendarItemKind::MonthToggle &&
                     order.kinds[1] == CalendarItemKind::YearToggle);
        }
        TestAppFree(app);
    }
}

// component calendar.rs year_first_follows_the_locale.
static void YearFirstFollowsTheLocale() {
    const char* first[] = {"ja", "ko", "zh-CN", "zh-HK", "zh-TW"};
    for (int i = 0; i < 5; i++) {
        utassert(component::LocaleSet(Str(first[i])));
        utassert(StrEq(component::Tr("Calendar.year_first"), StrL("true")));
    }
    const char* monthFirst[] = {"en", "fr", "ru"};
    for (int i = 0; i < 3; i++) {
        utassert(component::LocaleSet(Str(monthFirst[i])));
        utassert(StrEq(component::Tr("Calendar.year_first"), StrL("false")));
    }
    component::LocaleSet(StrL("en"));
}

void TestCalendar() {
    TestSuite("calendar");
    SteppingAMonthCarriesIntoTheYear();
    TheYearGridPagesAndStopsAtItsEnds();
    YearViewOpensOnThePageOfTheShownYear();
    TheGridStartsOnTheWeekAndRunsInWholeWeeks();
    TodayFollowsTheSystemClock();
    TodayFollowsTheTimeZone();
    ANewTodayMovesOnlyACalendarWithNoDate();
    CalendarKeyboardMovesPagesAndSelects();
    CalendarArrowKeysFollowTheMirroredWeekInRtl();
    CalendarKeyboardStartsFromTheSelectedDayAfterTheViewMoves();
    DateAndMatcherRetainTheirPayloadSemantics();
    RetainedStateOwnsSelectionEventsAndRendering();
    ADisabledCalendarItemMarksItsNodeDisabled();
    MonthsAtTheDateLimitsDrawNoGridOutsideTheRange();
    YearFirstPutsTheYearToggleBeforeTheMonthToggle();
    YearFirstFollowsTheLocale();
}
