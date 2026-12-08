/* wry/src/lib.rs — the public API of the `wry` crate.
 *
 * `src/wry/` is a C++ port of wry 0.57.3, the webview crate
 * gpui-kit's `crates/webview` (`gpui-webview`) drives. See
 * src/wry/readme.md for the file-for-file map and for what is deliberately
 * not ported, and cmd/run.ts (`wry`) for the pinned version.
 *
 *     wry::WebViewAttributes attrs;
 *     attrs.url = StrL("https://example.com");
 *     wry::WebView* wv = wry::WebViewNew(hwnd, &attrs, true);
 *     wry::WebViewSetBounds(wv, {{0, 0, true}, {800, 600, true}});
 *
 * Like src/taffy and src/markdown this is a port of a crate that has never
 * heard of gpui: it is written against base.h and its own header, and names
 * no gpui type. The parent window arrives as an opaque handle — Rust takes a
 * `raw_window_handle::HasWindowHandle`, here it is the `HWND` (or `NSView*`,
 * or the X11 window id) as a `void*`.
 *
 * Three shapes of the Rust do not survive the crossing, and each is written
 * out rather than approximated:
 *
 *   - `Result<T>`. There are no exceptions here, so every call that can fail
 *     answers `bool` (or null) and logs what went wrong through `logf`. The
 *     error *kinds* of `error.rs` are not modelled: nothing in the crate
 *     branches on one.
 *   - A closure that captures. Every handler is a plain function pointer plus
 *     the one `void*` its group carries, which is what `Func1` would give and
 *     what the tree writes anywhere a callback takes more than one argument.
 *   - The builder. `WebViewBuilder` is Rust's way of filling in
 *     `WebViewAttributes` one `with_*` at a time; a struct with defaults says
 *     the same thing in C++, so `WebViewAttributes` *is* the builder and
 *     `WebViewNew` is `build()` / `build_as_child()`.
 */

#ifndef GPUI_WRY_WRY_H_
#define GPUI_WRY_WRY_H_

#include "base.h"

// No webview backend: the browser, and Linux built without WebKitGTK
// (GPUI_HAVE_WEBKITGTK comes from cmd/build.ts's pkg-config probe).
// wry_unsupported.cpp answers the portable API once for both, and
// WebViewNew reports GPUI_WRY_UNSUPPORTED_REASON.
#if GPUI_OS_WASM
#define GPUI_WRY_UNSUPPORTED 1
#define GPUI_WRY_UNSUPPORTED_REASON "no webview backend on this platform"
#elif GPUI_OS_LINUX && !GPUI_HAVE_WEBKITGTK
#define GPUI_WRY_UNSUPPORTED 1
#define GPUI_WRY_UNSUPPORTED_REASON \
    "built without WebKitGTK, so there is no webview here"
#else
#define GPUI_WRY_UNSUPPORTED 0
#endif

