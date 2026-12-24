/* The portable scene recorder's frame comparison. Upstream owns one Scene
 * per Window; these tests pin the equivalent ownership in this tree. */

#define GPUI_INCLUDE_PRIVATE_API 1
#include "Test.h"

using namespace gpui;

static bool RecordClear(PaintCtx* paint, Rgba color) {
    paint->viewW = 320;
    paint->viewH = 200;
    scene::FrameBegin(paint);
    scene::RecClear(paint, color);
    Bounds damage = {};
    return scene::FrameEnd(paint, &damage);
}

#if !GPUI_OS_WASM
struct CustomImageSourceTest {
    RenderImage* image = nullptr;
    int calls = 0;
};

static ImageLoadState LoadCustomImage(PaintApp*, void* user,
                                      RenderImage** image) {
    auto* test = (CustomImageSourceTest*)user;
    test->calls++;
    *image = test->image;
    return test->image ? ImageLoadState::Ready : ImageLoadState::Loading;
}
#endif

static void FrameComparisonBelongsToOnePaintContext() {
    TestSuite("scene window ownership");
    PaintCtx first = {};
    PaintCtx second = {};

    Rgba black = Rgba8(0, 0, 0, 255);
    Rgba white = Rgba8(255, 255, 255, 255);
    utassert(RecordClear(&first, black));
    utassert(!RecordClear(&first, black));

    // This is the second window's first frame even though it has the same
    // dimensions and pixels as the first window's retained frame.
    utassert(RecordClear(&second, black));
    utassert(!RecordClear(&second, black));

    utassert(RecordClear(&first, white));
    utassert(!RecordClear(&second, black));
    utassert(scene::Stats(&first).frames == 3);
    utassert(scene::Stats(&second).frames == 3);

    scene::Free(&first);
    scene::Free(&second);
}

static void TextLayoutsHaveStableGenerations() {
    TestSuite("scene resource generations");
    PaintApp* app = PaintAppNew();
    utassert(app);
    if (!app) {
        return;
    }
    PaintCtx paint = {};
    paint.pa = app;
    Size size = {};
    TextLayout* first =
        TextLayoutNew(&paint, StrL("same"), 14, 0, false, 0, 0, &size);
    TextLayout* second =
        TextLayoutNew(&paint, StrL("same"), 14, 0, false, 0, 0, &size);
    utassert(first && second);
    if (first && second) {
        uint64_t firstGeneration = TextLayoutGeneration(first);
        utassert(firstGeneration != 0);
        utassert(TextLayoutGeneration(second) != 0);
        utassert(TextLayoutGeneration(second) != firstGeneration);
        TextLayoutAddRef(first);
        TextLayoutRelease(first);
        utassert(TextLayoutGeneration(first) == firstGeneration);
    }
    TextLayoutRelease(first);
    TextLayoutRelease(second);
    PaintAppFree(app);
}

static bool RecordTriangle(PaintCtx* paint, float x, float y) {
    paint->viewW = 320;
    paint->viewH = 200;
    scene::FrameBegin(paint);
    Path* path = scene::RecPathNew(paint, true);
    scene::RecPathMoveTo(path, x, y);
    scene::RecPathLineTo(path, x + 20, y);
    scene::RecPathLineTo(path, x + 10, y + 20);
    scene::RecPathClose(path);
    scene::RecPathFill(paint, path, Rgba8(0, 0, 0, 255));
    Bounds damage = {};
    return scene::FrameEnd(paint, &damage);
}

static void RecordedTextOwnsItsLayout() {
    TestSuite("scene text ownership");
    PaintApp* app = PaintAppNew();
    utassert(app);
    if (!app) {
        return;
    }
    PaintCtx first = {}, second = {};
    first.pa = second.pa = app;
    Size size = {};
    TextLayout* layout = TextLayoutNew(&first, StrL("retained label"), 14, 0,
                                       false, 0, 0, &size);
    utassert(layout);
    if (layout) {
        uint64_t generation = TextLayoutGeneration(layout);
        Bounds damage = {};
        scene::FrameBegin(&first);
        scene::RecTextDraw(&first, layout, 0, 0, Rgba{}, false, 0);
        scene::FrameEnd(&first, &damage);
        scene::FrameBegin(&second);
        scene::RecTextDraw(&second, layout, 0, 0, Rgba{}, false, 0);
        scene::FrameEnd(&second, &damage);
        TextLayoutRelease(layout); // Both scenes now outlive the caller.
        scene::FrameBegin(&first); // Drops only the first scene's reference.
        scene::FrameEnd(&first, &damage);
        utassert(TextLayoutGeneration(layout) == generation);
        utassertnear(TextLayoutSize(layout).w, size.w);
        utassertnear(TextLayoutSize(layout).h, size.h);
    }
    scene::Free(&first);
    scene::Free(&second);
    PaintAppFree(app);
}

