/* wry/src/webview2/mod.rs's own test module: `checks_if_custom_protocol_uri`,
 * over the URI work-around a custom protocol goes through on Windows.
 *
 * The two `replace` helpers beside it carry no test upstream; the round trip
 * is asserted here because they are what the request handler and the initial
 * navigation each use one half of, and a mismatch between them would only
 * show up as a page that never loads. */

#include "Test.h"

static void AssignWebViewHandle(WebViewHandle* to, const WebViewHandle* from) {
    *to = *from;
}

struct WebViewReleaseProbe {
    Entity<WebView> web;
    int clicks = 0;

    static void Click(WebViewReleaseProbe* self, Ctx*, const ClickEvent*) {
        self->clicks++;
    }

    static El* Render(WebViewReleaseProbe* self, Ctx* cx) {
        if (!self->web.IsValid()) {
            self->web = EntityNewState<WebView>(cx->app);
            auto* web = self->web.Get(cx);
            web->app = cx->app;
            web->window = cx->win;
            web->focus = FocusHandleNew(cx);
        }
        return Div(cx->a)
            ->SizeFull()
            ->Child(Div(cx->a)
                        ->PathClick(StrL("under-webview"))
                        ->W(80)
                        ->H(50)
                        ->OnClick(Listen(cx, &Click)))
            ->Child(WebViewEl(self->web, cx)->Absolute()->Inset0());
    }
};

static void MissingNativeWebViewLeavesThePointerTargetReachable() {
    App* app = TestAppNew();
    auto view = EntityNew<WebViewReleaseProbe>(app);
    Window* win = TestWindowOpen(app, view, 240, 120, 1);
    auto* self = view.Get(app);
    WebView* web = self->web.Get(app);
    utassert(!WebViewSetBounds(
        web, {wry::LogicalPosition(15, 10), wry::LogicalSize(180, 80)}));
    utassert(!WebViewSetGeometry(web, {15, 10, 180, 80}, {0, 0, 100, 50}));
    utassert(!WebViewSetVisible(web, false));
    utassert(!WebViewBack(web));
    utassert(!WebViewForward(web));
    utassert(WebViewVisible(web));
    // Even a logically visible element needs a native surface to block.
    TestSimulateClick(win, {20, 20});
    utassert(self->clicks == 1);
    TestFlushEffects(app);
    utassert(win->invalidations == 0);

    EntityDrop(app, self->web.id);
    utassert(win->invalidations > 0);
    TestFlushEffects(app);
    TestSimulateClick(win, {20, 20});
    utassert(self->clicks == 2);
    TestAppFree(app);
}

struct WebViewFocusProbe {
    FocusHandle parent = {};
    Entity<WebView> web;
    bool omitWebView = false;
    bool adopt = false;

    static El* Render(WebViewFocusProbe* self, Ctx* cx) {
        if (!self->web.IsValid()) {
            self->parent = FocusHandleNew(cx);
            wry::WebViewAttributes attrs = {};
            self->web = self->adopt ? WebViewAdopt(cx, nullptr)
                                    : WebViewNew(cx, &attrs);
        }
        El* root =
            Div(cx->a)->SizeFull()->TrackFocus(self->parent)->TabStop(false);
        if (!self->omitWebView) root->Child(WebViewEl(self->web, cx));
        return root;
    }
};

