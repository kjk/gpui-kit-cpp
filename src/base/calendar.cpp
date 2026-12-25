#include "base/calendar.h"
#include "base/layout_direction.h"
#include "base/date_picker.h"

#include <ctime>

namespace gpui {

static bool CalendarDateValid(LocalDate date) {
    return date.year != 0 && date.month != 0 && date.day != 0;
}

static int CalendarDateCompare(LocalDate a, LocalDate b) {
    int64_t ka = DatePickerDateKey(a);
    int64_t kb = DatePickerDateKey(b);
    return ka < kb ? -1 : (ka > kb ? 1 : 0);
}

Date Date::Single(LocalDate value) {
    Date out;
    out.kind = DateKind::Single;
    out.start = value;
    return out;
}

Date Date::Range(LocalDate start, LocalDate end) {
    Date out;
    out.kind = DateKind::Range;
    out.start = start;
    out.end = end;
    return out;
}

bool Date::IsSome() const {
    return CalendarDateValid(start);
}

bool Date::IsComplete() const {
    return CalendarDateValid(start) &&
           (kind == DateKind::Single || CalendarDateValid(end));
}

bool Date::IsActive(LocalDate value) const {
    return (CalendarDateValid(start) &&
            CalendarDateCompare(start, value) == 0) ||
           (kind == DateKind::Range && CalendarDateValid(end) &&
            CalendarDateCompare(end, value) == 0);
}

bool Date::IsInRange(LocalDate value) const {
    return kind == DateKind::Range && CalendarDateValid(start) &&
           CalendarDateValid(end) && CalendarDateCompare(start, value) <= 0 &&
           CalendarDateCompare(value, end) <= 0;
}

Matcher DateMatcherWeekdays(uint8_t weekdayMask) {
    Matcher matcher;
    matcher.kind = MatcherKind::DayOfWeek;
    matcher.weekdayMask = weekdayMask;
    return matcher;
}

Matcher DateMatcherInterval(LocalDate before, LocalDate after) {
    Matcher matcher;
    matcher.kind = MatcherKind::Interval;
    matcher.interval = {before, after};
    matcher.from = before;
    matcher.to = after;
    return matcher;
}

Matcher DateMatcherRange(LocalDate from, LocalDate to) {
    Matcher matcher;
    matcher.kind = MatcherKind::Range;
    matcher.range = {from, to};
    matcher.from = from;
    matcher.to = to;
    return matcher;
}

Matcher DateMatcherCustom(bool (*fn)(LocalDate date)) {
    Matcher matcher;
    matcher.kind = MatcherKind::Custom;
    matcher.custom = fn;
    return matcher;
}

bool DateMatcherMatches(const Matcher& matcher, LocalDate date) {
    switch (matcher.kind) {
        case MatcherKind::DayOfWeek:
            return (matcher.weekdayMask &
                    (1u << CalendarWeekday(date.year, date.month, date.day))) !=
                   0;
        case MatcherKind::Interval: {
            LocalDate before = CalendarDateValid(matcher.interval.before)
                                   ? matcher.interval.before
                                   : matcher.from;
            LocalDate after = CalendarDateValid(matcher.interval.after)
                                  ? matcher.interval.after
                                  : matcher.to;
            return (CalendarDateValid(before) &&
                    CalendarDateCompare(date, before) < 0) ||
                   (CalendarDateValid(after) &&
                    CalendarDateCompare(date, after) > 0);
        }
        case MatcherKind::Range: {
            LocalDate from = CalendarDateValid(matcher.range.from)
                                 ? matcher.range.from
                                 : matcher.from;
            LocalDate to = CalendarDateValid(matcher.range.to)
                               ? matcher.range.to
                               : matcher.to;
            return (!CalendarDateValid(from) ||
                    CalendarDateCompare(date, from) >= 0) &&
                   (!CalendarDateValid(to) ||
                    CalendarDateCompare(date, to) <= 0);
        }
        case MatcherKind::Custom:
            return matcher.custom && matcher.custom(date);
        case MatcherKind::None:
            return false;
    }
    return false;
}

bool MatcherMatches(const Matcher& matcher, Date date) {
    if (date.kind == DateKind::Single) {
        return CalendarDateValid(date.start) &&
               DateMatcherMatches(matcher, date.start);
    }
    // Matcher::is_match deliberately ignores an incomplete range upstream.
    return CalendarDateValid(date.start) && CalendarDateValid(date.end) &&
           (DateMatcherMatches(matcher, date.start) ||
            DateMatcherMatches(matcher, date.end));
}

// The page of years that holds the year being shown, or -1.
static int CalendarCurrentYearPage(const CalendarState* s) {
    if (s->currentYear < s->yearMin || s->currentYear >= s->yearMax) {
        return -1;
    }
    return (s->currentYear - s->yearMin) / 20;
}

void CalendarStateSetView(CalendarState* s, CalendarView view) {
    // Open the year grid on the page of the year being shown, which may have
    // moved since the range was set.
    if (view == CalendarView::Year) {
        int page = CalendarCurrentYearPage(s);
        if (page >= 0) {
            s->yearPage = page;
        }
    }
    s->view = view;
}

void CalendarStateSetYearRange(CalendarState* s, int minYear, int maxYear,
                               Ctx* cx) {
    if (!s) {
        return;
    }
    s->yearMin = minYear;
    s->yearMax = maxYear;
    int count = maxYear > minYear ? maxYear - minYear : 0;
    s->yearPageCount = (count + 19) / 20;
    if (s->yearPageCount == 0) {
        s->yearPage = 0;
        if (cx) {
            Notify(cx);
        }
        return;
    }
    int page = CalendarCurrentYearPage(s);
    s->yearPage = page < 0 ? 0 : page;
    if (cx) {
        Notify(cx);
    }
}

void CalendarStateInit(CalendarState* s, Ctx* cx, Date date) {
    if (!s) {
        return;
    }
    s->focus = FocusHandleNew(cx);
    LocalDate today = s->Today();
    s->currentYear = today.year;
    s->currentMonth = today.month;
    s->date = Date::Single();
    CalendarStateSetYearRange(s, today.year - 50, today.year + 50);
    CalendarStateApplyDate(s, date);
}

LocalDate CalendarState::Today() const {
    if (!timeZoneSet) {
        return DateToday();
    }
    time_t now = time(nullptr);
    int64_t shifted = (int64_t)now + (int64_t)timeZoneOffsetMinutes * 60;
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

void CalendarStateFollowToday(CalendarState* s, LocalDate before,
                              LocalDate after) {
    if (!s) {
        return;
    }
    bool showsBefore =
        s->currentYear == before.year && s->currentMonth == before.month;
    if (!CalendarDateValid(s->date.start) && showsBefore) {
        s->currentYear = after.year;
        s->currentMonth = after.month;
    }
}

void CalendarStateSetTimeZone(CalendarState* s, bool set, int offsetMinutes,
                              Ctx* cx) {
    if (!s) {
        return;
    }
    int stored = set ? offsetMinutes : 0;
    if (s->timeZoneSet == set && s->timeZoneOffsetMinutes == stored) {
        return;
    }
    LocalDate before = s->Today();
    s->timeZoneSet = set;
    s->timeZoneOffsetMinutes = stored;
    CalendarStateFollowToday(s, before, s->Today());
    if (cx) {
        Notify(cx);
    }
}

Entity<CalendarState> CalendarStateNew(Ctx* cx, Date date) {
    if (!cx || !cx->app) {
        return {};
    }
    Entity<CalendarState> out = EntityNewState<CalendarState>(cx->app);
    if (CalendarState* s = out.Get(cx)) {
        s->self = out;
        CalendarStateInit(s, cx, date);
    }
    return out;
}

bool CalendarStateApplyDate(CalendarState* s, Date date) {
    if (!s || MatcherMatches(s->disabledMatcher, date)) {
        return false;
    }
    s->date = date;
    if (CalendarDateValid(date.start)) {
        s->currentYear = date.start.year;
        s->currentMonth = date.start.month;
    }
    return true;
}

void CalendarStateSetDate(CalendarState* s, Date date, Ctx* cx, bool emit) {
    if (!CalendarStateApplyDate(s, date)) {
        return;
    }
    if (emit && cx && s->self.IsValid()) {
        CalendarEvent event = {CalendarEventKind::Selected, s->date};
        EntityEmit(cx->app, cx->win, s->self, &event);
    }
    if (cx) {
        Notify(cx);
    }
}

bool CalendarStateSelectDate(CalendarState* s, LocalDate value, Ctx* cx,
                             bool emit) {
    if (!s || DateMatcherMatches(s->disabledMatcher, value)) {
        if (cx) {
            Notify(cx);
        }
        return false;
    }
    Date next;
    if (s->date.kind == DateKind::Single) {
        next = Date::Single(value);
    } else if (!CalendarDateValid(s->date.start) ||
               CalendarDateValid(s->date.end) ||
               CalendarDateCompare(value, s->date.start) < 0) {
        next = Date::Range(value, {});
    } else {
        next = Date::Range(s->date.start, value);
    }
    CalendarStateApplyDate(s, next);
    bool complete = s->date.IsComplete();
    if (complete && emit && cx && s->self.IsValid()) {
        CalendarEvent event = {CalendarEventKind::Selected, s->date};
        EntityEmit(cx->app, cx->win, s->self, &event);
    }
    if (cx) {
        Notify(cx);
    }
    return complete;
}

void CalendarStateSetDisabledMatcher(CalendarState* s, Matcher matcher,
                                     Ctx* cx) {
    if (!s) {
        return;
    }
    s->disabledMatcher = matcher;
    if (cx) {
        Notify(cx);
    }
}

void CalendarPrevMonth(CalendarState* s) {
    if (s->currentMonth == 1) {
        s->currentYear--;
        s->currentMonth = 12;
    } else {
        s->currentMonth--;
    }
}

void CalendarNextMonth(CalendarState* s) {
    if (s->currentMonth == 12) {
        s->currentYear++;
        s->currentMonth = 1;
    } else {
        s->currentMonth++;
    }
}

bool CalendarHasPrevYearPage(const CalendarState* s) {
    return s->yearPage > 0;
}

bool CalendarHasNextYearPage(const CalendarState* s) {
    return s->yearPage < s->yearPageCount - 1;
}

bool CalendarPrevYearPage(CalendarState* s) {
    if (!CalendarHasPrevYearPage(s)) {
        return false;
    }
    s->yearPage--;
    return true;
}

bool CalendarNextYearPage(CalendarState* s) {
    if (!CalendarHasNextYearPage(s)) {
        return false;
    }
    s->yearPage++;
    return true;
}

static bool CalendarDayIsVisible(const CalendarState* state, LocalDate day) {
    int64_t offset = ((int64_t)day.year - state->currentYear) * 12 + day.month -
                     state->currentMonth;
    return offset >= 0 && offset < std::max(1, state->numberOfMonths);
}

static bool CalendarKeyboardDateValid(LocalDate date) {
    // The existing DatePicker date key supports positive years. Jiff bounds
    // its civil years at 9999.
    return date.year >= 1 && date.year <= 9999 && date.month >= 1 &&
           date.month <= 12 && date.day >= 1 &&
           date.day <= CalendarDaysInMonth(date.year, date.month);
}

static LocalDate CalendarKeyboardDay(const CalendarState* state) {
    // Each candidate has to be on the visible page, so a moved-to day the
    // view has since paged away from gives way to the selected day.
    const LocalDate candidates[] = {state->focusedDay, state->date.start,
                                    state->Today()};
    for (const LocalDate& day : candidates) {
        if (CalendarKeyboardDateValid(day) &&
            CalendarDayIsVisible(state, day)) {
            return day;
        }
    }
    LocalDate first = {state->currentYear, state->currentMonth, 1};
    return CalendarKeyboardDateValid(first) ? first : state->Today();
}

// Grid and keyboard movement step over civil dates, which can fall outside
// the range of mktime or on a day skipped by a local time-zone transition.
static LocalDate CalendarShiftDays(LocalDate date, int days) {
    date.day += days;
    int count = CalendarDaysInMonth(date.year, date.month);
    if (date.day < 1) {
        CalendarOffsetMonth(date.year, date.month, -1, &date.year, &date.month);
        date.day += CalendarDaysInMonth(date.year, date.month);
    } else if (date.day > count) {
        CalendarOffsetMonth(date.year, date.month, 1, &date.year, &date.month);
        date.day -= count;
    }
    return date;
}

static LocalDate CalendarShiftMonths(LocalDate date, int months) {
    CalendarOffsetMonth(date.year, date.month, months, &date.year, &date.month);
    date.day = std::min(date.day, CalendarDaysInMonth(date.year, date.month));
    return date;
}

static LocalDate CalendarNavigationDay(LocalDate day, const KeyEvent* ev,
                                       int firstDayOfWeek, bool rtl) {
    switch (ev->vk) {
        // The week rows run right to left in RTL, so the next day is on the
        // left.
        case KeyLeft:
            return CalendarShiftDays(day, rtl ? 1 : -1);
        case KeyRight:
            return CalendarShiftDays(day, rtl ? -1 : 1);
        case KeyUp:
            return CalendarShiftDays(day, -7);
        case KeyDown:
            return CalendarShiftDays(day, 7);
        case KeyHome:
        case KeyEnd: {
            int offset = CalendarGridOffset(
                CalendarWeekday(day.year, day.month, day.day) - firstDayOfWeek);
            return CalendarShiftDays(day, (ev->vk == KeyEnd ? 6 : 0) - offset);
        }
        case KeyPageUp:
            return CalendarShiftMonths(day, ev->shift ? -12 : -1);
        case KeyPageDown:
            return CalendarShiftMonths(day, ev->shift ? 12 : 1);
        default:
            return {};
    }
}

static void OnCalendarKeyDown(CalendarState* state, Ctx* cx, const KeyEvent* ev,
                              int64_t firstDayOfWeek) {
    // A themed navigation arrow can keep its own keyboard activation.
    if (state->view != CalendarView::Day ||
        !FocusHandleIsFocused(cx->win, state->focus) ||
        WindowDefaultPrevented(cx->win) || ev->imeInProgress || ev->ctrl ||
        ev->alt || ev->platform) {
        return;
    }
    LocalDate day = CalendarKeyboardDay(state);
    if (!CalendarKeyboardDateValid(day)) {
        return;
    }
    if (ev->vk == KeyReturn || ev->vk == KeySpace) {
        state->focusedDay = day;
        CalendarStateSelectDate(state, day, cx);
    } else {
        LocalDate target = CalendarNavigationDay(day, ev, (int)firstDayOfWeek,
                                                 LayoutIsRtl(cx->app));
        if (!CalendarKeyboardDateValid(target)) {
            return;
        }
        state->focusedDay = target;
        if (!CalendarDayIsVisible(state, target)) {
            state->currentYear = target.year;
            state->currentMonth = target.month;
        }
        Notify(cx);
    }
    WindowPreventDefault(cx);
    const_cast<KeyEvent*>(ev)->propagate = false;
}

void CalendarState::OnDate(CalendarState* self, Ctx* cx, const ClickEvent*,
                           int64_t dateKey) {
    CalendarStateSelectDate(self, DatePickerDateFromKey(dateKey), cx, true);
}

void CalendarState::OnPrev(CalendarState* self, Ctx* cx, const ClickEvent*) {
    if (self->view == CalendarView::Day) {
        CalendarPrevMonth(self);
    } else if (self->view == CalendarView::Year) {
        CalendarPrevYearPage(self);
    }
    Notify(cx);
}

void CalendarState::OnNext(CalendarState* self, Ctx* cx, const ClickEvent*) {
    if (self->view == CalendarView::Day) {
        CalendarNextMonth(self);
    } else if (self->view == CalendarView::Year) {
        CalendarNextYearPage(self);
    }
    Notify(cx);
}

void CalendarState::OnMonthToggle(CalendarState* self, Ctx* cx,
                                  const ClickEvent*) {
    self->view = self->view == CalendarView::Month ? CalendarView::Day
                                                   : CalendarView::Month;
    Notify(cx);
}

void CalendarState::OnYearToggle(CalendarState* self, Ctx* cx,
                                 const ClickEvent*) {
    CalendarStateSetView(self, self->view == CalendarView::Year
                                   ? CalendarView::Day
                                   : CalendarView::Year);
    Notify(cx);
}

void CalendarState::OnMonth(CalendarState* self, Ctx* cx, const ClickEvent*,
                            int64_t month) {
    self->currentMonth = (int)month;
    self->view = CalendarView::Day;
    Notify(cx);
}

void CalendarState::OnYear(CalendarState* self, Ctx* cx, const ClickEvent*,
                           int64_t year) {
    self->currentYear = (int)year;
    self->view = CalendarView::Day;
    Notify(cx);
}

int CalendarGridOffset(int firstWeekday) {
    // Rust: (weekday - first_day + 7) % 7, with Sunday as first_day.
    return ((firstWeekday % 7) + 7) % 7;
}

int CalendarGridCells(int offset, int daysInMonth) {
    int span = offset + daysInMonth;
    if (span <= 0) {
        return 0;
    }
    return ((span + 6) / 7) * 7;
}

static Str DefaultCalendarLabel(void*, Ctx* cx, CalendarItemKind kind,
                                int value) {
    if (kind == CalendarItemKind::Previous) {
        return StrL("‹");
    }
    if (kind == CalendarItemKind::Next) {
        return StrL("›");
    }
    return StrDup(cx->a, fmt("%d", value));
}

Calendar* Calendar::New(Ctx* cx, Str id, Entity<CalendarState> state) {
    if (!cx || !cx->a) {
        return nullptr;
    }
    Calendar* out = ArenaNew<Calendar>(cx->a);
    out->a = cx->a;
    out->cx = cx;
    out->id = id;
    out->state = state;
    out->opts.label = &DefaultCalendarLabel;
    return out;
}

Calendar* Calendar::NumberOfMonths(int count) {
    opts.numberOfMonths = std::max(1, count);
    return this;
}

Calendar* Calendar::FirstDayOfWeek(int weekday) {
    opts.firstDayOfWeek = ((weekday % 7) + 7) % 7;
    return this;
}

Calendar* Calendar::YearFirst(bool yearFirst) {
    opts.yearFirst = yearFirst;
    return this;
}

Calendar* Calendar::Item(CalendarItemFn fn, void* user) {
    opts.item = fn;
    opts.user = user;
    return this;
}

Calendar* Calendar::Label(CalendarLabelFn fn, void* user) {
    opts.label = fn;
    opts.labelUser = user;
    return this;
}

Calendar* Calendar::Refine(const Style& v, uint32_t fields) {
    StyleApplyFields(&style, v, fields);
    styleSet |= fields;
    return this;
}

El* Calendar::IntoEl() {
    CalendarState* s = state.Get(cx);
    if (!s) {
        return Div(a)->Id(id);
    }
    s->self = state;
    s->numberOfMonths = std::max(1, opts.numberOfMonths);
    CalendarOpts o = opts;
    o.year = s->currentYear;
    o.month = s->currentMonth;
    o.numberOfMonths = s->numberOfMonths;
    o.view = s->view;
    o.selected = s->date.start;
    o.rangeEnd = s->date.kind == DateKind::Range ? s->date.end : LocalDate{};
    if (o.view == CalendarView::Day) o.today = s->Today();
    o.disabledMatcher = s->disabledMatcher;
    o.yearMin = s->yearMin;
    o.yearMax = s->yearMax;
    o.yearPageStart = s->yearMin + s->yearPage * 20;
    o.onDate = ListenTo(state, &CalendarState::OnDate);
    o.onPrev = ListenTo(state, &CalendarState::OnPrev);
    o.onNext = ListenTo(state, &CalendarState::OnNext);
    o.onMonthToggle = ListenTo(state, &CalendarState::OnMonthToggle);
    o.onYearToggle = ListenTo(state, &CalendarState::OnYearToggle);
    o.onMonth = ListenTo(state, &CalendarState::OnMonth);
    o.onYear = ListenTo(state, &CalendarState::OnYear);
    El* root = Calendar::New(cx, id, o)->TrackFocus(s->focus)->OnKeyDown(
        ListenTo(state, &OnCalendarKeyDown, o.firstDayOfWeek));
    StyleApplyFields(&root->style, style, styleSet);
    return root;
}

El* Calendar::New(Ctx* cx, Str id) {
    Arena* a = cx->a;
    return Div(a)->Id(id);
}

// Sakamoto: 0 = Sunday. The grid starts on the weekday the 1st falls on and
// fills the flanks with the neighbouring months.
int CalendarWeekday(int year, int month, int day) {
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (month < 3) {
        year -= 1;
    }
    return (year + year / 4 - year / 100 + year / 400 + t[month - 1] + day) % 7;
}

int CalendarDaysInMonth(int year, int month) {
    static const int k[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month == 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) {
        return 29;
    }
    return k[month];
}

void CalendarOffsetMonth(int year, int month, int offset, int* outYear,
                         int* outMonth) {
    int value = month - 1 + offset;
    *outYear = year + value / 12;
    *outMonth = value % 12 + 1;
    if (*outMonth <= 0) {
        *outMonth += 12;
        --*outYear;
    }
}

static bool CalSameDate(LocalDate a, LocalDate b) {
    return a.year == b.year && a.month == b.month && a.day == b.day;
}

static bool CalAtOrBefore(LocalDate a, LocalDate b) {
    return DatePickerDateKey(a) <= DatePickerDateKey(b);
}

// One slot: built here, decorated by the caller, and what comes back is what
// goes in the grid.
static El* CalSlot(Ctx* cx, const CalendarOpts& o, Str id,
                   const CalendarItemState& st, Listener onClick,
                   Str ariaLabel = {}) {
    // The disabled flag must be on a semantic node even when the item has
    // no click handler, such as a date excluded by the matcher.
    AccessibilityRole role = AccessibilityRole::Label;
    if (st.kind == CalendarItemKind::Weekday) {
        role = AccessibilityRole::ColumnHeader;
    } else if (id.s || st.disabled) {
        role = AccessibilityRole::Button;
    }
    El* item = CalendarItem::New(cx, id, onClick)
                   ->Role(role)
                   ->AriaDisabled(st.disabled);
    if (o.label) {
        Str label = o.label(o.labelUser, cx, st.kind, st.value);
        if (label.s) {
            item->Child(TextEl(cx->a, label));
            if (!ariaLabel.s) {
                ariaLabel = label;
            }
        }
    } else if (st.kind == CalendarItemKind::Previous ||
               st.kind == CalendarItemKind::Next) {
        // The themed arrows display icons in place of the default glyphs.
        ariaLabel = DefaultCalendarLabel(nullptr, cx, st.kind, st.value);
    }
    if (ariaLabel.s) {
        item->AriaLabel(ariaLabel);
    }
    if (!o.item) {
        return item;
    }
    El* built = o.item(o.user, cx, item, st);
    return built ? built : item;
}

// One month's grid: the seven weekday heads, then a row per week. It is a
// column of rows rather than one wrapping row, so seven is seven whatever
// width the panel is given.
static El* CalMonthGrid(Ctx* cx, const CalendarOpts& o, int year, int month) {
    Arena* a = cx->a;
    El* panel = Div(a)->FlexCol();
    El* header = Div(a)->FlexRowDir(cx->app);
    for (int i = 0; i < 7; i++) {
        CalendarItemState st;
        st.kind = CalendarItemKind::Weekday;
        st.value = (o.firstDayOfWeek + i) % 7;
        // calendar.rs: a weekday cell is muted and disabled, which is what
        // the design system reads to draw it in the faded muted ink.
        st.muted = true;
        st.disabled = true;
        header->Child(CalSlot(cx, o, {}, st, {})
                          ->W(o.cellSize)
                          ->H(o.cellSize)
                          ->ItemsCenter()
                          ->JustifyCenter());
    }
    panel->Child(header);

    // jiff's civil::Date covers years -9999 through 9999. A month outside
    // that has no days to draw; the weekday heads stay so the panel keeps
    // its shape. The first week of the earliest month clamps to 1 Jan
    // -9999 instead of stepping into the year before it.
    if (year < -9999 || year > 9999 || month < 1 || month > 12) {
        return panel;
    }
    int offset = (CalendarWeekday(year, month, 1) - o.firstDayOfWeek + 7) % 7;
    int cells = CalendarGridCells(offset, CalendarDaysInMonth(year, month));
    LocalDate minDate = {-9999, 1, 1};
    LocalDate maxDate = {9999, 12, 31};
    LocalDate date = CalendarShiftDays({year, month, 1}, -offset);
    if (DatePickerDateKey(date) < DatePickerDateKey(minDate)) {
        date = minDate;
    }
    El* week = nullptr;
    for (int i = 0; i < cells; i++, date = CalendarShiftDays(date, 1)) {
        if (DatePickerDateKey(date) > DatePickerDateKey(maxDate)) {
            break;
        }
        if (i % 7 == 0) {
            week = Div(a)->FlexRowDir(cx->app);
            panel->Child(week);
        }
        bool outside = date.month != month;
        CalendarItemState st;
        st.kind = CalendarItemKind::Day;
        st.value = date.day;
        st.date = date;
        st.disabled = DateMatcherMatches(o.disabledMatcher, date);
        st.muted = outside || st.disabled;
        st.active =
            CalSameDate(date, o.selected) || CalSameDate(date, o.rangeEnd);
        st.inRange = o.selected.day > 0 && o.rangeEnd.day > 0 &&
                     CalAtOrBefore(o.selected, date) &&
                     CalAtOrBefore(date, o.rangeEnd);
        st.today = CalSameDate(date, o.today);
        // A blocked day keeps its id and its place and takes no click, which
        // is the same bargain a disabled button strikes.
        Listener click = {};
        if (!st.disabled) {
            if (o.onDate.IsValid()) {
                click = ListenerArg(o.onDate, DatePickerDateKey(date));
            } else if (!outside && o.onDay.IsValid()) {
                click = ListenerArg(o.onDay, date.day);
            }
        }
        Str id = StrDup(
            a, fmt("date-%d-%02d-%02d", date.year, date.month, date.day));
        Str ariaLabel =
            StrDup(a, fmt("%04d-%02d-%02d", date.year, date.month, date.day));
        week->Child(CalSlot(cx, o, id, st, click, ariaLabel)
                        ->W(o.cellSize)
                        ->H(o.cellSize)
                        ->ItemsCenter()
                        ->JustifyCenter());
    }
    return panel;
}

El* Calendar::New(Ctx* cx, Str id, const CalendarOpts& o) {
    Arena* a = cx->a;
    El* root = New(cx, id)->FlexCol()->Gap(2);

    // The header: an arrow either side of the month and year the calendar is
    // looking at. An arrow that has nowhere to go is disabled rather than
    // absent, so the header keeps its shape.
    El* nav =
        Div(a)->FlexRowDir(cx->app)->W(kFill)->JustifyBetween()->ItemsCenter();
    bool canPrev =
        o.view == CalendarView::Day ||
        (o.view == CalendarView::Year && o.yearPageStart > o.yearMin);
    CalendarItemState prevSt;
    prevSt.kind = CalendarItemKind::Previous;
    prevSt.disabled = !canPrev;
    nav->Child(CalSlot(cx, o, canPrev ? StrL("cal-prev") : Str{}, prevSt,
                       canPrev ? o.onPrev : Listener{})
                   ->W(o.cellSize)
                   ->H(o.cellSize)
                   ->ItemsCenter()
                   ->JustifyCenter());

    El* labels = Div(a)->FlexRow()->Flex1()->ItemsCenter();
    for (int i = 0; i < o.numberOfMonths; i++) {
        int shownYear = 0, shownMonth = 0;
        CalendarOffsetMonth(o.year, o.month, i, &shownYear, &shownMonth);
        // One month is the pair of toggles that switch the grid below;
        // several are plain labels, since there is one grid per month and
        // nothing to switch.
        if (o.numberOfMonths == 1) {
            El* label = Div(a)
                            ->FlexRow()
                            ->H(o.cellSize)
                            ->Flex1()
                            ->Gap(16)
                            ->ItemsCenter()
                            ->JustifyCenter();
            // Built in header order: the item callback sees the year
            // first when the locale writes it that way.
            if (o.yearFirst) {
                CalendarItemState ySt;
                ySt.kind = CalendarItemKind::YearToggle;
                ySt.value = shownYear;
                ySt.active = o.view == CalendarView::Year;
                label->Child(
                    CalSlot(cx, o, StrL("cal-year-toggle"), ySt, o.onYearToggle)
                        ->H(o.cellSize)
                        ->PadX(8)
                        ->ItemsCenter());
            }
            CalendarItemState mSt;
            mSt.kind = CalendarItemKind::MonthToggle;
            mSt.value = shownMonth;
            mSt.active = o.view == CalendarView::Month;
            label->Child(
                CalSlot(cx, o, StrL("cal-month-toggle"), mSt, o.onMonthToggle)
                    ->H(o.cellSize)
                    ->PadX(8)
                    ->ItemsCenter());
            if (!o.yearFirst) {
                CalendarItemState ySt;
                ySt.kind = CalendarItemKind::YearToggle;
                ySt.value = shownYear;
                ySt.active = o.view == CalendarView::Year;
                label->Child(
                    CalSlot(cx, o, StrL("cal-year-toggle"), ySt, o.onYearToggle)
                        ->H(o.cellSize)
                        ->PadX(8)
                        ->ItemsCenter());
            }
            labels->Child(label);
        } else {
            // Several months: each title is one more child of the header's
            // justify_between row — a text_sm font_medium div holding a
            // v_flex().items_center() of the month and the year — so the
            // titles are spread across it between the arrows rather than
            // packed into a strip of their own.
            El* label = Div(a)->FlexCol()->ItemsCenter()->Font(14)->Medium();
            if (o.yearFirst) {
                CalendarItemState ySt;
                ySt.kind = CalendarItemKind::YearToggle;
                ySt.value = shownYear;
                label->Child(CalSlot(cx, o, {}, ySt, {}));
            }
            CalendarItemState mSt;
            mSt.kind = CalendarItemKind::MonthToggle;
            mSt.value = shownMonth;
            label->Child(CalSlot(cx, o, {}, mSt, {}));
            if (!o.yearFirst) {
                CalendarItemState ySt;
                ySt.kind = CalendarItemKind::YearToggle;
                ySt.value = shownYear;
                label->Child(CalSlot(cx, o, {}, ySt, {}));
            }
            nav->Child(label);
        }
    }
    if (o.numberOfMonths == 1) {
        nav->Child(labels);
    }

    bool canNext =
        o.view == CalendarView::Day ||
        (o.view == CalendarView::Year && o.yearPageStart + 20 < o.yearMax);
    CalendarItemState nextSt;
    nextSt.kind = CalendarItemKind::Next;
    nextSt.disabled = !canNext;
    nav->Child(CalSlot(cx, o, canNext ? StrL("cal-next") : Str{}, nextSt,
                       canNext ? o.onNext : Listener{})
                   ->W(o.cellSize)
                   ->H(o.cellSize)
                   ->ItemsCenter()
                   ->JustifyCenter());
    root->Child(nav);

    El* body = Div(a)->FlexRowDir(cx->app)->W(kFill);
    if (o.view == CalendarView::Day) {
        // `h_flex().justify_around()`: the months sit side by side with the
        // space shared out around them.
        body->JustifyAround();
        for (int i = 0; i < o.numberOfMonths; i++) {
            int shownYear = 0, shownMonth = 0;
            CalendarOffsetMonth(o.year, o.month, i, &shownYear, &shownMonth);
            body->Child(CalMonthGrid(cx, o, shownYear, shownMonth));
        }
    } else if (o.view == CalendarView::Month) {
        // `picker_grid_layout`: three columns, 4 between them, and a cell
        // that fills its column. There is no grid in this tree's style, so
        // the same shape is rows of three with the cells grown.
        body->FlexCol()->Gap(8);
        El* row = nullptr;
        for (int m = 1; m <= 12; m++) {
            if ((m - 1) % 3 == 0) {
                row = Div(a)->FlexRow()->W(kFill)->Gap(4);
                body->Child(row);
            }
            CalendarItemState st;
            st.kind = CalendarItemKind::Month;
            st.value = m;
            st.active = m == o.month;
            row->Child(CalSlot(cx, o, StrDup(a, fmt("calendar-month-%d", m)),
                               st, ListenerArg(o.onMonth, m))
                           ->Flex1()
                           ->H(o.cellSize)
                           ->ItemsCenter()
                           ->JustifyCenter());
        }
    } else {
        // Five columns for the years, on the same rule.
        body->FlexCol()->Gap(8);
        int minYear = o.yearMin ? o.yearMin : o.year - 50;
        int maxYear = o.yearMax ? o.yearMax : o.year + 50;
        int firstYear = o.yearPageStart ? o.yearPageStart : minYear;
        int last = firstYear + 20 < maxYear ? firstYear + 20 : maxYear;
        El* row = nullptr;
        int ix = 0;
        for (int y = firstYear; y < last; y++, ix++) {
            if (ix % 5 == 0) {
                row = Div(a)->FlexRow()->W(kFill)->Gap(4);
                body->Child(row);
            }
            CalendarItemState st;
            st.kind = CalendarItemKind::Year;
            st.value = y;
            st.active = y == o.year;
            row->Child(CalSlot(cx, o, StrDup(a, fmt("calendar-year-%d", y)), st,
                               ListenerArg(o.onYear, y))
                           ->Flex1()
                           ->H(o.cellSize)
                           ->ItemsCenter()
                           ->JustifyCenter());
        }
    }
    root->Child(body);
    return root;
}

El* CalendarItem::New(Ctx* cx, Str id, Listener onClick) {
    Arena* a = cx->a;
    El* e = Div(a);
    if (id.s) {
        e->PathClick(id);
    }
    if (onClick.IsValid()) {
        e->OnClick(onClick);
    }
    return e;
}
} // namespace gpui