static void PathPlacementRemainsPartOfTheFrameHash() {
    TestSuite("scene translated path placement");
    PaintCtx paint = {};

    utassert(RecordTriangle(&paint, 10, 20));
    // The cache may share these two paths' relative geometry, but the frame
    // diff must still see that the primitive moved.
    utassert(RecordTriangle(&paint, 30, 40));
    utassert(!RecordTriangle(&paint, 30, 40));
    utassert(scene::Stats(&paint).pathPrims == 1);

    scene::Free(&paint);
}

static void StackingContextKeepsItsDescendantsTogether() {
    TestSuite("scene stacking contexts");
    PaintCtx paint = {};
    paint.viewW = paint.viewH = 40;
    scene::FrameBegin(&paint);
    // Record the higher sibling first. Its lower-z neighbour has a child at
    // z=100; that child must stay below the entire higher sibling.
    int parent = scene::ContextPush(&paint, 1);
    scene::RecFillRect(&paint, 0, 0, 30, 30, Rgba8(0, 0, 255, 255));
    HitRect high = {};
    high.id = 20;
    high.bounds = {0, 0, 30, 30};
    high.sceneContext = scene::CurrentContext(&paint);
    VecAppend(paint.hits, high);
    scene::ContextPop(&paint, parent);

    parent = scene::ContextPush(&paint, 0);
    scene::RecFillRect(&paint, 0, 0, 30, 30, Rgba8(255, 0, 0, 255));
    HitRect low = high;
    low.id = 10;
    low.sceneContext = scene::CurrentContext(&paint);
    VecAppend(paint.hits, low);
    int childParent = scene::ContextPush(&paint, 100);
    scene::RecFillRect(&paint, 0, 0, 30, 30, Rgba8(0, 255, 0, 255));
    HitRect child = high;
    child.id = 11;
    child.parent = 1;
    child.sceneContext = scene::CurrentContext(&paint);
    VecAppend(paint.hits, child);
    scene::ContextPop(&paint, childParent);
    scene::ContextPop(&paint, parent);
    Bounds damage = {};
    utassert(scene::FrameEnd(&paint, &damage));
    utassert(scene::Stats(&paint).contexts == 4);
    utassert(paint.hits[0].id == 10 && paint.hits[1].id == 11 &&
             paint.hits[2].id == 20);
    utassert(paint.hits[1].parent == 0);
    utassert(HitTest(&paint, 15, 15) == 20);
    scene::Free(&paint);
    VecReset(paint.hits);
}

static void OffscreenPathMaskIsReused() {
#if !GPUI_OS_WASM
    TestSuite("scene offscreen mask cache");
    PaintCtx paint = {};
    paint.pa = PaintAppNew();
    paint.viewW = paint.viewH = 48;
    paint.opacity = 1;
    uint8_t pixels[48 * 48 * 4] = {};
    utassert(paint.pa && PaintTargetBeginOffscreen(&paint, 48, 48));
    if (!paint.pa || !paint.rt) {
        PaintAppFree(paint.pa);
        return;
    }
    scene::FrameBegin(&paint);
    Path* path = scene::RecPathNew(&paint, true);
    scene::RecPathMoveTo(path, 10, 10);
    scene::RecPathLineTo(path, 38, 10);
    scene::RecPathLineTo(path, 24, 38);
    scene::RecPathClose(path);
    scene::RecPathFill(&paint, path, Rgba8(220, 40, 20, 255));
    scene::RecPathFill(&paint, path, Rgba8(220, 40, 20, 255));
    Bounds damage = {};
    scene::FrameEnd(&paint, &damage);
    scene::Replay(&paint, nullptr);
    utassert(scene::Stats(&paint).maskCacheMisses == 1);
    utassert(scene::Stats(&paint).maskCacheHits == 1);
    utassert(scene::Stats(&paint).maskCacheLive == 1);
    utassert(PaintTargetEndOffscreen(&paint, pixels));
    utassert(pixels[(20 * 48 + 24) * 4 + 3] > 240);
    utassert(pixels[(5 * 48 + 5) * 4 + 3] == 0);
    scene::Free(&paint);
    PaintAppFree(paint.pa);
#endif
}

struct DeferredMaskedOverlay {
    int clicks = 0;

    static void OnClick(DeferredMaskedOverlay* self, Ctx*, const ClickEvent*) {
        self->clicks++;
    }

    static El* Render(DeferredMaskedOverlay*, Ctx* cx) {
        El* behind = Div(cx->a)
                         ->Absolute()
                         ->W(200)
                         ->H(200)
                         ->PathClick(StrL("under-overlay"))
                         ->OnClick(Listen(cx, &DeferredMaskedOverlay::OnClick));
        El* overlay =
            Div(cx->a)->Absolute()->W(200)->H(200)->StopMouseDown()->Deferred();
        overlay->lifecycle = ArenaNew<ElLifecycle>(cx->a);
        auto* mask = ArenaNew<Bounds>(cx->a);
        *mask = {0, 0, 100, 200};
        overlay->lifecycle->paintMask = mask;
        return Div(cx->a)->SizeFull()->Child(behind)->Child(overlay);
    }
};