// crates/webview/src/lib.rs: Focusable and Render's track_focus.
static void WebViewTracksFocusWithoutATabStop(bool adopt) {
    App* app = TestAppNew();
    auto view = EntityNew<WebViewFocusProbe>(app);
    view.Get(app)->adopt = adopt;
    Window* win = TestWindowOpen(app, view, 240, 120, 1);
    auto* self = view.Get(app);
    FocusHandle focus = WebViewFocusHandle(self->web.Get(app));
    utassert(focus.IsValid());
    utassert(FocusHandleContains(win, self->parent, focus));
    bool tracked = false;
    for (const FocusRect& rect : win->focusEls) {
        if (rect.id == focus.id) tracked = !rect.tabStop && rect.focusOnPress;
    }
    utassert(tracked);
    FocusHandleFocus(win, focus);
    TestDraw(win);
    utassert(FocusHandleIsFocused(win, focus));
    utassert(FocusHandleContainsFocused(win, self->parent));
    self->omitWebView = true;
    AppInvalidate(win);
    TestDraw(win);
    utassert(!FocusHandleIsFocused(win, focus));
    utassert(!FocusHandleContains(win, self->parent, focus));

    self->omitWebView = false;
    AppInvalidate(win);
    TestDraw(win);
    FocusHandleFocus(win, focus);
    TestFlushEffects(app);
    utassert(FocusHandleIsFocused(win, focus));
    EntityDrop(app, self->web.id);
    utassert(win->invalidations > 0);
    TestFlushEffects(app);
    utassert(!FocusHandleContains(win, self->parent, focus));
    utassert(!FocusHandleIsFocused(win, focus));
    TestAppFree(app);
}

// crates/webview/src/composition.rs
// fractional_document_covers_the_clip_without_moving_its_top_edge. Rust's
// frame is bottom-up, where the top edge is origin.y + height; a wry rect is
// top-left, where it is origin.y.
static void FractionalDocumentCoversTheClipWithoutMovingItsTopEdge() {
    Bounds frame = WebViewDocumentFrame({-4.5f, 5.f, 200.25f, 140.5f});
    utassert(frame.w == 201.f && frame.h == 141.f);
    utassert(frame.x == -4.5f);
    utassert(frame.y == 5.f);
}

// crates/webview/src/windows.rs
// fractional_dpi_keeps_the_document_size_and_fully_visible_edge. The
// geometry is portable, so it is checked on every target.
static void FractionalDpiKeepsTheDocumentSizeAndFullyVisibleEdge() {
    Bounds document = {0.5f, 0.5f, 80.5f, 40.5f};
    Bounds visible = {10.5f, 0.5f, 70.5f, 30.f};
    wry::Rect bounds;
    int32_t clip[4] = {};
    utassert(WebViewWindowGeometry(document, visible, 1.25, &bounds, clip));
    utassert(!bounds.size.logical && bounds.size.width == 101 &&
             bounds.size.height == 51);
    utassert(clip[0] == 12 && clip[1] == 0 && clip[2] == 101 && clip[3] == 37);
    utassert(!WebViewWindowGeometry(document, document, 1.25, &bounds, clip));
}

static void WebViewRegionExcludesOverlappingOverlayBoxes() {
    Bounds viewport = {20, 30, 100, 100};
    Bounds overlays[] = {{70, 10, 50, 70}, {90, 60, 30, 70}};
    Vec<Bounds> region;
    WebViewVisibleRegion(viewport, overlays, 2, &region);
    float area = 0;
    for (Bounds b : region) {
        area += b.w * b.h;
        utassert(b.x >= 0 && b.y >= 0 && b.Right() <= 100 && b.Bottom() <= 100);
        utassert(!b.Contains({80, 40}));
    }
    utassertnear(area, 6000.f);
    // The backdrop draws only in the cutout, so a translucent page pixel
    // outside it is never drawn twice under the still-live child.
    Vec<Bounds> cutouts;
    WebViewVisibleRegion({0, 0, viewport.w, viewport.h}, region.els,
                         len(region), &cutouts);
    area = 0;
    for (Bounds b : cutouts) area += b.w * b.h;
    utassertnear(area, 4000.f);
    WebViewVisibleRegion(viewport, &viewport, 1, &region);
    utassert(len(region) == 0);
    WebViewVisibleRegion({0, 0, viewport.w, viewport.h}, region.els,
                         len(region), &cutouts);
    utassert(len(cutouts) == 1 && cutouts[0].w == viewport.w &&
             cutouts[0].h == viewport.h);
    WebViewVisibleRegion(viewport, nullptr, 0, &region);
    utassert(len(region) == 1 && region[0].Contains({80, 40}));
}

