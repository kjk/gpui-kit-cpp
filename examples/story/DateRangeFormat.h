#ifndef STORY_DATE_RANGE_FORMAT_H_
#define STORY_DATE_RANGE_FORMAT_H_
/* format_date_range in stories/date_picker_story.rs: a date or a range the way
   the selected language writes it, with a month and year both ends share
   written once. A header of its own so the test beside the ported widget can
   read it. */

#include "gpui.h"

// The story's own date_picker keys, from crates/story/locales/ui.yml.
struct StoryDatePatterns {
    const char* locale;
    const char* date;
    const char* sameMonth;
    const char* range;
};

inline const StoryDatePatterns& StoryDatePatternsFor(gpui::Str locale) {
    static const StoryDatePatterns kPatterns[] = {
        {"en", "%{month} %{day}, %{year}",
         "%{month} %{start} to %{end}, %{year}", "%{start} to %{end}"},
        {"zh-CN", "%{year}年%{month}月%{day}日",
         "%{year}年%{month}月%{start}日至%{end}日", "%{start}至%{end}"},
        {"zh-HK", "%{year}年%{month}月%{day}日",
         "%{year}年%{month}月%{start}日至%{end}日", "%{start}至%{end}"},
        {"fr", "%{day} %{month} %{year}",
         "Du %{start} au %{end} %{month} %{year}", "Du %{start} au %{end}"},
    };
    for (const StoryDatePatterns& patterns : kPatterns) {
        if (gpui::StrEq(gpui::Str(patterns.locale), locale)) {
            return patterns;
        }
    }
    return kPatterns[0];
}

inline gpui::Str StoryDateMonth(gpui::Arena* a, gpui::LocalDate date,
                                gpui::Str locale) {
    using namespace gpui;
    if (StrEq(locale, StrL("fr"))) {
        // Reuse the catalogue's calendar labels, lowercase within a date.
        // Every French month starts with an ASCII letter.
        Str key =
            component::DatePickerFormatDate(a, StrL("Calendar.month.%B"), date);
        int column = component::LocaleIndex(locale);
        for (int i = 0; column >= 0 && i < component::LocaleRowCount(); i++) {
            const component::LocaleRow* row = component::LocaleRowAt(i);
            if (!StrEq(Str(row->key), key) || !row->values[column]) {
                continue;
            }
            Str month = StrDup(a, Str(row->values[column]));
            if (month.s[0] >= 'A' && month.s[0] <= 'Z') {
                month.s[0] = (char)(month.s[0] - 'A' + 'a');
            }
            return month;
        }
    }
    if (StrEq(locale, StrL("zh-CN")) || StrEq(locale, StrL("zh-HK"))) {
        return StrDup(a, fmt("%d", date.month));
    }
    return component::DatePickerFormatDate(a, StrL("%b"), date);
}

inline gpui::Str StoryDateDay(gpui::Arena* a, gpui::LocalDate date,
                              gpui::Str locale) {
    using namespace gpui;
    if (StrEq(locale, StrL("fr")) && date.day == 1) {
        return StrL("1er");
    }
    return StrDup(a, fmt("%d", date.day));
}

inline gpui::Str StoryFormatDateRange(gpui::Arena* a, gpui::Date value,
                                      gpui::Str locale) {
    using namespace gpui;
    if (!value.IsComplete()) {
        return {};
    }
    const StoryDatePatterns& patterns = StoryDatePatternsFor(locale);
    // A pattern is no key of the catalogue, so it stands for itself and only
    // its placeholders are filled in.
    auto date = [&](LocalDate day) {
        component::TrArg args[] = {
            {"month", StoryDateMonth(a, day, locale)},
            {"day", StoryDateDay(a, day, locale)},
            {"year", StrDup(a, fmt("%d", day.year))},
        };
        return StrDup(a, component::TrFmtTemp(patterns.date, args, 3));
    };
    LocalDate start = value.start;
    LocalDate end = value.end;
    if (value.kind == DateKind::Single ||
        (start.year == end.year && start.month == end.month &&
         start.day == end.day)) {
        return date(start);
    }
    if (start.year == end.year && start.month == end.month) {
        component::TrArg args[] = {
            {"month", StoryDateMonth(a, start, locale)},
            {"start", StoryDateDay(a, start, locale)},
            {"end", StoryDateDay(a, end, locale)},
            {"year", StrDup(a, fmt("%d", start.year))},
        };
        return StrDup(a, component::TrFmtTemp(patterns.sameMonth, args, 4));
    }
    component::TrArg args[] = {{"start", date(start)}, {"end", date(end)}};
    return StrDup(a, component::TrFmtTemp(patterns.range, args, 2));
}

#endif