namespace wry {

using base::Str;
using base::Vec;

// ─── dpi ─────────────────────────────────────────────────────────────────
//
// wry takes its geometry from the `dpi` crate, where a position or a size is
// either logical (DIPs, scaled by the window's DPI on the way in) or physical
// (device pixels, used as they are). Rust models that as an enum over two
// generic structs; here the discriminant is the `logical` field, since both
// arms hold the same two numbers.

struct Position {
    double x = 0;
    double y = 0;
    bool logical = true;
};

struct Size {
    double width = 0;
    double height = 0;
    bool logical = true;
};

/** `wry::Rect` — where a child webview sits inside its parent. */
struct Rect {
    Position position;
    Size size;
};

inline Position LogicalPosition(double x, double y) {
    return Position{x, y, true};
}
inline Position PhysicalPosition(double x, double y) {
    return Position{x, y, false};
}
inline Size LogicalSize(double w, double h) {
    return Size{w, h, true};
}
inline Size PhysicalSize(double w, double h) {
    return Size{w, h, false};
}

// ─── small types ─────────────────────────────────────────────────────────

/** `wry::RGBA`, which Rust spells as a `(u8, u8, u8, u8)` tuple. */
struct Rgba {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 0;
};

/** `wry::Theme` — what `prefers-color-scheme` reports to the page. */
enum class Theme : uint8_t {
    Dark,
    Light,
    Auto,
};

/** `wry::PageLoadEvent`. */
enum class PageLoadEvent : uint8_t {
    Started,
    Finished,
};

/** `webview2::ScrollBarStyle` — Windows only, ignored elsewhere. */
enum class ScrollBarStyle : uint8_t {
    Default,
    FluentOverlay,
};

/** `wry::MemoryUsageLevel` — Windows only. */
enum class MemoryUsageLevel : uint8_t {
    Normal,
    Low,
};

/** `wry::BackgroundThrottlingPolicy`. Only WebKit currently honours it,
    and only on macOS 14 or later. */
enum class BackgroundThrottlingPolicy : uint8_t {
    Disabled,
    Suspend,
    Throttle,
};

/** `proxy.rs`: `ProxyConfig` and its endpoint, folded into one struct
    because `ProxyKind::None` is what `Option<ProxyConfig>` said. */
enum class ProxyKind : uint8_t {
    None,
    Http,
    Socks5,
};

struct ProxyConfig {
    ProxyKind kind = ProxyKind::None;
    Str host;
    Str port;
};

/** `wry::InitializationScript`. */
struct InitializationScript {
    Str script;
    // Windows always injects into subframes as well; the field is here
    // because the API has it and the other backends honour it.
    bool forMainFrameOnly = true;
};

/** One HTTP header, as `http::HeaderMap` carries it. */
struct Header {
    Str name;
    Str value;
};

/** `http::Request<Vec<u8>>` as a custom protocol handler receives it. The
    strings and the body belong to the caller and last only for the call. */
struct Request {
    Str method;
    Str uri;
    const Header* headers = nullptr;
    int headerCount = 0;
    const uint8_t* body = nullptr;
    int bodyLen = 0;
};

/** `http::Response<Cow<'static, [u8]>>` as a handler answers with. The body
    and the header strings are read before `Respond` returns. */
struct Response {
    int status = 200;
    const Header* headers = nullptr;
    int headerCount = 0;
    const uint8_t* body = nullptr;
    int bodyLen = 0;
};

/** `wry::RequestAsyncResponder`. A handler either answers inside the call or
    keeps the responder and answers later — from another thread if it likes,
    which is why `Respond` hops to the thread that owns the webview. Exactly
    one `Respond` per responder; not answering leaves the request hanging. */
struct RequestResponder;
void Respond(RequestResponder* responder, const Response* response);

/** An entry of `WebViewAttributes::custom_protocols`. `id` is the webview's
    own id, which is what Rust passes as the first argument. */
struct CustomProtocol {
    Str name;
    void* ctx = nullptr;
    void (*handler)(void* ctx, Str id, const Request* request,
                    RequestResponder* responder) = nullptr;
};

/** A webview's own copy of its custom protocols, whose names it owns (heap):
    appending returns the entry's index, freeing drops every name. */
int CustomProtocolsAppendCopy(Vec<CustomProtocol>* protocols,
                              const CustomProtocol& protocol);
void CustomProtocolsFree(Vec<CustomProtocol>* protocols);
/** Hand a request to `protocol`'s handler; one without a handler answers
    500, which is what Rust's dispatch does for a missing closure. */
void CustomProtocolDispatch(const CustomProtocol& protocol, Str id,
                            const Request* request,
                            RequestResponder* responder);

struct WebView;

/** `wry::NewWindowResponse`. For Create, the handler writes the target
    WebView through its final out-parameter. */
enum class NewWindowResponse : uint8_t {
    Allow,
    Create,
    Deny,
};

/** `wry::NewWindowFeatures`. `opener` supplies the source WebView and its
    environment through `WebViewEnvironmentRaw`; `hasPosition` / `hasSize`
    are Rust's `Option`. */
struct NewWindowFeatures {
    bool hasPosition = false;
    double x = 0;
    double y = 0;
    bool hasSize = false;
    double width = 0;
    double height = 0;
    WebView* opener = nullptr;
    /** macOS `NewWindowOpener::target_configuration`, borrowed during the
        callback and accepted by `webviewConfiguration`. Null on Windows. */
    void* targetConfiguration = nullptr;
};

/** `with_download_started_handler`. `path` starts as WebView2's suggested
    absolute UTF-8 path and may be replaced for the duration of the call.
    Return true to accept the download at that path, false to cancel it. */
using DownloadStartedHandler = bool (*)(void* ctx, Str url, Str* path);

/** `with_download_completed_handler`. `path` is optional; macOS always
    passes null, matching the pinned Rust backend's `Option<PathBuf>`.
    All strings are borrowed for the duration of the call. */
using DownloadCompletedHandler = void (*)(void* ctx, Str url, const Str* path,
                                          bool success);

/** `wry::DragDropEvent`. Paths are present for Enter and Drop and borrowed
    only for the callback. Position is relative to the webview, with its origin
   at the top left. */
enum class DragDropKind : uint8_t {
    Enter,
    Over,
    Drop,
    Leave,
};

struct DragDropEvent {
    DragDropKind kind = DragDropKind::Leave;
    const Str* paths = nullptr;
    int pathCount = 0;
    int32_t x = 0;
    int32_t y = 0;
};

using DragDropHandler = bool (*)(void* ctx, const DragDropEvent* event);

/** The `cookie::Cookie` fields WebView exposes, without depending on the Rust
    cookie/time crates. Strings returned by a query are heap-owned and freed
    together with the list by `CookieListFree`; input strings are borrowed. */
enum class CookieSameSite : uint8_t {
    None,
    Lax,
    Strict,
};

struct Cookie {
    Str name;
    Str value;
    Str domain;
    Str path;
    bool hasHttpOnly = false;
    bool httpOnly = false;
    bool hasSecure = false;
    bool secure = false;
    bool hasSameSite = false;
    CookieSameSite sameSite = CookieSameSite::Lax;
    bool session = true;
    bool hasExpires = false;
    int64_t expiresUnixSeconds = 0;
    bool hasMaxAge = false;
    int64_t maxAgeSeconds = 0;
};

void CookieListFree(Vec<Cookie>* cookies);
/** Pure wkwebview policy seams, also used by the backend and tests. */
bool MacCookieMatchesUrl(const Cookie* cookie, Str scheme, Str domain);
Str MacDownloadFileNameTemp(Str suggested, int collision);

// ─── attributes ──────────────────────────────────────────────────────────

/** The handler half of `WebViewAttributes`. Every backend's `WebView`
    derives from it too, so `WebViewNew` keeps the whole set with one
    assignment: `WebViewHandlersSet(wv, attrs)`. */
enum class PermissionKind : uint8_t {
    Microphone,
    Camera,
    Geolocation,
    Notifications,
    ClipboardRead,
    DisplayCapture,
    Midi,
    Sensors,
    MediaKeySystemAccess,
    LocalFonts,
    WindowManagement,
    PointerLock,
    AutomaticDownloads,
    FileSystemAccess,
    Autoplay,
    Other,
};

enum class PermissionResponse : uint8_t {
    Default,
    Allow,
    Deny
};

struct WebViewHandlers {
    static bool AllowDownload(void*, Str, Str*) { return true; }