struct WebViewOverlayProbe {
    Vec<Bounds> seen;

    static void Finish(void* user, const Bounds* boxes, int count) {
        auto* self = static_cast<WebViewOverlayProbe*>(user);
        VecClear(self->seen);
        for (int i = 0; i < count; i++) VecAppend(self->seen, boxes[i]);
    }

    static void PaintNative(PaintCtx* ctx, El*, void* user) {
        VecAppend(ctx->nativeSurfacePaints,
                  PaintCtx::NativeSurfacePaint{&Finish, user,
                                               len(ctx->nativeOverlayBounds)});
    }

    static El* Render(WebViewOverlayProbe* self, Ctx* cx) {
        El* native = Div(cx->a)->SizeFull();
        native->customPaint = &PaintNative;
        native->customUser = self;
        return Div(cx->a)
            ->SizeFull()
            ->Child(native)
            ->Child(Div(cx->a)
                        ->Absolute()
                        ->Inset0()
                        ->Bg(RgbaTransparent())
                        ->Deferred())
            ->Child(Div(cx->a)
                        ->Absolute()
                        ->Left(20)
                        ->Top(30)
                        ->W(50)
                        ->H(40)
                        ->Bg(Rgba8(0, 0, 0, 255))
                        ->Deferred());
    }
};

static void NativeSurfacesReceiveDeferredPanelBounds() {
    App* app = TestAppNew();
    auto view = EntityNew<WebViewOverlayProbe>(app);
    TestWindowOpen(app, view, 240, 120);
    const auto& boxes = view.Get(app)->seen;
    utassert(len(boxes) == 1);
    if (len(boxes)) {
        utassert(boxes[0].Contains({30, 40}) && !boxes[0].Contains({10, 10}));
    }
    TestAppFree(app);
}

struct NativeSurfaceLifetimeProbe {
    EntityId owner;
    Entity<NativeSurfaceLifetimeProbe> sibling;
    bool mounted = true;
    int omissions = 0;
    int presses = 0;
    int windowPresses = 0;

    static void OnOmitted(NativeSurfaceLifetimeProbe* self, Ctx*, const void*) {
        self->omissions++;
    }

    static void MouseDown(NativeSurfaceLifetimeProbe* self, Ctx*,
                          const MouseDownEvent*) {
        self->presses++;
    }

    static void WindowMouseDown(NativeSurfaceLifetimeProbe* self, Ctx*,
                                const MouseDownEvent*) {
        self->windowPresses++;
    }

    static void Paint(PaintCtx* ctx, El*, void* user) {
        auto* self = static_cast<NativeSurfaceLifetimeProbe*>(user);
        Entity<NativeSurfaceLifetimeProbe> view{self->owner};
        WindowTrackPaintedNativeSurface(ctx->window, ListenTo(view, &OnOmitted),
                                        ListenTo(view, &MouseDown));
    }

    static El* Surface(Ctx* cx, NativeSurfaceLifetimeProbe* surface) {
        El* el = Div(cx->a)->Flex1();
        if (surface->mounted) {
            el->customPaint = &Paint;
            el->customUser = surface;
        }
        return el;
    }

    static El* Render(NativeSurfaceLifetimeProbe* self, Ctx* cx) {
        if (!self->sibling.IsValid()) {
            self->owner = cx->self;
            self->sibling = EntityNewState<NativeSurfaceLifetimeProbe>(cx->app);
            self->sibling.Get(cx)->owner = self->sibling.id;
            WindowOnMouseDown(cx->win, Listen(cx, &WindowMouseDown));
        }
        return Div(cx->a)
            ->SizeFull()
            ->FlexRow()
            ->Child(Surface(cx, self))
            ->Child(Surface(cx, self->sibling.Get(cx)));
    }
};

