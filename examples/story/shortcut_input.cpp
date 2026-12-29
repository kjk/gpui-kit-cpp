#include "Story.h"

// crates/story/src/stories/shortcut_input_story.rs

struct ShortcutInputStory {
    Entity<component::ShortcutInputState> newTab = {};
    Entity<component::ShortcutInputState> search = {};
    Entity<component::ShortcutInputState> quit = {};
    Str lastChange = {};
    StoryToolbarState toolbar;
    bool seeded = false;
    Subscription newTabSub = {};
    Subscription searchSub = {};

    static El* Render(ShortcutInputStory* self, Ctx* cx);
    static void OnNewTab(ShortcutInputStory* self, Ctx* cx,
                         const component::ShortcutInputEvent* ev);
    static void OnSearch(ShortcutInputStory* self, Ctx* cx,
                         const component::ShortcutInputEvent* ev);
    ~ShortcutInputStory();
};

ShortcutInputStory::~ShortcutInputStory() {
    StrFree(lastChange);
}

static void NoteChange(ShortcutInputStory* self, Ctx* cx, const char* command,
                       const component::ShortcutInputEvent* ev) {
    StrFree(self->lastChange);
    if (ev && ev->hasValue) {
        char buf[64];
        int n = component::KeystrokeUnparse(ev->value, buf, (int)sizeof(buf));
        self->lastChange =
            StrDup(StoryFmt(cx, "%s: %s", Str(command), Str(buf, n)));
    } else {
        self->lastChange = StrDup(StoryFmt(cx, "%s: cleared", Str(command)));
    }
    Notify(cx);
}

void ShortcutInputStory::OnNewTab(ShortcutInputStory* self, Ctx* cx,
                                  const component::ShortcutInputEvent* ev) {
    NoteChange(self, cx, "New Tab", ev);
}

void ShortcutInputStory::OnSearch(ShortcutInputStory* self, Ctx* cx,
                                  const component::ShortcutInputEvent* ev) {
    NoteChange(self, cx, "Search", ev);
}

static El* ShortcutRow(Ctx* cx, const char* command,
                       component::ShortcutInput* input) {
    El* row = Div(cx->a)
                  ->FlexRow()
                  ->W(kFill)
                  ->JustifyBetween()
                  ->Gap(16)
                  ->ItemsCenter();
    row->Child(TextEl(cx->a, Str(command)));
    row->Child(input->AccessibilityLabel(Str(command))->W(180)->IntoEl());
    return row;
}

El* ShortcutInputStory::Render(ShortcutInputStory* self, Ctx* cx) {
    if (!self->seeded) {
        self->seeded = true;
        self->newTab = component::ShortcutInputState::New(cx->app, cx->win);
        self->search = component::ShortcutInputState::New(cx->app, cx->win);
        self->quit = component::ShortcutInputState::New(cx->app, cx->win);
        if (component::ShortcutInputState* s = self->newTab.Get(cx)) {
            s->DefaultValue(StrL("secondary-shift-t"));
        }
        if (component::ShortcutInputState* s = self->quit.Get(cx)) {
            s->DefaultValue(StrL("secondary-q"));
        }
        self->newTabSub =
            Subscribe(cx, self->newTab, &ShortcutInputStory::OnNewTab);
        self->searchSub =
            Subscribe(cx, self->search, &ShortcutInputStory::OnSearch);
    }

    El* page = Div(cx->a)->FlexCol()->W(kFill)->Gap(20);
    page->Child(StoryToolbar(cx, self));

    El* def = StorySection(
        cx, "Default",
        "Click a field and press a shortcut. Backspace clears it and Escape "
        "leaves the field.");
    StorySectionBody(def)->FlexCol()->W(400)->Gap(12);
    StorySectionAdd(def,
                    ShortcutRow(cx, "New Tab",
                                component::ShortcutInput::New(cx, self->newTab)
                                    ->WithSize(self->toolbar.size)
                                    ->Placeholder(StrL("Record shortcut"))));
    StorySectionAdd(def,
                    ShortcutRow(cx, "Search",
                                component::ShortcutInput::New(cx, self->search)
                                    ->WithSize(self->toolbar.size)
                                    ->Placeholder(StrL("Record shortcut"))));
    if (len(self->lastChange) > 0) {
        const Theme& th = ThemeNow(cx->app);
        StorySectionAdd(
            def, TextEl(cx->a, self->lastChange)->Font(14)->Fg(th.mutedFg));
    }
    page->Child(def);

    El* dis = StorySection(cx, "Disabled", nullptr);
    StorySectionBody(dis)->FlexCol()->W(400);
    StorySectionAdd(dis,
                    ShortcutRow(cx, "Quit",
                                component::ShortcutInput::New(cx, self->quit)
                                    ->WithSize(self->toolbar.size)
                                    ->Disabled(true)));
    page->Child(dis);
    return page;
}

STORY_PAGE(StoryShortcutInput, ShortcutInputStory);
