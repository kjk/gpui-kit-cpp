/* Ported from crates/ui/src/avatar/avatar.rs.
 *
 * `extract_text_initials` is what `Avatar::name` shows when there is no
 * image: the first letter of each of the first two words, upper-cased, and
 * the first two letters of a single word instead. */

#include "Test.h"

using namespace gpui::component;

static void CheckInitials(const char* name, const char* want) {
    TempStr got = AvatarInitialsTemp(Str(name));
    // Not StrEqI: the point of the last step is the case.
    utassert(base::StrEq(got, want));
}

struct AvatarPictures {
    RenderImage* images[2] = {};
    El* pictures[2] = {};

    static El* Render(AvatarPictures* self, Ctx* cx) {
        El* row = Div(cx->a)->FlexRow();
        for (int i = 0; i < dimofi(self->images); i++) {
            El* avatar = component::Avatar::New(cx)
                             ->Size(24)
                             ->Border(0, {})
                             ->Src(ImageSource::FromRender(self->images[i]))
                             ->IntoEl();
            self->pictures[i] = avatar->first;
            row->Child(avatar);
        }
        return row;
    }
};

// avatar/avatar.rs a_picture_that_is_not_square_covers_the_avatar.
static void NonSquarePicturesCoverTheAvatar() {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<AvatarPictures>(app);
    auto* view = entity.Get(app);
    RenderImage* portrait = TestMakeSizedImage(app->paint, 240, 320);
    RenderImage* landscape = TestMakeSizedImage(app->paint, 320, 240);
    utassert(portrait && landscape);
    view->images[0] = portrait;
    view->images[1] = landscape;
    TestWindowOpen(app, entity, 200, 80);

    const Bounds expected[] = {{0, -4, 24, 32}, {-4, 0, 32, 24}};
    for (int i = 0; i < dimofi(expected); i++) {
        const El* picture = view->pictures[i];
        utassert(picture && picture->kind == ElKind::Image &&
                 picture->objectFit == ObjectFit::Cover);
        Bounds box = picture->Bounds();
        utassertnear(box.w, 24);
        utassertnear(box.h, 24);
        Bounds drawn = ObjectFitBounds(picture->objectFit, box,
                                       RenderImageSizePx(view->images[i], 0));
        utassertnear(drawn.x - box.x, expected[i].x);
        utassertnear(drawn.y - box.y, expected[i].y);
        utassertnear(drawn.w, expected[i].w);
        utassertnear(drawn.h, expected[i].h);
        Bounds visible = BoundsIntersect(drawn, box);
        utassertnear(visible.w, box.w);
        utassertnear(visible.h, box.h);
    }
    TestAppFree(app);
    RenderImageRelease(portrait);
    RenderImageRelease(landscape);
}

// avatar/mod.rs: a_custom_size_gives_the_initials_a_text_size_and_no_box.
static void ACustomSizeGivesTheInitialsATextSizeAndNoBox() {
    App* app = TestAppNew();
    component::Init(app);
    Arena* arena = ArenaNew();
    Ctx cx = {app, nullptr, arena, {}};
    El* avatar = component::Avatar::New(&cx)
                     ->Initials(StrL("MW"))
                     ->WithSize(UiSize::Large)
                     ->Size(32)
                     ->IntoEl();
    const El* initials = avatar->first->first;
    utassertnear(initials->style.fontSize, 12.8f);
    utassert(initials->style.width == kAuto && initials->style.height == kAuto);
    ArenaDelete(arena);
    TestAppFree(app);
}

// avatar.rs: a picture that fails to load leaves the initials showing.
static void ABrokenPictureFallsBackToTheInitials() {
#if !GPUI_OS_WASM
    App* app = TestAppNew();
    component::Init(app);
    Arena* arena = ArenaNew();
    Ctx cx = {app, nullptr, arena, {}};
    El* avatar = component::Avatar::New(&cx)
                     ->Name(StrL("Jason Lee"))
                     ->Src(StrL("data:image/png,not-an-image"))
                     ->Size(48)
                     ->IntoEl();
    // No App on the paint context: a bitmap then decodes on this thread, so
    // the bad picture is already Failed when layout returns. With an App it
    // would still be the loading placeholder.
    PaintApp* pa = PaintAppNew();
    PaintCtx paint = {};
    paint.pa = pa;
    paint.viewW = 48;
    paint.viewH = 48;
    LayoutEl(&paint, avatar, 0, 0, 48, 48, 14, Rgba{});
    El* image = avatar->first;
    utassert(image && image->kind == ElKind::Image &&
             image->imageLoadState == ImageLoadState::Failed);
    El* fallback = image ? image->imageReplacement : nullptr;
    El* letters = fallback ? fallback->first : nullptr;
    utassert(letters && base::StrEq(letters->text, StrL("JL")));
    ArenaDelete(arena);
    ImageCacheClear(app);
    ImageCacheClear();
    PaintAppFree(pa);
    TestAppFree(app);
#endif
}

void TestAvatar() {
    TestSuite("avatar");
    CheckInitials("Jason Lee", "JL");
    CheckInitials("Foo Bar Dar", "FB");
    CheckInitials("huacnlee", "HU");
    CheckInitials("Élodie", "ÉL");
    CheckInitials("élodie àlvarez", "ÉÀ");
    CheckInitials("ﬃdel", "FFID");
    CheckInitials("안녕하세요", "안녕");
    // Space around the name, or a tab or newline between its words, is not
    // part of an initial.
    CheckInitials(" jason ", "JA");
    CheckInitials("Jason\tLee", "JL");
    CheckInitials("Jason\nLee", "JL");
    NonSquarePicturesCoverTheAvatar();
    ACustomSizeGivesTheInitialsATextSizeAndNoBox();
    ABrokenPictureFallsBackToTheInitials();
}