static void OmittedNativeSurfacesAreHiddenOnce() {
    App* app = TestAppNew();
    auto view = EntityNew<NativeSurfaceLifetimeProbe>(app);
    Window* win = TestWindowOpen(app, view, 240, 120);
    auto* self = view.Get(app);
    auto* sibling = self->sibling.Get(app);
    TestDraw(win);
    utassert(self->omissions == 0);
    TestSimulateClick(win, {20, 20});
    utassert(self->presses == 1 && sibling->presses == 1);
    utassert(self->windowPresses == 1);

    PlatformInput native = {};
    native.kind = PlatformInputKind::MouseDown;
    native.mouseDown.x = 20;
    native.mouseDown.y = 20;
    native.mouseDown.fromNativeSurface = true;
    WindowDispatchInput(win, &native);
    TestSimulateMouseUp(win, {20, 20});
    utassert(self->presses == 1 && sibling->presses == 1);
    utassert(self->windowPresses == 2);

    self->mounted = false;
    TestDraw(win);
    utassert(self->omissions == 1);
    TestSimulateClick(win, {20, 20});
    utassert(self->presses == 1 && sibling->presses == 2);
    utassert(self->windowPresses == 3);
    TestDraw(win);
    utassert(self->omissions == 1);
    self->mounted = true;
    TestDraw(win);
    utassert(self->omissions == 1);
    self->mounted = false;
    TestDraw(win);
    utassert(self->omissions == 2);
    TestAppFree(app);
}

static void MediaPermissionsRespectEachRequestedDevice() {
    using wry::PermissionKind;
    using wry::PermissionResponse;
    struct PermissionAnswers {
        PermissionResponse microphone;
        PermissionResponse camera;
        PermissionKind asked = PermissionKind::Other;
    };
    PermissionAnswers state = {PermissionResponse::Allow,
                               PermissionResponse::Deny};
    wry::WebViewAttributes options;
    utassert(options.generalAutofillEnabled);
    utassert(wry::WebViewMediaPermission(&options, true, false) ==
             PermissionResponse::Default);
    options.ctx = &state;
    options.permissionHandler = [](void* data, PermissionKind kind) {
        auto* answers = (PermissionAnswers*)data;
        answers->asked = kind;
        if (kind == PermissionKind::Microphone) return answers->microphone;
        if (kind == PermissionKind::Camera) return answers->camera;
        return PermissionResponse::Default;
    };
    utassert(wry::WebViewMediaPermission(&options, true, false) ==
             PermissionResponse::Allow);
    utassert(state.asked == PermissionKind::Microphone);
    utassert(wry::WebViewMediaPermission(&options, true, true) ==
             PermissionResponse::Deny);
    state.camera = PermissionResponse::Default;
    utassert(wry::WebViewMediaPermission(&options, true, true) ==
             PermissionResponse::Default);
    utassert(wry::WebViewMediaPermission(&options, false, false) ==
             PermissionResponse::Default);
    utassert(state.asked == PermissionKind::DisplayCapture);
}

