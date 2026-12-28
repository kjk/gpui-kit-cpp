#include "ui/breadcrumb.h"
#include "base/layout_direction.h"
#include "ui/styled.h"

namespace gpui {

namespace component {

BreadcrumbItem* BreadcrumbItem::New(Ctx* cx, Str label) {
    Arena* a = cx->a;
    BreadcrumbItem* it = ArenaNew<BreadcrumbItem>(a);
    it->a = a;
    it->cx = cx;
    it->label = label;
    return it;
}
BreadcrumbItem* BreadcrumbItem::Disabled(bool v) {
    disabled = v;
    return this;
}
BreadcrumbItem* BreadcrumbItem::OnClick(Listener fn) {
    onClick = fn;
    return this;
}

El* BreadcrumbItem::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    // The last level is where you are, so it gets the foreground.
    bool lit = isLast;
    bool clickable = !disabled && onClick.IsValid();
    El* el = Div(a)
                 ->Role(clickable ? AccessibilityRole::Link
                                  : AccessibilityRole::ListItem)
                 ->AriaLabel(label)
                 ->AriaDisabled(disabled)
                 ->Child(TextEl(a, label)->Font(14)->Fg(lit ? th.foreground
                                                            : th.mutedFg));
    if (disabled) {
        el->Opacity(kDisabledOpacity);
    }
    if (clickable) {
        // breadcrumb.rs asks for the hand in the same `when_some(on_click)`
        // that binds the click: a level with nowhere to go is not a link.
        el->Cursor(CursorKind::Pointer);
        BindClick(el, ElementIdInteger(a, (uint64_t)ix), onClick);
    }
    return el;
}

Breadcrumb* Breadcrumb::New(Ctx* cx, const char* file, int line) {
    Arena* a = cx->a;
    Breadcrumb* b = ArenaNew<Breadcrumb>(a);
    b->a = a;
    b->cx = cx;
    uint32_t site = IdFoldName(cx->path, Str((char*)(file ? file : "")));
    site = IdFoldName(site, fmt("%d", line));
    b->id = StrDup(a, fmt("breadcrumb-%u", site));
    return b;
}
Breadcrumb* Breadcrumb::Id(Str value) {
    id = value;
    return this;
}
Breadcrumb* Breadcrumb::Child(BreadcrumbItem* item) {
    if (item) {
        items.Append(a, item);
    }
    return this;
}
Breadcrumb* Breadcrumb::Child(Str label) {
    return Child(BreadcrumbItem::New(cx, label));
}

El* Breadcrumb::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    El* row = Div(a)
                  ->Id(id.s ? id : StrL("breadcrumb"))
                  ->Role(AccessibilityRole::Navigation)
                  ->FlexRowDir(cx->app)
                  ->ItemsCenter()
                  ->Gap(Rems(cx, 0.375f)); // gap_1p5
    for (int i = 0; i < len(items); i++) {
        if (i) {
            row->Child(
                IconEl(a, DirectionalChevron(cx->app, true), Rems(cx, 0.875f))
                    ->Fg(th.mutedFg));
        }
        BreadcrumbItem* it = items[i];
        it->ix = i;
        it->isLast = i == len(items) - 1;
        row->Child(it->IntoEl());
    }
    return row;
}

} // namespace component
} // namespace gpui
