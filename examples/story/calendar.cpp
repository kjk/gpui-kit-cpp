#include "Story.h"

// calendar_story.rs holds three CalendarStates, one per section, so each
// navigates on its own. Each starts on the current month with nothing
// selected; the calendar marks today itself.
enum {
    CalSingle = 0,
    CalWide,
    CalDisabled,
    CalCount
};

struct CalendarStory {
    Entity<CalendarState> calendars[CalCount] = {};
    float wideScrollX = 0;
    static El* Render(CalendarStory* self, Ctx* cx);
};

static void ScrollWideCalendar(CalendarStory* self, Ctx* cx,
                               const ScrollEvent* ev) {
    self->wideScrollX = ev->offsetX;
    Notify(cx);
}

El* CalendarStory::Render(CalendarStory* self, Ctx* cx) {
    Arena* a = cx->a;
    if (!self->calendars[CalSingle].IsValid()) {
        for (auto& calendar : self->calendars) {
            calendar = CalendarStateNew(cx);
        }
        // Sunday, Wednesday and Saturday are never selectable.
        CalendarStateSetDisabledMatcher(
            self->calendars[CalDisabled].Get(cx),
            DateMatcherWeekdays((1u << 0) | (1u << 3) | (1u << 6)));
    }
    El* page = Div(a)->FlexCol()->Gap(12)->W(kFill);

    El* single = StorySection(cx, "Single month", "Single-date selection.");
    StorySectionBody(single)->W(512);
    StorySectionAdd(single,
                    component::Calendar::New(cx, self->calendars[CalSingle])
                        ->IntoEl());
    page->Child(single);

    // number_of_months(3): one calendar showing three months, not three
    // calendars each with their own header.
    El* multi =
        StorySection(cx, "Multiple months", "Three months shown together.");
    El* wide = component::Calendar::New(cx, self->calendars[CalWide])
                   ->NumberOfMonths(3)
                   ->IntoEl();
    El* content = Div(a)
                      ->W(kFill)
                      ->MinW(wide->style.width)
                      ->FlexRow()
                      ->JustifyCenter()
                      ->Child(wide->Shrink0());
    El* viewport = Div(a)->W(kFill)->MinW(0)->Child(content);
    StorySectionAdd(
        multi, component::ScrollableElement::OverflowXScrollbar(cx, viewport)
                   ->Id(StrL("calendar-multiple-months"))
                   ->ScrollX(self->wideScrollX)
                   ->OnScroll(Listen(cx, &ScrollWideCalendar))
                   ->IntoEl());
    page->Child(multi);

    El* dis =
        StorySection(cx, "Disabled dates", "Recurring unavailable weekdays.");
    StorySectionBody(dis)->W(512);
    StorySectionAdd(dis,
                    component::Calendar::New(cx, self->calendars[CalDisabled])
                        ->IntoEl());
    page->Child(dis);
    return page;
}

STORY_PAGE(StoryCalendar, CalendarStory);