void TestWryUri() {
    MediaPermissionsRespectEachRequestedDevice();
    TestSuite("wry_uri");
    MissingNativeWebViewLeavesThePointerTargetReachable();
    WebViewTracksFocusWithoutATabStop(false);
    WebViewTracksFocusWithoutATabStop(true);
    FractionalDocumentCoversTheClipWithoutMovingItsTopEdge();
    FractionalDpiKeepsTheDocumentSizeAndFullyVisibleEdge();
    WebViewRegionExcludesOverlappingOverlayBoxes();
    NativeSurfacesReceiveDeferredPanelBounds();
    OmittedNativeSurfacesAreHiddenOnce();

    // gpui-webview's owned raw handle is copyable even when empty. A real
    // handle follows the same operations while retaining the shared native
    // view.
    WebView empty;
    WebViewHandle handle = WebViewGetHandle(&empty);
    utassert(!handle.IsValid());
    utassert(handle.Raw() == nullptr);
    WebViewHandle copy = handle;
    utassert(!copy.IsValid());
    // Keep the self-assignment path covered without spelling `copy = copy`,
    // which Clang diagnoses under -Wself-assign-overloaded before it inlines.
    AssignWebViewHandle(&copy, &copy);
    utassert(copy.Raw() == nullptr);
    WebViewHandle assigned;
    assigned = copy;
    utassert(!assigned.IsValid());

    // `WebViewAttributes::default`, including the Darwin fields that live in
    // Rust's separate `PlatformSpecificWebViewAttributes` builder state.
    wry::WebViewAttributes attrs;
    utassert(attrs.visible);
    utassert(attrs.acceptFirstMouse == false);
    utassert(attrs.allowLinkPreview);
    utassert(!attrs.hasDataStoreIdentifier);
    utassert(!attrs.hasTrafficLightInset);
    utassert(!attrs.hasBackgroundThrottling);
    utassert(attrs.webviewConfiguration == nullptr);
    utassert(attrs.hasBounds);
    utassert(attrs.bounds.position.x == 0);
    utassert(attrs.bounds.position.y == 0);
    utassert(attrs.bounds.size.width == 200);
    utassert(attrs.bounds.size.height == 200);
    utassert(attrs.downloadStartedHandler != nullptr);
    Str downloadPath = StrL("download.bin");
    utassert(attrs.downloadStartedHandler(attrs.ctx, Str(), &downloadPath));
    utassert(attrs.downloadCompletedHandler == nullptr);
    utassert(attrs.dragDropHandler == nullptr);
    utassert(attrs.webviewEnvironment == nullptr);

    wry::Cookie cookie;
    utassert(cookie.session);
    utassert(!cookie.hasExpires);
    utassert(!cookie.hasMaxAge);
    utassert(!cookie.hasHttpOnly);
    utassert(!cookie.hasSecure);
    utassert(!cookie.hasSameSite);
    wry::Cookie matching;
    matching.domain = StrL("example.com");
    matching.path = StrL("/private");
    utassert(
        wry::MacCookieMatchesUrl(&matching, StrL("http"), StrL("example.com")));
    utassert(!wry::MacCookieMatchesUrl(&matching, StrL("https"),
                                       StrL("sub.example.com")));
    utassert(!wry::MacCookieMatchesUrl(&matching, StrL("https"), Str()));
    matching.hasSecure = true;
    matching.secure = true;
    utassert(!wry::MacCookieMatchesUrl(&matching, StrL("http"),
                                       StrL("example.com")));
    utassert(wry::MacCookieMatchesUrl(&matching, StrL("https"),
                                      StrL("example.com")));
    matching.domain = StrL("localhost");
    utassert(
        wry::MacCookieMatchesUrl(&matching, StrL("http"), StrL("localhost")));
    utassert(
        !wry::MacCookieMatchesUrl(&matching, StrL("ftp"), StrL("localhost")));
    utassert(StrEq(wry::MacDownloadFileNameTemp(StrL("r.tar.gz"), 0),
                   StrL("r.tar.gz")));
    utassert(StrEq(wry::MacDownloadFileNameTemp(StrL("r.tar.gz"), 1),
                   StrL("r (1).tar.gz")));
    utassert(StrEq(wry::MacDownloadFileNameTemp(StrL("README"), 2),
                   StrL("README (2)")));
    utassert(StrEq(wry::MacDownloadFileNameTemp(StrL(".config"), 1),
                   StrL(" (1).config")));
    Vec<wry::Cookie> cookies;
    cookie.name = StrDup(StrL("session"));
    cookie.value = StrDup(StrL("value"));
    cookie.domain = StrDup(StrL("example.com"));
    cookie.path = StrDup(StrL("/"));
    VecAppend(cookies, cookie);
    wry::CookieListFree(&cookies);
    utassert(len(cookies) == 0);

    // The crate's own case, verbatim.
    Str scheme = StrL("http");
    Str uri = StrL("http://wry.localhost/path/to/page");
    utassert(wry::IsWorkAroundUri(uri, scheme, StrL("wry")));
    utassert(!wry::IsWorkAroundUri(uri, scheme, StrL("asset")));

    // The prefix the filter is built from.
    utassert(base::StrEq(wry::WorkAroundUriPrefix(scheme, StrL("wry")),
                         StrL("http://wry.")));
    utassert(base::StrEq(wry::WorkAroundUriPrefix(StrL("https"), StrL("asset")),
                         StrL("https://asset.")));

    // What the initial navigation does to a `wry://` url, and what the
    // request handler undoes before the handler sees it.
    Str original = StrL("wry://localhost/path/to/page");
    Str applied = wry::ApplyUriWorkAround(original, scheme, StrL("wry"));
    utassert(base::StrEq(applied, StrL("http://wry.localhost/path/to/page")));
    utassert(base::StrEq(wry::RevertUriWorkAround(applied, scheme, StrL("wry")),
                         original.s));

    // Rust uses `str::replace`, not `strip_prefix`: nested URLs are rewritten
    // too, and revert makes the complete string round-trip.
    Str nested = StrL("wry://host/?next=wry://other#back=wry://host/");
    Str nestedApplied = wry::ApplyUriWorkAround(nested, scheme, StrL("wry"));
    utassert(base::StrEq(
        nestedApplied,
        StrL("http://wry.host/?next=http://wry.other#back=http://wry.host/")));
    utassert(base::StrEq(
        wry::RevertUriWorkAround(nestedApplied, scheme, StrL("wry")), nested));

    // A URI in another protocol is left where it is, both ways round.
    Str other = StrL("https://example.com/x");
    utassert(base::StrEq(wry::ApplyUriWorkAround(other, scheme, StrL("wry")),
                         other.s));
    utassert(base::StrEq(wry::RevertUriWorkAround(other, scheme, StrL("wry")),
                         other.s));

    // The https variant is a different prefix, so an http-tunnelled URI is
    // not one of its.
    utassert(!wry::IsWorkAroundUri(uri, StrL("https"), StrL("wry")));
}