// gpui/src/elements/deferred.rs test_deferred_content_mask_clips_hitboxes.
static void DeferredContentMaskClipsHitboxes() {
    App* app = TestAppNew();
    auto entity = EntityNew<DeferredMaskedOverlay>(app);
    Window* win = TestWindowOpen(app, entity, 200, 200, 1);
    TestSimulateClick(win, {50, 50});
    utassert(entity.Get(app)->clicks == 0);
    TestSimulateClick(win, {150, 50});
    utassert(entity.Get(app)->clicks == 1);
    TestAppFree(app);
}

static void DeferredLayersReplayAboveNativeChildren() {
#if !GPUI_OS_WASM
    TestSuite("scene native child composition");
    PaintCtx paint = {};
    paint.pa = PaintAppNew();
    paint.viewW = paint.viewH = 8;
    uint8_t tree[8 * 8 * 4] = {};
    uint8_t overlay[sizeof(tree)] = {};
    bool started = PaintTargetBeginOffscreen(&paint, 8, 8);
    utassert(started);
    if (started) {
        scene::FrameBegin(&paint);
        scene::RecClear(&paint, Rgba8(255, 0, 0, 255));
        paint.paintLayer = kPaintLayerPopup;
        scene::RecFillRect(&paint, 2, 2, 4, 4, Rgba8(0, 0, 255, 128));
        scene::FrameEnd(&paint, nullptr);
        scene::Replay(&paint, nullptr, scene::ReplayLayers::Tree);
        utassert(PaintTargetEndOffscreen(&paint, tree));
        utassert(tree[(3 * 8 + 3) * 4] == 0);
        utassert(tree[(3 * 8 + 3) * 4 + 2] == 255);

        started = PaintTargetBeginOffscreen(&paint, 8, 8);
        utassert(started);
        if (started) {
            scene::Replay(&paint, nullptr, scene::ReplayLayers::Deferred);
            utassert(PaintTargetEndOffscreen(&paint, overlay));
            utassert(overlay[3] == 0);
            utassert(overlay[(3 * 8 + 3) * 4] >= 127);
            utassert(overlay[(3 * 8 + 3) * 4 + 3] == 128);
        }
        scene::Free(&paint);
    }
    PaintAppFree(paint.pa);
#endif
}

// Rust's Arc<RenderImage> keeps decoded pixels alive independently of the
// loading cache. Exercise that contract across cache clear and two scenes.
static void RecordedImagesSurviveCacheEviction() {
#if !GPUI_OS_WASM
    TestSuite("scene image ownership");
    // A PaintApp is all the image table needs; AppNew would also want a
    // display, and CI has none.
    PaintApp* app = PaintAppNew();
    utassert(app);
    if (!app) return;
    PaintCtx first = {};
    PaintCtx second = {};
    first.pa = second.pa = app;
    first.viewW = second.viewW = 100;
    first.viewH = second.viewH = 100;
    const char* png =
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4nGP4z8DwHwAFAA"
        "H/iZk9HQAAAABJRU5ErkJggg==";
    RenderImage* image =
        ImageForSrc(app, fmt("data:image/png;base64,%s", Str(png)));
    utassert(image);
    if (image) {
        uint64_t generation = RenderImageGeneration(image);
        scene::FrameBegin(&first);
        scene::RecImageDraw(&first, image, Bounds{0, 0, 1, 1}, 0);
        for (int i = 0; i < 40; i++) {
            RenderImage* next = ImageForSrc(
                app, fmt("data:image/png;tag=%d;base64,%s", i, Str(png)));
            utassert(next);
            if (next)
                scene::RecImageDraw(&first, next, Bounds{(float)i, 0, 1, 1}, 0);
        }
        Bounds damage = {};
        scene::FrameEnd(&first, &damage);
        scene::FrameBegin(&second);
        scene::RecImageDraw(&second, image, Bounds{0, 0, 1, 1}, 0);
        scene::FrameEnd(&second, &damage);
        ImageCacheClear();
        utassert(RenderImageGeneration(image) == generation);
        utassert(RenderImageSizePx(image).w == 1);
        scene::FrameBegin(&first); // Release only this scene's ownership.
        scene::FrameEnd(&first, &damage);
        utassert(RenderImageGeneration(image) == generation);
        utassert(RenderImageSizePx(image).h == 1);
    }
    scene::Free(&first);
    scene::Free(&second);
    ImageCacheClear();
    PaintAppFree(app);
#endif
}

static void ObjectFitMatchesGpuiGeometry() {
    TestSuite("image object fit");
    Bounds box{10, 20, 100, 100};
    Size wide{200, 100};
    Bounds fill = ObjectFitBounds(ObjectFit::Fill, box, wide);
    utassert(fill.x == 10 && fill.y == 20 && fill.w == 100 && fill.h == 100);
    Bounds contain = ObjectFitBounds(ObjectFit::Contain, box, wide);
    utassert(contain.x == 10 && contain.y == 45 && contain.w == 100 &&
             contain.h == 50);
    Bounds cover = ObjectFitBounds(ObjectFit::Cover, box, wide);
    utassert(cover.x == -40 && cover.y == 20 && cover.w == 200 &&
             cover.h == 100);
    Bounds none = ObjectFitBounds(ObjectFit::None, box, wide);
    utassert(none.x == -40 && none.y == 20 && none.w == 200 && none.h == 100);
    Bounds scaledDown =
        ObjectFitBounds(ObjectFit::ScaleDown, box, Size{20, 10});
    utassert(scaledDown.x == 50 && scaledDown.y == 65 && scaledDown.w == 20 &&
             scaledDown.h == 10);
    Bounds large = ObjectFitBounds(ObjectFit::ScaleDown, box, wide);
    utassert(large.x == contain.x && large.y == contain.y &&
             large.w == contain.w && large.h == contain.h);
}

