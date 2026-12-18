#include "gpui.h"

using namespace gpui;

// examples/accordion — expandable sections. The accordion owns layout,
// animation and the header button; the view owns which sections are open.
// multiple(true): a click toggles that section and leaves the others.
struct Example {
    bool open[3] = {true, false, false};

    static void OnToggle(Example* self, Ctx* cx, const ClickEvent*, int64_t i) {
        if (i < 0 || i >= 3) {
            return;
        }
        self->open[i] = !self->open[i];
        Notify(cx);
    }

    static El* Render(Example* self, Ctx* cx);
};

static const IconName kIcons[3] = {IconName::Info, IconName::Inbox,
                                   IconName::Moon};
static const char* kTitles[3] = {
    "Is it accessible?",
    "Can it hold any content?",
    "Is it animated?",
};
static const char* kBodies[3] = {
    "Yes. Each header is a button with an aria-expanded state, so a screen "
    "reader announces whether its section is open, and the whole group can "
    "be reached with the keyboard.",
    "An item takes any element as its content, not just text. The height "
    "animation measures whatever you put in it.",
    "Yes. Expanding and collapsing animates the height of the content while "
    "the chevron rotates to follow it.",
};

El* Example::Render(Example* self, Ctx* cx) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);

    component::Accordion* acc =
        component::Accordion::New(cx, StrL("accordion-example"))
            ->Multiple(true)
            ->OnToggle(Listen(cx, &Example::OnToggle));
    for (int i = 0; i < 3; i++) {
        acc->Item(component::AccordionItem::New(cx)
                      ->Open(self->open[i])
                      ->Icon(kIcons[i])
                      ->Title(Str(kTitles[i]))
                      ->Child(Str(kBodies[i])));
    }
    acc->Item(component::AccordionItem::New(cx)
                  ->Title(StrL("Disabled item"))
                  ->Disabled(true)
                  ->Child(StrL("This section cannot be expanded.")));

    StrBuilder list(a);
    for (int i = 0; i < 3; i++) {
        if (!self->open[i]) {
            continue;
        }
        if (len(list) > 0) {
            list.Append(StrL(", "));
        }
        list.Append(fmt("%d", i + 1));
    }

    return Div(a)
        ->FlexCol()
        ->SizeFull()
        ->ItemsCenter()
        ->JustifyCenter()
        ->Gap(16)
        ->Pad(32)
        ->Bg(th.tokens.background)
        ->Fg(th.foreground)
        ->Child(Div(a)
                    ->FlexCol()
                    ->Gap(4)
                    ->Child(TextEl(a, StrL("Accordion"))->Font(20)->Semibold())
                    ->Child(TextEl(a, StrL("Click a header, or focus it and "
                                           "press Enter, to expand a section."))
                                ->Font(14)
                                ->Fg(th.mutedFg)
                                ->Wrap()))
        ->Child(Div(a)->W(480)->Child(acc->IntoEl()))
        ->Child(
            Div(a)
                ->FlexRow()
                ->Gap(8)
                ->Child(
                    TextEl(a, StrL("Open sections:"))->Font(14)->Fg(th.mutedFg))
                ->Child(TextEl(a, list.TakeStr())->Font(14)->Fg(th.mutedFg)));
}

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    component::Init(app);
    ThemeSet(app, ThemeMode::Light);
    return KitRunView(StrL("Accordion"), 640, 560, EntityNew<Example>(app).id,
                      app, {});
}