// webkitgtk/'s string and number work (wry.cpp), and the parts of the Linux
// backend that answer without a display: the loop source before any webview
// exists, and whether the build has WebKitGTK at all.
void TestWryWebKitGtk() {
    TestSuite("wry_webkitgtk");

    // `new_gtk`'s proxy URI.
    wry::ProxyConfig proxy;
    utassert(len(wry::ProxyUriTemp(&proxy)) == 0);
    proxy.kind = wry::ProxyKind::Http;
    proxy.host = StrL("localhost");
    proxy.port = StrL("8080");
    utassert(
        base::StrEq(wry::ProxyUriTemp(&proxy), StrL("http://localhost:8080")));
    proxy.kind = wry::ProxyKind::Socks5;
    utassert(base::StrEq(wry::ProxyUriTemp(&proxy),
                         StrL("socks5://localhost:8080")));

    // drag_drop.rs's `path_buf_from_uri`.
    utassert(
        base::StrEq(wry::PathFromFileUriTemp(StrL("file:///tmp/a%20b.txt")),
                    StrL("/tmp/a b.txt")));
    utassert(base::StrEq(wry::PathFromFileUriTemp(StrL("/no/scheme")),
                         StrL("/no/scheme")));
    // UTF-8 comes back as the bytes it encodes; a stray % stays.
    utassert(base::StrEq(wry::PathFromFileUriTemp(StrL("file:///h%C3%A9/100%")),
                         StrL("/h\xC3\xA9/100%")));
    utassert(base::StrEq(wry::PathFromFileUriTemp(StrL("file:///x%zz")),
                         StrL("/x%zz")));

    // web_context.rs's download name: split at the *first* dot.
    Str stem;
    Str ext;
    wry::DownloadFileNameParts(StrL("https://x/r.tar.gz"), StrL("r.tar.gz"),
                               &stem, &ext);
    utassert(base::StrEq(stem, StrL("r")));
    utassert(base::StrEq(ext, StrL(".tar.gz")));
    wry::DownloadFileNameParts(StrL("https://x/README"), StrL("README"), &stem,
                               &ext);
    utassert(base::StrEq(stem, StrL("README")));
    utassert(len(ext) == 0);
    // The comment's own example: a nameless data: URL's payload is no name.
    wry::DownloadFileNameParts(StrL("data:attachment/text,sometext"),
                               StrL("text,sometext"), &stem, &ext);
    utassert(base::StrEq(stem, StrL("Unknown")));
    utassert(len(ext) == 0);
    wry::DownloadFileNameParts(StrL("data:attachment/text,sometext"),
                               StrL("notes.txt"), &stem, &ext);
    utassert(base::StrEq(stem, StrL("notes")));
    utassert(base::StrEq(ext, StrL(".txt")));

    // `scale_factor_from_x11`: 96 dpi is 1, and a screen that does not know
    // its size does not divide by zero.
    utassert(wry::ScaleFactorFromScreen(1920, 508) > 0.99 &&
             wry::ScaleFactorFromScreen(1920, 508) < 1.01);
    utassert(wry::ScaleFactorFromScreen(3840, 508) > 1.99);
    utassert(wry::ScaleFactorFromScreen(1920, 0) == 1.0);

    // synthetic_mouse_events.rs: button 8 is DOM button 3, 9 is 4.
    wry::SyntheticMouseEvent ev;
    ev.pressed = true;
    ev.button = 8;
    ev.x = 10;
    ev.y = 20;
    ev.buttons = 9;
    ev.ctrlKey = true;
    Str js = wry::SyntheticMouseEventJsTemp(&ev);
    utassert(StrFind(js, "document.elementFromPoint(10,20)") >= 0);
    utassert(StrFind(js, "new MouseEvent('mousedown'") >= 0);
    utassert(StrFind(js, "button: 3,") >= 0);
    utassert(StrFind(js, "buttons: 9,") >= 0);
    utassert(StrFind(js, "screenY: window.screenY + 20,") >= 0);
    utassert(StrFind(js, "ctrlKey: true,") >= 0);
    utassert(StrFind(js, "altKey: false,") >= 0);
    utassert(StrFind(js, "\"mousedown\" === \"mouseup\"") >= 0);
    ev.pressed = false;
    ev.button = 9;
    js = wry::SyntheticMouseEventJsTemp(&ev);
    utassert(StrFind(js, "new MouseEvent('mouseup'") >= 0);
    utassert(StrFind(js, "button: 4,") >= 0);

    // No webview yet, so there is no second loop to turn on any platform,
    // and the host's timeout is left alone.
    wry::PollFd* fds = (wry::PollFd*)&ev;
    int timeoutMs = 250;
    utassert(wry::EventLoopPrepare(&fds, &timeoutMs) == 0);
    utassert(fds == nullptr);
    utassert(timeoutMs == 250);
    wry::EventLoopDispatch();

#if GPUI_OS_LINUX
#if defined(GPUI_HAVE_WEBKITGTK) && GPUI_HAVE_WEBKITGTK
    // The library is loaded, not linked, so it may not be there. When it
    // loads, every function it is asked for was found and it answers without
    // a display: "2.44.1". Asked after that, the two agree.
    bool loaded = len(wry::WebViewVersionTemp()) >= 5;
    utassert(wry::WebViewAvailable() == loaded);
#else
    // Built without WebKitGTK: the soft dependency's absence is a stub that
    // says so, not a missing symbol.
    utassert(len(wry::WebViewVersionTemp()) == 0);
    utassert(!wry::WebViewAvailable());
#endif
#endif
}