static void FailedImagesLayOutTheirFallback() {
#if !GPUI_OS_WASM
    // The browser decodes a picture on its own time, so a source that will
    // never decode is still Loading when the layout runs — and node, which
    // is where the wasm suite runs, has no Image to hand the bytes to at all.
    TestSuite("image fallback layout");
    App owner;
    PaintApp* app = PaintAppNew();
    utassert(app);
    if (!app) {
        return;
    }
    Arena* arena = ArenaNew();
    PaintCtx paint = {};
    paint.pa = app;
    paint.app = &owner;
    paint.viewW = 100;
    paint.viewH = 100;
    El* fallback = Div(arena)->W(30)->H(40);
    El* image = ImageEl(arena, StrL("data:image/png,not-an-image"))
                    ->WithLoading(Div(arena)->W(10)->H(20))
                    ->WithFallback(fallback);
    El* root = Div(arena)->FlexCol()->ItemsStart()->Child(image);
    LayoutEl(&paint, root, 0, 0, 100, 100, 14, Rgba{});
    utassert(image->imageLoadState == ImageLoadState::Failed);
    utassert(image->imageReplacement == fallback);
    utassert(image->first == fallback && image->last == fallback);
    utassert(image->w == 30 && image->h == 40);
    ArenaDelete(arena);
    ImageCacheClear(&owner);
    ImageCacheClear();
    PaintAppFree(app);
#endif
}

static void ImageSourceVariantsResolveWithoutCopyingOwners() {
#if !GPUI_OS_WASM
    TestSuite("image source variants");
    static const uint8_t png[] = {
        0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
        0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
        0x08, 0x06, 0x00, 0x00, 0x00, 0x1f, 0x15, 0xc4, 0x89, 0x00, 0x00, 0x00,
        0x0d, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xf0,
        0x1f, 0x00, 0x05, 0x00, 0x01, 0xff, 0x89, 0x99, 0x3d, 0x1d, 0x00, 0x00,
        0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};
    PaintApp* app = PaintAppNew();
    utassert(app);
    if (!app) {
        return;
    }
    ImageSource encoded = ImageSource::FromImage(png, (int)sizeof(png));
    RenderImage* decoded = ImageForSource(app, encoded);
    utassert(decoded);
    utassert(ImageForSource(app, encoded) == decoded);
    utassert(ImageSourceState(app, encoded) == ImageLoadState::Ready);

    ImageSource render = ImageSource::FromRender(decoded);
    utassert(ImageForSource(app, render) == decoded);
    CustomImageSourceTest loader{decoded, 0};
    ImageSource custom =
        ImageSource::FromCustom(LoadCustomImage, (void*)&loader);
    utassert(ImageSourceState(app, custom) == ImageLoadState::Ready);
    utassert(ImageForSource(app, custom) == decoded);
    utassert(loader.calls == 2);
    ImageCacheClear();
    PaintAppFree(app);
#endif
}

static void Direct2dImagesSurviveTargetRecreation() {
#if GPUI_OS_WINDOWS
    TestSuite("Direct2D image target recreation");
    App* owner = AppNew();
    PaintApp* app = owner ? owner->paint : nullptr;
    utassert(app);
    if (!app) {
        return;
    }
    const char* png =
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4nGP4z8DwHwAFAA"
        "H/iZk9HQAAAABJRU5ErkJggg==";
    RenderImage* image =
        ImageForSrcReady(app, fmt("data:image/png;base64,%s", Str(png)));
    utassert(image);
    if (image) {
        uint8_t first[4] = {};
        uint8_t second[4] = {};
        PaintCtx paint = {};
        paint.pa = app;
        paint.opacity = 1;
        utassert(PaintTargetBeginOffscreen(&paint, 1, 1));
        RenderImageDraw(&paint, image, Bounds{0, 0, 1, 1});
        utassert(PaintTargetEndOffscreen(&paint, first));
        utassert(PaintTargetBeginOffscreen(&paint, 1, 1));
        RenderImageDraw(&paint, image, Bounds{0, 0, 1, 1});
        utassert(PaintTargetEndOffscreen(&paint, second));
        utassert(first[2] > 0 && first[3] > 0);
        utassert(memcmp(first, second, sizeof(first)) == 0);
        uint8_t gray[4] = {};
        utassert(PaintTargetBeginOffscreen(&paint, 1, 1));
        RenderImageDraw(&paint, image, Bounds{0, 0, 1, 1}, Bounds{0, 0, 1, 1},
                        0, 0, true);
        utassert(PaintTargetEndOffscreen(&paint, gray));
        utassert(gray[0] == gray[1] && gray[1] == gray[2] && gray[3] > 0);
    }
    AppFree(owner);
#endif
}