    /** The `void*` every handler below is called with. */
    void* ctx = nullptr;
    /** `window.ipc.postMessage(s)` from the page. `url` is the source. */
    void (*ipcHandler)(void* ctx, Str url, Str body) = nullptr;
    /** Return false to cancel the navigation. */
    bool (*navigationHandler)(void* ctx, Str url) = nullptr;
    void (*documentTitleChangedHandler)(void* ctx, Str title) = nullptr;
    void (*onPageLoadHandler)(void* ctx, PageLoadEvent event,
                              Str url) = nullptr;
    /** Windows: a process of the web view failed (WebView2's ProcessFailed);
        kind is COREWEBVIEW2_PROCESS_FAILED_KIND, 0 the browser process exited
        and the web view is gone, 1 the page's render process exited. */
    void (*processFailedHandler)(void* ctx, int kind) = nullptr;
    /** Wry's default closure accepts every download at its suggested path. */
    DownloadStartedHandler downloadStartedHandler = AllowDownload;
    DownloadCompletedHandler downloadCompletedHandler = nullptr;
    DragDropHandler dragDropHandler = nullptr;
    PermissionResponse (*permissionHandler)(void* ctx,
                                            PermissionKind kind) = nullptr;
    /** `window.open`. Null denies every request, which is what wry's
        `NewWindowRequested` handler does when no closure is set. */
    NewWindowResponse (*newWindowReqHandler)(
        void* ctx, Str url, const NewWindowFeatures* features,
        WebView** createdWebView) = nullptr;
};

PermissionResponse WebViewMediaPermission(const WebViewHandlers* handlers,
                                          bool audio, bool video);

/** Copy the handlers of `attrs` into a backend webview (which derives from
    `WebViewHandlers`). */
inline void WebViewHandlersSet(WebViewHandlers* dst,
                               const WebViewHandlers* attrs) {
    *dst = *attrs;
}

/** `wry::WebViewAttributes` and, below the line, the Windows half of
    `WebViewBuilderExtWindows`. Every default here is the one
    `WebViewAttributes::default()` sets.

    Nothing in this struct is copied until `WebViewNew`, and only what a
    backend keeps outlives it: the strings and vectors must stay alive for
    that call, and the handler `ctx` for as long as the webview does. For a
    Rust `Option<String>`, a null `Str::s` is `None`; a present empty `Str` is
    `Some("")`. */
struct WebViewAttributes : WebViewHandlers {
    /** Passed to a custom protocol handler; defaults to the container HWND
        written out, the way Rust defaults it. */
    Str id;
    /** `WebContext::new(data_directory)`. On Windows a web context is its
        data directory and nothing else, so the directory is the field. */
    Str dataDirectory;
    Str userAgent;
    bool visible = true;
    bool transparent = false;
    bool hasBackgroundColor = false;
    Rgba backgroundColor;
    /** Loaded if set. Data URLs are not supported; use `html`. */
    Str url;
    /** Headers for `url`, if any. */
    const Header* headers = nullptr;
    int headerCount = 0;
    /** Loaded if `url` is empty. */
    Str html;
    bool zoomHotkeysEnabled = false;
    bool generalAutofillEnabled = true;
    const InitializationScript* initializationScripts = nullptr;
    int initializationScriptCount = 0;
    const CustomProtocol* customProtocols = nullptr;
    int customProtocolCount = 0;

