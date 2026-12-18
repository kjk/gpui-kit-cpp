#include "ui/i18n.h"
#include "base/layout_direction.h"
#include "ui/pagination.h"
#include "ui/button.h"
#include "ui/menu.h"

namespace gpui {

namespace component {

void PaginationMenuState::OnItem(PaginationMenuState* self, Ctx* cx,
                                 const ClickEvent* ev, int64_t ix) {
    if (!self->onChange.IsValid()) {
        return;
    }
    ListenerCall(
        cx->app, cx->win,
        ListenerFill(self->onChange, (int64_t)(self->firstPage + (int64_t)ix)),
        ev);
}

void PaginationEllipsisMenuPages(int64_t hiddenStart, int64_t hiddenEnd,
                                 int64_t currentPage, int64_t* start,
                                 int64_t* end) {
    if (hiddenEnd - hiddenStart <= kMaxEllipsisMenuPages) {
        *start = hiddenStart;
        *end = hiddenEnd;
    } else if (hiddenStart > currentPage) {
        *start = hiddenStart;
        *end = hiddenStart + kMaxEllipsisMenuPages;
    } else {
        *start = hiddenEnd - kMaxEllipsisMenuPages;
        *end = hiddenEnd;
    }
}

Pagination* Pagination::New(Ctx* cx, int64_t page, int64_t total) {
    Arena* a = cx->a;
    Pagination* p = ArenaNew<Pagination>(a);
    p->a = a;
    p->cx = cx;
    p->page = page;
    p->total = total;
    return p;
}
Pagination* Pagination::Id(Str s) {
    id = s;
    return this;
}
Pagination* Pagination::CurrentPage(int64_t value) {
    page = value < 1 ? 1 : value;
    return this;
}
Pagination* Pagination::TotalPages(int64_t value) {
    total = value < 1 ? 1 : value;
    if (page > total) {
        page = total;
    }
    return this;
}
Pagination* Pagination::VisiblePages(int64_t n) {
    visiblePages = n;
    return this;
}
Pagination* Pagination::Compact(bool v) {
    compact = v;
    return this;
}
Pagination* Pagination::Disabled(bool v) {
    disabled = v;
    return this;
}
Pagination* Pagination::WithSize(UiSize s) {
    size = s;
    return this;
}
Pagination* Pagination::OnChange(Listener fn) {
    onChange = fn;
    return this;
}

El* Pagination::IntoEl() {
    Str base = id.s ? id : StrL("pagination");
    // The row names itself, so everything built under it — the buttons, and
    // the state the ellipsis menus keep — is named by its place in the row.
    IdScope scope(cx, base);
    // gpui_base::PaginationState owns the clamping, the bounds and the
    // ellipsis window; this layer only paints what it is told.
    PaginationState st = PaginationStateNew(page, total);
    st.visiblePages = visiblePages;
    st.disabled = disabled;
    El* row = gpui::Pagination::New(cx, base)
                  ->FlexRowDir(cx->app)
                  // px_2 / py_2 / gap_1
                  ->PadX(Rems(cx, 0.5f))
                  ->PadY(Rems(cx, 0.5f))
                  ->Gap(Rems(cx, 0.25f))
                  ->ItemsCenter();
    // The nav buttons are ghost and compact; only the icon shows when compact.
    int64_t prevPage = PaginationPrevPage(&st);
    int64_t nextPage = PaginationNextPage(&st);
    bool hasPrev = prevPage != 0;
    bool hasNext = nextPage != 0;
    Button* prev = Button::New(cx, StrL("prev"))
                       ->Ghost()
                       ->Compact()
                       ->WithSize(size)
                       ->Disabled(disabled || !hasPrev);
    Button* next = Button::New(cx, StrL("next"))
                       ->Ghost()
                       ->Compact()
                       ->WithSize(size)
                       ->Disabled(disabled || !hasNext);
    if (compact) {
        prev->Icon(DirectionalChevron(cx->app, false));
        next->Icon(DirectionalChevron(cx->app, true));
    } else {
        // The nav content is a row of [label, icon], reversed for Previous:
        // the chevron leads the word going back and follows it going on.
        prev->Icon(DirectionalChevron(cx->app, false))
            ->Label(Tr("Pagination.previous"));
        next->Label(Tr("Pagination.next"))
            ->IconRight(DirectionalChevron(cx->app, true));
    }
    if (hasPrev && onChange.IsValid()) {
        prev->OnClick(ListenerArg(onChange, (int64_t)prevPage));
    }
    if (hasNext && onChange.IsValid()) {
        next->OnClick(ListenerArg(onChange, (int64_t)nextPage));
    }
    row->Child(prev->IntoEl());
    if (!compact) {
        int64_t visible = st.visiblePages < 5 ? 5 : st.visiblePages;
        int64_t wanted = visible + 2;
        // The buttons built: no more than the pages, nor than the window.
        int64_t buttons = st.totalPages < wanted ? st.totalPages : wanted;
        int cap = buttons > INT_MAX ? INT_MAX : (int)buttons;
        PaginationItem* items =
            (PaginationItem*)Alloc(a, (int)sizeof(PaginationItem) * cap);
        int n = PaginationItems(&st, items, cap);
        for (int i = 0; i < n; i++) {
            if (items[i].page == 0) {
                // The ellipsis is a dropdown over the pages it hid, so a jump
                // into the middle of a long run does not need the arrows.
                // The name keys three entities as well as naming an element,
                // and the scope above is what keeps two paginations on one
                // page from sharing them.
                Str menuId = StrDup(a, fmt("ellipsis-%d", i));
                El* trigger =
                    Button::New(cx, menuId)
                        ->Ghost()
                        ->Compact()
                        ->WithSize(size)
                        ->Disabled(disabled)
                        ->Icon(IconName::Ellipsis)
                        ->AccessibilityLabel(Tr("Pagination.more_pages"))
                        ->IntoEl();
                if (disabled || !onChange.IsValid()) {
                    row->Child(trigger);
                    continue;
                }
                PopupMenu* menu = PopupMenu::New(cx, menuId)
                                      ->MinW(55)
                                      ->MaxH(240)
                                      ->Scrollable();
                int64_t first = 0;
                int64_t end = 0;
                PaginationEllipsisMenuPages(items[i].from, items[i].to + 1,
                                            st.currentPage, &first, &end);
                for (int64_t p = first; p < end; p++) {
                    menu->MenuWithCheck(StrDup(a, fmt("%lld", (long long)p)),
                                        p == st.currentPage);
                }
                Entity<PaginationMenuState> ment =
                    ElementStateEntity<PaginationMenuState>(
                        cx, menuId, StrL("pagination-menu"));
                if (PaginationMenuState* ms = ment.Get(cx)) {
                    ms->firstPage = first;
                    ms->onChange = onChange;
                }
                if (PopupMenuState* ps = menu->state.Get(cx)) {
                    ps->onConfirm =
                        ListenTo(ment, &PaginationMenuState::OnItem);
                }
                row->Child(DropdownMenu::New(cx, menuId)
                               ->Trigger(trigger)
                               ->Menu(menu)
                               ->IntoEl());
                continue;
            }
            bool selected = items[i].page == st.currentPage;
            // `Button::new(page)`: the page number is the whole name.
            Button* b =
                Button::New(cx, ElementIdInteger(a, (uint64_t)items[i].page))
                    ->Label(StrDup(a, fmt("%lld", (long long)items[i].page)))
                    ->Compact()
                    ->WithSize(size)
                    ->Disabled(disabled)
                    ->AriaSelected(selected);
            if (selected) {
                b->Outline();
            } else {
                b->Ghost();
            }
            if (onChange.IsValid() &&
                PaginationCanRequest(&st, items[i].page)) {
                b->OnClick(ListenerArg(onChange, (int64_t)items[i].page));
            }
            row->Child(b->IntoEl());
        }
    }
    row->Child(next->IntoEl());
    return row;
}

} // namespace component
} // namespace gpui