static void WindowsDecodePreservesSourceDimensions() {
#if GPUI_OS_WINDOWS
    TestSuite("Windows image source dimensions");
    App* owner = AppNew();
    PaintApp* app = owner ? owner->paint : nullptr;
    utassert(app);
    if (!app) {
        return;
    }
    // A uniform 1921 x 1 PNG. The platform decoder must keep its dimensions;
    // object-fit and the element's bounds decide how it is displayed.
    const char* png =
        "iVBORw0KGgoAAAANSUhEUgAAB4EAAAABCAYAAADQK9gLAAAAIElEQVR42u3DAQkAAAwE"
        "oetf+tdjKFhtqqqqqqqqqv54kiLz0TdbQJkAAAAASUVORK5CYII=";
    RenderImage* image =
        ImageForSrcReady(app, fmt("data:image/png;base64,%s", Str(png)));
    utassert(image);
    if (image) {
        utassert(RenderImageStatusGet(image) == RenderImageStatus::Ready);
        Size size = RenderImageSizePx(image);
        utassert(size.w == 1921 && size.h == 1);
    }
    AppFree(owner);
#endif
}

static void DecodesAnimatedGifFrames() {
#if !GPUI_OS_WASM
    TestSuite("animated GIF decode");
    App* owner = AppNew();
    PaintApp* app = owner ? owner->paint : nullptr;
    utassert(app);
    if (!app) {
        return;
    }
    // Two 2x1 full frames, red for 100 ms and blue for 200 ms.
    const char* gif =
        "R0lGODlhAgABAIEAAP8AAAAAAAAAAAAAACH/C05FVFNDQVBFMi4wAwEAAAAh+QQA"
        "CgAAACwAAAAAAgABAAAIBQABAAgIACH5BAEUAAEALAAAAAACAAEAgQAA/wAAAAAA"
        "AAAAAAgFAAEACAgAOw==";
    RenderImage* image =
        ImageForSrcReady(app, fmt("data:image/gif;base64,%s", Str(gif)));
    utassert(image);
    if (image) {
        utassert(RenderImageFrameCount(image) == 2);
        utassert(RenderImageFrameDurationMs(image, 0) == 100);
        utassert(RenderImageFrameDurationMs(image, 1) == 200);
        uint8_t red[8] = {};
        uint8_t blue[8] = {};
        PaintCtx paint = {};
        paint.pa = app;
        paint.opacity = 1;
        utassert(PaintTargetBeginOffscreen(&paint, 2, 1));
        RenderImageDraw(&paint, image, Bounds{0, 0, 2, 1}, Bounds{0, 0, 2, 1},
                        0, 0, false);
        utassert(PaintTargetEndOffscreen(&paint, red));
        utassert(PaintTargetBeginOffscreen(&paint, 2, 1));
        RenderImageDraw(&paint, image, Bounds{0, 0, 2, 1}, Bounds{0, 0, 2, 1},
                        1, 0, false);
        utassert(PaintTargetEndOffscreen(&paint, blue));
        utassert(red[2] > red[0]);
        utassert(blue[0] > blue[2]);
    }
    AppFree(owner);
#endif
}