    bool clipboard = false;
#if defined(DEBUG) || defined(_DEBUG)
    bool devtools = true;
#else
    bool devtools = false;
#endif
    /** macOS only; kept so an attribute set is portable. */
    bool acceptFirstMouse = false;
    bool backForwardNavigationGestures = false;
    bool incognito = false;
    bool autoplay = true;
    ProxyConfig proxyConfig;
    bool focused = true;
    /** Rust's `bounds: Option<Rect>`; defaults to `Some(200×200)`. */
    bool hasBounds = true;
    /** Only honoured by a child webview when `hasBounds` is true. */
    Rect bounds = {{0, 0, true}, {200, 200, true}};
    /** `with_background_throttling`; false is Rust's `None`. */
    bool hasBackgroundThrottling = false;
    BackgroundThrottlingPolicy backgroundThrottling =
        BackgroundThrottlingPolicy::Disabled;
    bool javascriptDisabled = false;

    // ── WebViewBuilderExtDarwin / WebViewBuilderExtMacos ──
    /** A persistent WKWebsiteDataStore identifier. macOS 14+ only;
        incognito takes precedence. */
    bool hasDataStoreIdentifier = false;
    uint8_t dataStoreIdentifier[16] = {};
    /** Only affects a non-child webview in a hidden-titlebar window. */
    bool hasTrafficLightInset = false;
    Position trafficLightInset;
    /** `with_allow_link_preview`; WebKit's default is true. */
    bool allowLinkPreview = true;
    /** Optional `WKWebViewConfiguration*`, kept opaque so this header remains
        portable and independent of Objective-C headers. The caller retains
        it through `WebViewNew`. */
    void* webviewConfiguration = nullptr;

