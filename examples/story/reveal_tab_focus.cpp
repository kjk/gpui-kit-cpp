// crates/story/src/stories/reveal_tab_focus_story.rs.

#include "Story.h"

static const int kRevealFieldCount = 14;

struct RevealTabFocusStory {
    InputState fields[kRevealFieldCount];
    bool seeded = false;
    // The form's offset, and that of the scroll area inside it.
    float outerY = 0;
    float innerY = 0;

    static El* Render(RevealTabFocusStory* self, Ctx* cx);
};

static void ScrollOuter(RevealTabFocusStory* self, Ctx* cx,
                        const ScrollEvent* ev) {
    self->outerY = ev->offsetY;
    Notify(cx);
}

static void ScrollInner(RevealTabFocusStory* self, Ctx* cx,
                        const ScrollEvent* ev) {
    self->innerY = ev->offsetY;
    Notify(cx);
}

static El* FieldRow(RevealTabFocusStory* self, Ctx* cx, int ix) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    Str id = StoryFmt(cx, "field-%d", ix);
    return HFlex(a)
        ->Id(id)
        ->Gap(8)
        ->Child(Div(a)->W(64)->Shrink0()->Child(
            StoryTxt(cx, StoryFmt(cx, "Field %d", ix), 14, th.mutedFg)))
        ->Child(Div(a)->Flex1()->MinW(0)->Child(
            component::Input::New(cx, StoryFmt(cx, "%s-input", id),
                                  &self->fields[ix - 1])
                ->IntoEl()));
}

El* RevealTabFocusStory::Render(RevealTabFocusStory* self, Ctx* cx) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    if (!self->seeded) {
        self->seeded = true;
        for (int i = 0; i < kRevealFieldCount; i++) {
            InputSetPlaceholder(&self->fields[i], fmt("Value %d", i + 1));
        }
    }

    El* inner = Div(a)->FlexCol()->SizeFull()->Gap(12)->PadY(8)->PadR(16);
    for (int ix = 5; ix <= 10; ix++) {
        inner->Child(FieldRow(self, cx, ix));
    }
    El* innerFrame =
        Div(a)
            ->FlexCol()
            ->W(kFill)
            ->H(112)
            ->Shrink0()
            ->Border(1, th.border)
            ->Radius(th.radius)
            ->ClipX()
            ->ClipY()
            ->Child(component::ScrollableElement::OverflowYScrollbar(cx, inner)
                        ->Id(StrL("reveal-inner"))
                        ->ScrollY(self->innerY)
                        ->OnScroll(Listen(cx, &ScrollInner))
                        ->IntoEl());

    El* form =
        Div(a)->FlexCol()->W(kFill)->MaxW(384)->H(224)->Gap(12)->Pad(12)->PadR(
            20);
    for (int ix = 1; ix <= 4; ix++) {
        form->Child(FieldRow(self, cx, ix));
    }
    form->Child(innerFrame);
    for (int ix = 11; ix <= kRevealFieldCount; ix++) {
        form->Child(FieldRow(self, cx, ix));
    }

    El* section = StorySection(cx, "Nested scroll areas",
                               "Click Field 1, then press Tab or Shift+Tab. "
                               "Fields 5–10 scroll inside the form.");
    StorySectionAdd(section,
                    component::ScrollableElement::OverflowYScrollbar(cx, form)
                        ->Id(StrL("reveal-outer"))
                        ->ScrollY(self->outerY)
                        ->OnScroll(Listen(cx, &ScrollOuter))
                        ->IntoEl());
    return section;
}

STORY_PAGE(StoryRevealTabFocus, RevealTabFocusStory);