static void ColoredTextSurvivesRecordingAndRestyling() {
#if GPUI_OS_WINDOWS
    TestSuite("scene colored text ownership and restyling");
    PaintCtx paint = {};
    paint.pa = PaintAppNew();
    paint.opacity = 1;
    paint.viewW = 160;
    paint.viewH = 40;
    Str text = StrL("abc \xE4\xB8\xAD def");
    Size size = {};
    TextLayout* layout = TextLayoutNew(&paint, text, 16, 0, false, 0, 0, &size);
    utassert(layout);
    if (!layout) {
        PaintAppFree(paint.pa);
        return;
    }
    Rgba black = Rgba8(0, 0, 0, 255);
    TextSpan spans[2] = {};
    spans[0].lo = 0;
    spans[0].hi = 3;
    spans[0].color = Rgba8(255, 0, 0, 255);
    spans[1].lo = 4;
    spans[1].hi = 7;
    spans[1].color = Rgba8(0, 0, 255, 255);
    uint8_t reference[160 * 40 * 4] = {};
    uint8_t replay[160 * 40 * 4] = {};
    utassert(PaintTargetBeginOffscreen(&paint, 160, 40));
    CanvasClear(&paint, Rgba8(255, 255, 255, 255));
    TextLayoutDrawSpans(&paint, layout, text, 0, 0, black, spans, 2);
    utassert(PaintTargetEndOffscreen(&paint, reference));

    utassert(PaintTargetBeginOffscreen(&paint, 160, 40));
    scene::FrameBegin(&paint);
    scene::RecClear(&paint, Rgba8(255, 255, 255, 255));
    utassert(
        scene::RecTextDrawSpans(&paint, layout, text, 0, 0, black, spans, 2));
    // The frame must own both text and colors, even if its caller reuses
    // the scratch buffer before hashing or replaying.
    spans[0].color = black;
    Bounds damage = {};
    utassert(scene::FrameEnd(&paint, &damage));
    scene::Replay(&paint, nullptr);
    utassert(PaintTargetEndOffscreen(&paint, replay));
    utassert(memcmp(reference, replay, sizeof(reference)) == 0);

    // Effects must not leak into a later plain draw of the same cached
    // layout, even after its original render target was destroyed.
    utassert(PaintTargetBeginOffscreen(&paint, 160, 40));
    CanvasClear(&paint, Rgba8(255, 255, 255, 255));
    TextLayoutDraw(&paint, layout, 0, 0, black, false);
    utassert(PaintTargetEndOffscreen(&paint, reference));
    TextLayout* plain = TextLayoutNew(&paint, text, 16, 0, false, 0, 0, &size);
    utassert(plain);
    utassert(PaintTargetBeginOffscreen(&paint, 160, 40));
    CanvasClear(&paint, Rgba8(255, 255, 255, 255));
    TextLayoutDraw(&paint, plain, 0, 0, black, false);
    utassert(PaintTargetEndOffscreen(&paint, replay));
    utassert(memcmp(reference, replay, sizeof(reference)) == 0);
    TextLayoutRelease(plain);

    auto record = [&]() {
        scene::FrameBegin(&paint);
        scene::RecTextDrawSpans(&paint, layout, text, 0, 0, black, spans, 2);
        return scene::FrameEnd(&paint, &damage);
    };
    utassert(record());
    utassert(!record());
    spans[1].color = black;
    utassert(record());
    utassert(!record());
    spans[1].hi = len(text);
    utassert(record());
    TextLayoutRelease(layout);
    scene::Free(&paint);
    PaintAppFree(paint.pa);
#endif
}

static void DynamicPathsAreSweptPromptly() {
#if !GPUI_OS_WASM
    TestSuite("scene dynamic path sweep");
    PaintCtx paint = {};
    paint.pa = PaintAppNew();
    utassert(paint.pa);
    if (!paint.pa) return;
    paint.viewW = 120;
    paint.viewH = 40;
    paint.dpi = 96.f;
    uint8_t pixels[120 * 40 * 4] = {};
    for (int f = 0; f < 90; f++) {
        scene::FrameBegin(&paint);
        Path* p = PathNew(&paint, false);
        utassert(p);
        if (p) {
            PathMoveTo(p, 0.f, 20.f);
            PathLineTo(p, 40.f, (float)(f % 30));
            PathLineTo(p, 110.f, (float)((f * 3) % 35));
            PathStroke(&paint, p, 1.f, Rgba{0x33, 0x66, 0x99, 255});
            PathFree(p);
        }
        Bounds damage = {};
        scene::FrameEnd(&paint, &damage);
        if (PaintTargetBeginOffscreen(&paint, 120, 40)) {
            scene::Replay(&paint, nullptr);
            utassert(PaintTargetEndOffscreen(&paint, pixels));
        }
    }
    utassert(scene::Stats(&paint).pathCacheLive <= 60);
    scene::Free(&paint);
    PaintAppFree(paint.pa);
#endif
}

#if !GPUI_OS_WASM
static Bounds gMovedClip;
static float gMovedY = 0;
static int gMoves = 0;

static bool OpaqueYes(RenderImage*) {
    return true;
}

static bool MoveRecorded(PaintCtx*, Bounds clip, float dx, float dy) {
    utassert(dx == 0);
    gMovedClip = clip;
    gMovedY = dy;
    gMoves++;
    return true;
}