    // ── WebViewBuilderExtWindows ──
    /** Null means wry's own default arguments; non-null empty is explicit. */
    Str additionalBrowserArgs;
    bool browserAcceleratorKeys = true;
    bool defaultContextMenus = true;
    bool hasTheme = false;
    Theme theme = Theme::Auto;
    /** Serve custom protocols over `https://<scheme>.host/` rather than
        `http://<scheme>.host/`. */
    bool useHttpsScheme = false;
    ScrollBarStyle scrollBarStyle = ScrollBarStyle::Default;
    bool browserExtensionsEnabled = false;
    /** Null is Rust's `None`; non-null empty is an explicit empty path. */
    Str extensionPath;
    /** Optional borrowed `ICoreWebView2Environment*`, normally obtained from
        `WebViewEnvironmentRaw`. Windows AddRefs it during construction. */
    void* webviewEnvironment = nullptr;
};

// ─── the webview ─────────────────────────────────────────────────────────

/** `WebViewBuilder::build` (asChild false) / `build_as_child` (asChild true).
    `parentWindow` is the platform window handle: an `HWND` on Windows, an
    `NSView*` on macOS, the X11 window id on Linux.

    A webview built as a child sits at `attrs.bounds` inside the parent and is
    moved by `WebViewSetBounds`; one built otherwise fills the parent and
    follows it, which it does by subclassing the parent window.

    Returns null if the webview could not be created, having logged why. */
WebView* WebViewNew(void* parentWindow, const WebViewAttributes* attrs,
                    bool asChild);
/** `Drop for WebView`. */
void WebViewFree(WebView* webview);

/** `WebView::id`. */
Str WebViewId(WebView* webview);
/** `WebView::evaluate_script`. */
bool WebViewEval(WebView* webview, Str js);
/** `WebView::evaluate_script_with_callback`. The result is the script's
    value as JSON, and the callback runs on the thread that owns the
    webview. */
bool WebViewEvalWithCallback(WebView* webview, Str js, void* ctx,
                             void (*callback)(void* ctx, Str result));
/** `WebView::url`. Temp-arena backed; empty if it could not be read. */
Str WebViewUrlTemp(WebView* webview);
/** `WebView::load_url`. */
bool WebViewLoadUrl(WebView* webview, Str url);
/** `WebView::load_url_with_headers`. */
bool WebViewLoadUrlWithHeaders(WebView* webview, Str url, const Header* headers,
                               int headerCount);
/** `WebView::load_html`. */
bool WebViewLoadHtml(WebView* webview, Str html);
/** `WebView::reload`. */
bool WebViewReload(WebView* webview);
bool WebViewGoBack(WebView* webview);
bool WebViewGoForward(WebView* webview);
bool WebViewCanGoBack(WebView* webview, bool* out);
bool WebViewCanGoForward(WebView* webview, bool* out);
/** `WebView::bounds`. Physical, the way Rust reports them. */
bool WebViewBounds(WebView* webview, Rect* out);
/** `WebView::set_bounds`. */
bool WebViewSetBounds(WebView* webview, Rect bounds);
#if GPUI_OS_MAC || (GPUI_OS_LINUX && !GPUI_WRY_UNSUPPORTED)
#define GPUI_WRY_CLIPPED_CHILD 1
// Both rectangles are relative to the parent. Clip the child without
// changing the web page's viewport size or local coordinates.
bool WebViewSetClippedBounds(WebView* webview, Rect document, Rect visible);
// Expose the union of the visible pieces in the clip container's local
// logical coordinates. A null array restores the full clip rectangle.
bool WebViewSetVisibleRegion(WebView* webview, const Rect* pieces, int count);
#else
#define GPUI_WRY_CLIPPED_CHILD 0
#endif
#if GPUI_OS_MAC || \
    (GPUI_WRY_CLIPPED_CHILD && defined(GPUI_HAVE_X11_NATIVE_OVERLAY))
#define GPUI_WRY_INPUT_REGION 1
// Restrict hits to the pieces while the native page continues to draw
// throughout the clip rectangle.
bool WebViewSetInputRegion(WebView* webview, const Rect* pieces, int count);
#else
#define GPUI_WRY_INPUT_REGION 0
#endif
#if GPUI_OS_WINDOWS || GPUI_WRY_CLIPPED_CHILD
#define GPUI_WRY_SNAPSHOT 1
// Capture the visible document viewport at the browser's native scale. The
// UI-thread callback receives borrowed PNG bytes, or nullptr on failure.
// Completion is delivered once, including when starting the request fails.
using WebViewSnapshotFn = void (*)(void*, const uint8_t*, int);
void WebViewSnapshot(WebView* webview, void* user, WebViewSnapshotFn complete);
#else
#define GPUI_WRY_SNAPSHOT 0
#endif
/** `WebView::set_visible`. */
bool WebViewSetVisible(WebView* webview, bool visible);
/** `WebView::focus`. */
bool WebViewFocus(WebView* webview);
/** `WebView::focus_parent`. */
bool WebViewFocusParent(WebView* webview);
/** `WebView::zoom`. */
bool WebViewZoom(WebView* webview, double scaleFactor);
/** The page zoom a script asked for (`WebView::set_zoom`). On Linux that
    factor multiplies the GPUI-scale match; elsewhere it is `WebViewZoom`.
    `1` is the page's natural size. */
bool WebViewSetUserZoom(WebView* webview, double zoom);
/** Linux page zoom so CSS pixels match GPUI's scale, times the user zoom.
    GDK's factor is an integer, so a fractional GPUI scale would otherwise
    draw the page large. Other platforms already share the window scale and
    leave the page alone. */
bool WebViewMatchPageScale(WebView* webview, float gpuiScale);
/** Why the last `WebViewNew` failed, or empty. A static sentence. */
Str WebViewLastError();
/** Sets `WebViewLastError`. `message` is a literal, or null to clear it. */
void WebViewSetLastError(const char* message);
/** A press on the page, in the webview's own coordinates, with GDK's scale.
    Linux forwards it so an overlay that closes on an outside click hears
    the page. Other platforms leave this unset. */
typedef void (*WebViewPageClick)(void* user, int button, float x, float y,
                                 float gdkScale);
void WebViewSetPageClick(WebView* webview, WebViewPageClick fn, void* user);
/** `WebView::set_background_color`. */
bool WebViewSetBackgroundColor(WebView* webview, Rgba color);
/** The colour scheme the page sees in `prefers-color-scheme`. Windows is
    WebView2's preferred colour scheme, macOS the view's `NSAppearance`,
    Linux GTK's process-wide prefer-dark setting. `Theme::Auto` follows the
    system again. */
bool WebViewSetTheme(WebView* webview, Theme theme);
/** `WebViewExtWindows::set_memory_usage_level`. */
bool WebViewSetMemoryUsageLevel(WebView* webview, MemoryUsageLevel level);
/** `WebViewExtWindows::reparent`. */
bool WebViewReparent(WebView* webview, void* parentWindow);

#if GPUI_OS_LINUX
// A host that owns an X11 parent calls this before destroying it. Live GTK
// controls are moved to the root unmapped and stay valid for their owners.
#if GPUI_WRY_UNSUPPORTED
inline void WebViewDetachX11Children(void*) {}
#else
void WebViewDetachX11Children(void* parentWindow);
#endif
#endif
/** `WebViewExtMacOS::set_traffic_light_inset`. Other platforms answer false;
    a child webview answers true without changing the window, as wry does. */
bool WebViewSetTrafficLightInset(WebView* webview, Position position);
/** `WebView::print`. */
bool WebViewPrint(WebView* webview);
/** `WebView::clear_all_browsing_data`. */
bool WebViewClearAllBrowsingData(WebView* webview);
/** `WebView::cookies` and `cookies_for_url`. `out` must be empty or a list
    previously returned here; it is replaced and owns all returned strings. */
bool WebViewCookies(WebView* webview, Vec<Cookie>* out);
bool WebViewCookiesForUrl(WebView* webview, Str url, Vec<Cookie>* out);
bool WebViewSetCookie(WebView* webview, const Cookie* cookie);
bool WebViewDeleteCookie(WebView* webview, const Cookie* cookie);
/** `WebView::open_devtools` / `close_devtools` / `is_devtools_open`. */
void WebViewOpenDevtools(WebView* webview);
void WebViewCloseDevtools(WebView* webview);
bool WebViewIsDevtoolsOpen(WebView* webview);

#if GPUI_OS_WINDOWS
/** Borrowed WebView2 objects corresponding to `WebViewExtWindows`. They stay
    valid until `WebViewFree`; an environment passed back in attributes is
    AddRef'd by `WebViewNew`. */
void* WebViewControllerRaw(WebView* webview);
void* WebViewEnvironmentRaw(WebView* webview);
void* WebViewNativeRaw(WebView* webview);
#elif GPUI_OS_MAC
/** Borrowed WKWebView, matching `WebViewExtMacOS::webview`. */
void* WebViewNativeRaw(WebView* webview);
#endif

// ─── the custom protocol work-around ─────────────────────────────────────
//
// WebView2 only knows the standard schemes, so `wry://path` is tunnelled as
// `http://wry.path` and turned back at the edges — `is_work_around_uri` and
// the two `replace` helpers beside it in webview2/mod.rs. They are out here,
// rather than inside the backend, because they are string work with a test
// of the crate's own over them (`checks_if_custom_protocol_uri`). Every URI
// they hand back is temp-arena backed.

/** `{http_or_https}://{protocol}.` — what a custom protocol's URIs are
    rewritten to start with. */
Str WorkAroundUriPrefix(Str httpOrHttps, Str protocol);
/** Whether this URI is one of that protocol's, rewritten. */
bool IsWorkAroundUri(Str uri, Str httpOrHttps, Str protocol);
/** `{protocol}://x` -> `{http_or_https}://{protocol}.x`, and the reverse. */
Str ApplyUriWorkAround(Str uri, Str httpOrHttps, Str protocol);
Str RevertUriWorkAround(Str uri, Str httpOrHttps, Str protocol);

// ─── the WebKitGTK helpers ───────────────────────────────────────────────
//
// String and number work out of webkitgtk/, out here for the same reason as
// the work-around above: tests/WryTests.cpp runs on every platform, and on a
// machine with no display or no WebKitGTK this is the part of the Linux
// backend that can be checked at all. Every string they answer is temp-arena
// backed.

/** The proxy URI `new_gtk` hands WebKit: `http://host:port` or
    `socks5://host:port`; empty for `ProxyKind::None`. */
Str ProxyUriTemp(const ProxyConfig* proxy);
/** drag_drop.rs's `path_buf_from_uri`: a `text/uri-list` entry to a path —
    `file://` dropped and the rest percent-decoded. */
Str PathFromFileUriTemp(Str uri);
/** web_context.rs's download destination name: the suggested file name
    split at its first `.` into a stem and an extension that keeps the dot,
    with the stem `Unknown` when WebKit suggested the payload of a `data:`
    URL as the name. */
void DownloadFileNameParts(Str uri, Str suggested, Str* stem, Str* ext);
/** `scale_factor_from_x11`: the screen's DPI, from its width in pixels and
    in millimetres, over 96. 1 when the screen does not know its size. */
double ScaleFactorFromScreen(int widthPx, int widthMm);

/** synthetic_mouse_events.rs: what WebKitGTK does not do for mouse buttons
    8 and 9 (back and forward), done in the page. `buttons` is the DOM
    `MouseEvent.buttons` bit set, already including those two. */
struct SyntheticMouseEvent {
    bool pressed = false;
    /** The X11 button, 8 (back) or 9 (forward). */
    int button = 8;
    int x = 0;
    int y = 0;
    int buttons = 0;
    int detail = 1;
    bool ctrlKey = false;
    bool altKey = false;
    bool shiftKey = false;
    bool metaKey = false;
};
Str SyntheticMouseEventJsTemp(const SyntheticMouseEvent* ev);

// ─── the second event loop ───────────────────────────────────────────────
//
// Rust's Linux backend runs inside GTK's main loop: tao's event loop *is*
// GTK's. This tree's Linux loop is its own, over a raw X11 connection, so
// WebKitGTK's GLib main context is turned from inside it — the way GLib lets
// any foreign loop do it, prepare / query, poll, check / dispatch — instead
// of the other way round. On every other backend the OS loop already turns
// the webview (or there is none), and both calls are the no-ops below.

/** `struct pollfd`'s layout, which is also `GPollFD`'s. */
struct PollFd {
    int fd;
    uint16_t events;
    uint16_t revents;
};
/** Before the host blocks: the descriptors to watch beside its own (owned
    here, valid until `EventLoopDispatch`) and, lowered in `*timeoutMs` if
    sooner (-1 there is no limit), how long it may sleep. Answers 0 while no
    webview has been made. */
int EventLoopPrepare(PollFd** fds, int* timeoutMs);
/** After the host's poll has written each `revents`: run what is ready. */
void EventLoopDispatch();
#if GPUI_OS_WINDOWS || GPUI_OS_MAC || GPUI_WRY_UNSUPPORTED
inline int EventLoopPrepare(PollFd** fds, int* timeoutMs) {
    (void)timeoutMs;
    *fds = nullptr;
    return 0;
}
inline void EventLoopDispatch() {}
#endif

/** `wry::webview_version`. Temp-arena backed; empty when there is no webview
    runtime on this machine, which is the one thing worth checking before
    building a view around one. */
Str WebViewVersionTemp();
/** Whether a webview can be created at all on this platform and machine. */
bool WebViewAvailable();

} // namespace wry

#endif // GPUI_WRY_WRY_H_