static bool SameBox(Bounds a, Bounds b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

// One frame of a page tile under a status box, as a backend ends it.
static void RetainedTileFrame(PaintCtx* paint, RenderImage* tile,
                              RetainedFrame* frame, float y, Rgba status,
                              bool hadOverlay) {
    paint->retained = frame;
    scene::FrameBegin(paint);
    scene::RecClear(paint, Rgba8(255, 255, 255, 255));
    scene::RecImageDraw(paint, tile, Bounds{0, y, 300, 300}, 0);
    scene::RecFillRect(paint, 340, 20, 40, 10, status);
    PaintSceneFinish(paint, hadOverlay);
    paint->retained = nullptr;
}
#endif

// SetX11Options' partial redraw: the scene names what changed since the last
// frame of a buffer that keeps its pixels, and moves a scrolled tile.
static void RetainedFramesMoveScrolledTiles() {
#if !GPUI_OS_WASM
    TestSuite("scene retained frame");
    PaintCtx paint = {};
    paint.pa = PaintAppNew();
    utassert(paint.pa);
    if (!paint.pa) return;
    paint.viewW = paint.viewH = 400;
    paint.dpi = 96.f;
    Vec<uint8_t> bgra;
    utassert(VecResize(bgra, 300 * 300 * 4));
    memset(bgra.els, 255, (size_t)len(bgra));
    RenderImage* tile = RenderImageFromBgra(paint.pa, bgra.els, 300, 300);
    VecReset(bgra);
    utassert(tile);
    Rgba red = Rgba8(255, 0, 0, 255);
    Rgba blue = Rgba8(0, 0, 255, 255);
    // One target throughout: freeing one may drop what the scene remembers.
    bool started = tile && PaintTargetBeginOffscreen(&paint, 400, 400);
    utassert(started);
    if (started) {
        gMoves = 0;
        // nothing to compare with: all of it
        RetainedFrame first;
        first.opaque = OpaqueYes;
        first.move = MoveRecorded;
        RetainedTileFrame(&paint, tile, &first, 20, red, false);
        utassert(first.valid && SameBox(first.damage, {0, 0, 400, 400}));
        utassert(gMoves == 0);

        // the same again: nothing to present
        RetainedFrame same = {};
        same.opaque = OpaqueYes;
        same.move = MoveRecorded;
        RetainedTileFrame(&paint, tile, &same, 20, red, false);
        utassert(same.valid && same.damage.w == 0 && same.damage.h == 0);

        // only the box changed: it, and two DIPs for its antialiased edge
        RetainedFrame box = {};
        box.opaque = OpaqueYes;
        box.move = MoveRecorded;
        RetainedTileFrame(&paint, tile, &box, 20, blue, false);
        utassert(box.valid && SameBox(box.damage, {338, 18, 44, 14}));
        utassert(gMoves == 0);

        // the tile went up by 10: its inside moves
        RetainedFrame up = {};
        up.opaque = OpaqueYes;
        up.move = MoveRecorded;
        RetainedTileFrame(&paint, tile, &up, 10, blue, false);
        utassert(gMoves == 1 && gMovedY == -10);
        utassert(SameBox(gMovedClip, {2, 12, 296, 306}));
        utassert(up.valid && SameBox(up.damage, {0, 8, 302, 314}));

        // half a DIP is not a move of whole pixels
        RetainedFrame half = {};
        half.opaque = OpaqueYes;
        half.move = MoveRecorded;
        RetainedTileFrame(&paint, tile, &half, 10.5f, blue, false);
        utassert(half.valid && gMoves == 1);

        // At two pixels to a DIP it is one, once a frame at that scale has
        // been kept to compare with.
        paint.dpi = 192.f;
        RetainedFrame scaled = {};
        scaled.opaque = OpaqueYes;
        scaled.move = MoveRecorded;
        RetainedTileFrame(&paint, tile, &scaled, 10.5f, red, false);
        utassert(scaled.valid && gMoves == 1);
        RetainedFrame pixel = {};
        pixel.opaque = OpaqueYes;
        pixel.move = MoveRecorded;
        RetainedTileFrame(&paint, tile, &pixel, 10, red, false);
        utassert(pixel.valid && gMoves == 2 && gMovedY == -.5f);
        utassert(SameBox(gMovedClip, {2, 12, 296, 296.5f}));

        // At 1.25 it moves by whole pixels as well: five of them.
        paint.dpi = 120.f;
        RetainedFrame five = {};
        five.opaque = OpaqueYes;
        five.move = MoveRecorded;
        RetainedTileFrame(&paint, tile, &five, 14, red, false);
        utassert(five.valid && gMoves == 3 && gMovedY == 4);
        // and not by three quarters of one
        RetainedFrame part = {};
        part.opaque = OpaqueYes;
        part.move = MoveRecorded;
        RetainedTileFrame(&paint, tile, &part, 14.6f, red, false);
        utassert(part.valid && gMoves == 3);
        paint.dpi = 96.f;

        // The last frame drew its popups in a native overlay, so this buffer
        // never had them: all of it is drawn and presented.
        RetainedFrame after = {};
        after.opaque = OpaqueYes;
        after.move = MoveRecorded;
        RetainedTileFrame(&paint, tile, &after, 0.5f, blue, true);
        utassert(!after.valid && gMoves == 3);
        Vec<uint8_t> pixels;
        utassert(VecResize(pixels, 400 * 400 * 4));
        utassert(PaintTargetEndOffscreen(&paint, pixels.els));
        VecReset(pixels);
    }
    if (tile) RenderImageRelease(tile);
    scene::Free(&paint);
    PaintAppFree(paint.pa);
#endif
}

static void ImageConversionMatchesScalarPixels() {
    TestSuite("SIMD image conversion");
    // All color/alpha pairs, with distinct adjacent alphas to catch lane
    // shuffles. Unaligned buffers and odd strides exercise every row offset.
    uint8_t input[4 * 256 + 8];
    uint8_t out[4 * 256 + 8];
    for (int c = 0; c < 256; c++) {
        for (int a = 0; a < 256; a++) {
            uint8_t* p = input + 1 + a * 4;
            p[0] = (uint8_t)c;
            p[1] = (uint8_t)(255 - c);
            p[2] = (uint8_t)(c ^ a);
            p[3] = (uint8_t)a;
        }
        PaintCopyBgraRows(out + 3, 1024, input + 1, 1024, 256, 1,
                          BgraFormat::Straight);
        for (int a = 0; a < 256; a++) {
            const uint8_t* p = out + 3 + a * 4;
            utassert(p[0] == (c * a + 127) / 255 &&
                     p[1] == ((255 - c) * a + 127) / 255 &&
                     p[2] == ((c ^ a) * a + 127) / 255 && p[3] == a);
        }
    }

    for (int i = 0; i < (int)sizeof(input); i++) input[i] = (uint8_t)(73 * i);
    for (int w = 1; w <= 33; w++) {
        for (int bpp = 3; bpp <= 4; bpp++) {
            BgraFormat fmt = bpp == 3 ? BgraFormat::Bgr24 : BgraFormat::Straight;
            int ss = w * bpp + 1;
            int ds = w * 4 + 3;
            memset(out, 0xab, sizeof(out));
            PaintCopyBgraRows(out + 1, ds, input + 3, ss, w, 3, fmt);
            for (int y = 0; y < 3; y++) {
                const uint8_t* s = input + 3 + y * ss;
                const uint8_t* d = out + 1 + y * ds;
                for (int x = 0; x < w; x++, s += bpp, d += 4) {
                    int a = bpp == 3 ? 255 : s[3];
                    utassert(d[0] == (s[0] * a + 127) / 255 &&
                             d[1] == (s[1] * a + 127) / 255 &&
                             d[2] == (s[2] * a + 127) / 255 && d[3] == a);
                }
                utassert(d[0] == 0xab && d[1] == 0xab && d[2] == 0xab);
            }
        }
    }
}

static void ConvertsImageRowsToPremultipliedBgra() {
    TestSuite("BGRA image input");
    // Include a zero alpha pixel, partial alpha and an opaque pixel. The
    // fourth byte of BGRX must be ignored even when it is zero.
    const uint8_t src[] = {7, 9, 11, 0, 3, 128, 255, 128, 8, 6, 4, 255};
    const uint8_t straight[] = {0, 0, 0, 0, 2, 64, 128, 128, 8, 6, 4, 255};
    const uint8_t opaque[] = {7, 9, 11, 255, 3, 128, 255, 255, 8, 6, 4, 255};
    const uint8_t bgr[] = {7, 9, 11, 3, 128, 255, 8, 6, 4};
    auto check = [](BgraFormat format, const uint8_t* pixels, int row,
                    const uint8_t* want) {
        for (int pad = 0; pad <= 4; pad++) {
            uint8_t input[32] = {};
            memcpy(input, pixels, row);
            memcpy(input + row + pad, pixels, row);
            for (int stride = 12; stride <= 16; stride += 4) {
                uint8_t out[32];
                memset(out, 0xaa, sizeof(out));
                PaintCopyBgraRows(out, stride, input, row + pad, 3, 2, format);
                for (int y = 0; y < 2; y++) {
                    utassert(memcmp(out + y * stride, want, 12) == 0);
                    bool bulk = format == BgraFormat::Premultiplied &&
                                stride == row + pad && y == 0;
                    for (int i = 12; i < stride; i++) {
                        utassert(out[y * stride + i] == (bulk ? 0 : 0xaa));
                    }
                }
            }
        }
    };
    check(BgraFormat::Premultiplied, straight, 12, straight);
    check(BgraFormat::Straight, src, 12, straight);
    check(BgraFormat::Opaque, src, 12, opaque);
    check(BgraFormat::Bgr24, bgr, 9, opaque);

    auto invalid = [&](int w, int h, int stride, BgraFormat format) {
        utassert(!RenderImageFromBgra(nullptr, src, w, h, stride, format));
    };
    invalid(3, 1, 11, BgraFormat::Opaque);
    invalid(3, 1, 8, BgraFormat::Bgr24);
    invalid(1, 1, -1, BgraFormat::Straight);
    invalid(0, 1, 4, BgraFormat::Premultiplied);
    invalid(1, 0, 4, BgraFormat::Premultiplied);
    invalid(32768, 32768, 131072, BgraFormat::Opaque);
    utassert(!RenderImageFromBgra(nullptr, nullptr, 1, 1));
}

void TestScene() {
    ConvertsImageRowsToPremultipliedBgra();
    ImageConversionMatchesScalarPixels();
    DeferredContentMaskClipsHitboxes();
    DeferredLayersReplayAboveNativeChildren();
    ColoredTextSurvivesRecordingAndRestyling();
    ObjectFitMatchesGpuiGeometry();
    FailedImagesLayOutTheirFallback();
    ImageSourceVariantsResolveWithoutCopyingOwners();
    RecordedImagesSurviveCacheEviction();
    Direct2dImagesSurviveTargetRecreation();
    WindowsDecodePreservesSourceDimensions();
    DecodesAnimatedGifFrames();
    FrameComparisonBelongsToOnePaintContext();
    TextLayoutsHaveStableGenerations();
    RecordedTextOwnsItsLayout();
    PathPlacementRemainsPartOfTheFrameHash();
    StackingContextKeepsItsDescendantsTogether();
    OffscreenPathMaskIsReused();
    DynamicPathsAreSweptPromptly();
    RetainedFramesMoveScrolledTiles();
}
