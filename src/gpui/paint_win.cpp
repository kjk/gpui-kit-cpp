/* Windows Paint.h front end: Direct2D on a D3D11 device over a flip-model
   swap chain, DirectWrite shaping, WIC decode. */

#include "gpui/bidi.h"
#include "gpui/paint.h"
#include "gpui/paint_backend.h"
#include "gpui/scene.h"
#include "sys/clock.h"

#include <d2d1.h>
#include <d2d1_1.h>
// ID2D1DeviceContext1 and ID2D1GeometryRealization, which is what makes a
// path cheap to fill twice. Windows 8.1 and up; PathRealize falls back when
// the QueryInterface fails.
#include <d2d1_2.h>
#include <d3d11.h>
#include <dwrite.h>
#include <dwrite_2.h>
#include <dxgi1_2.h>
#include <dcomp.h>
#include <math.h>
#include <wincodec.h>

namespace gpui {

static inline D2D1_COLOR_F ToD2D(Rgba c) {
    return D2D1::ColorF((float)c.r / 255.f, (float)c.g / 255.f,
                        (float)c.b / 255.f, (float)c.a / 255.f);
}

template <typename T>
static void Rel(T** p) {
    if (p && *p) {
        (*p)->Release();
        *p = nullptr;
    }
}

struct PaintApp {
    ID2D1Factory1* d2d = nullptr;
    // The D3D11 device the swap chains and the D2D device context all share.
    // Made lazily, with the first window, so a run that only ever paints
    // offscreen never pays for it.
    ID3D11Device* d3d = nullptr;
    IDXGIDevice1* dxgi = nullptr;
    IDXGIFactory2* dxgiFactory = nullptr;
    ID2D1Device* d2dDevice = nullptr;
    IDWriteFactory* dwrite = nullptr;
    IDWriteTextFormat* font12 = nullptr;
    IDWriteTextFormat* font14 = nullptr;
    IDWriteTextFormat* font16 = nullptr;
    IDWriteTextFormat* font20 = nullptr;
    IDWriteTextFormat* font24 = nullptr;
    IDWriteTextFormat* fontMono = nullptr;
    // One ellipsis sign per format. CreateEllipsisTrimmingSign against a
    // text *layout* lays that whole run out again, so doing it per draw
    // leaked DWrite internals on every truncated paint (tree labels,
    // status chips) while scrolling.
    IDWriteInlineObject* ellipsis12 = nullptr;
    IDWriteInlineObject* ellipsis14 = nullptr;
    IDWriteInlineObject* ellipsis16 = nullptr;
    IDWriteInlineObject* ellipsis20 = nullptr;
    IDWriteInlineObject* ellipsis24 = nullptr;
    IDWriteInlineObject* ellipsisMono = nullptr;
    // font_family ids (FontFamilyIntern) checked against the system
    // collection: 0 not asked yet, 1 installed, -1 missing, which keeps the
    // run's default face.
    int8_t familyInstalled[128] = {};
    IDWriteFontFallback* familyFallbacks[128] = {};
};

// The window target is a DXGI flip-model swap chain with a D2D device context
// drawing into its back buffer, which is the shape GPUI's own Windows renderer
// has. The DC render target it used to be looks simpler — bind a fresh HDC
// every WM_PAINT and let GDI blit — but D2D has no GPU path to an HDC: BindDC
// and EndDraw each map a staging texture through the DXGI/GDI interop and copy
// the whole surface across the bus, which profiling (winperf against the
// fps_monitor example) showed costing ~70% of the frame.
//
// Not ID2D1HwndRenderTarget either, which would have been the one-line
// version: its blt-model presentation never reaches the redirection surface
// PrintWindow(PW_RENDERFULLCONTENT) reads, so every window came out blank in
// cmd/shot.ts. A flip-model chain composites the way Rust's does and captures.
//
// Only the offscreen target, which has to hand its pixels back as a DIB, still
// uses a DC render target.
struct OffscreenTarget {
    HBITMAP bmp = nullptr;
    HDC dc = nullptr;
    HGDIOBJ oldBmp = nullptr;
    void* bits = nullptr;
    int w = 0;
    int h = 0;
    PaintTarget* painter = nullptr;
};

struct WinOverlayComposition {
    IDCompositionDevice* device = nullptr;
    IDCompositionTarget* target = nullptr;
    IDCompositionVisual* visual = nullptr;
    IDCompositionSurface* surface = nullptr;
    ID2D1DeviceContext* draw = nullptr;
    ID2D1Bitmap1* upload = nullptr;
    int w = 0;
    int h = 0;

    ~WinOverlayComposition() {
        if (target && SUCCEEDED(target->SetRoot(nullptr))) device->Commit();
        Rel(&upload);
        Rel(&draw);
        Rel(&surface);
        Rel(&visual);
        Rel(&target);
        Rel(&device);
    }
};

struct PaintTarget {
    uint64_t generation = 0;
    ID2D1DCRenderTarget* dcRt = nullptr;
    IDXGISwapChain1* swap = nullptr;
    ID2D1DeviceContext* dc = nullptr;
    // `dc` as its 1.1 self, asked for once (see Dc1); null when this D2D
    // predates it. Released with `dc`.
    ID2D1DeviceContext1* dc1 = nullptr;
    bool dc1Queried = false;
    ID2D1Bitmap1* backBuffer = nullptr;
    HWND hwnd = nullptr;
    int pxW = 0;
    int pxH = 0;
    ID2D1RenderTarget* rt = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;
    // A transparent window's chain is not bound to the HWND but handed to
    // DirectComposition, the only way DWM takes per-pixel alpha from one.
    bool transparent = false;
    IDCompositionDevice* dcomp = nullptr;
    IDCompositionTarget* dcompTarget = nullptr;
    IDCompositionVisual* dcompVisual = nullptr;
    // A scratch bitmap CanvasScrollRect copies the overlap through.
    ID2D1Bitmap1* scrollStage = nullptr;
    int scrollStageW = 0;
    int scrollStageH = 0;
    OffscreenTarget* nativeOverlay = nullptr;
    WinOverlayComposition* overlayComposition = nullptr;
    bool overlayActive = false;
    bool overlayInputReady = false;
    bool overlayDirect = false;
    bool overlayInComposition = false;
    bool lastOverlay = false;
    int overlayRetryDelayMs = 0;
    double overlayRetryAt = 0;
};

static void FreeWinDibTarget(OffscreenTarget* target);

// ─── lifecycle ────────────────────────────────────────────────────────────

static void MakeFontFamily(PaintApp* pa, const wchar_t* family, float px,
                           int weight, IDWriteTextFormat** out) {
    DWRITE_FONT_WEIGHT w =
        weight ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
    pa->dwrite->CreateTextFormat(family, nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                                 DWRITE_FONT_STRETCH_NORMAL, px, L"en-us", out);
    if (*out) {
        (*out)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
}

PaintApp* PaintAppNew() {
    auto* pa = new PaintApp();
    HRESULT hr;
    hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &pa->d2d);
    if (FAILED(hr)) {
        delete pa;
        return nullptr;
    }
    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                             __uuidof(IDWriteFactory), (IUnknown**)&pa->dwrite);
    if (FAILED(hr)) {
        Rel(&pa->d2d);
        delete pa;
        return nullptr;
    }
    MakeFontFamily(pa, L"Segoe UI", 12.f, 0, &pa->font12);
    MakeFontFamily(pa, L"Segoe UI", 14.f, 0, &pa->font14);
    MakeFontFamily(pa, L"Segoe UI", 16.f, 0, &pa->font16);
    MakeFontFamily(pa, L"Segoe UI", 20.f, 1, &pa->font20);
    MakeFontFamily(pa, L"Segoe UI", 24.f, 1, &pa->font24);
    // The monospace family the FPS HUD asks for. Consolas ships with Windows,
    // so nothing has to configure a font for its columns to line up.
    MakeFontFamily(pa, L"Consolas", 12.f, 0, &pa->fontMono);
    return pa;
}

void PaintAppFree(PaintApp* pa) {
    if (!pa) {
        return;
    }
    Rel(&pa->ellipsis12);
    Rel(&pa->ellipsis14);
    Rel(&pa->ellipsis16);
    Rel(&pa->ellipsis20);
    Rel(&pa->ellipsis24);
    Rel(&pa->ellipsisMono);
    Rel(&pa->font12);
    Rel(&pa->font14);
    Rel(&pa->font16);
    Rel(&pa->font20);
    Rel(&pa->font24);
    Rel(&pa->fontMono);
    for (auto& fallback : pa->familyFallbacks) Rel(&fallback);
    Rel(&pa->dwrite);
    Rel(&pa->d2dDevice);
    Rel(&pa->dxgiFactory);
    Rel(&pa->dxgi);
    Rel(&pa->d3d);
    Rel(&pa->d2d);
    delete pa;
}

static void ListSystemFamilies(IDWriteFactory* dwrite, Vec<Str>* out) {
    if (!dwrite) {
        return;
    }
    IDWriteFontCollection* coll = nullptr;
    if (FAILED(dwrite->GetSystemFontCollection(&coll, FALSE)) || !coll) {
        return;
    }
    UINT32 n = coll->GetFontFamilyCount();
    for (UINT32 i = 0; i < n; i++) {
        IDWriteFontFamily* fam = nullptr;
        if (FAILED(coll->GetFontFamily(i, &fam)) || !fam) {
            continue;
        }
        IDWriteLocalizedStrings* names = nullptr;
        if (FAILED(fam->GetFamilyNames(&names)) || !names) {
            fam->Release();
            continue;
        }
        UINT32 index = 0;
        BOOL exists = FALSE;
        names->FindLocaleName(L"en-us", &index, &exists);
        if (!exists) {
            index = 0;
        }
        UINT32 wlen = 0;
        names->GetStringLength(index, &wlen);
        if (wlen > 0 && wlen < 256) {
            wchar_t wbuf[256];
            if (SUCCEEDED(names->GetString(index, wbuf, wlen + 1))) {
                char utf8[512];
                int bytes =
                    WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, utf8,
                                        (int)sizeof(utf8), nullptr, nullptr);
                if (bytes > 1) {
                    VecAppend(*out, StrDup(Str(utf8, bytes - 1)));
                }
            }
        }
        names->Release();
        fam->Release();
    }
    coll->Release();
}

void PaintListInstalledFonts(PaintApp* pa, Vec<Str>* out) {
    IDWriteFactory* dwrite = pa ? pa->dwrite : nullptr;
    IDWriteFactory* owned = nullptr;
    if (!dwrite) {
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                            __uuidof(IDWriteFactory), (IUnknown**)&owned);
        dwrite = owned;
    }
    ListSystemFamilies(dwrite, out);
    Rel(&owned);
}

Str PaintSystemUIFontMappedFamily() {
    LOGFONTW info = {};
    if (!SystemParametersInfoW(SPI_GETICONTITLELOGFONT, sizeof(info), &info,
                               0)) {
        return StrL("Segoe UI");
    }
    char utf8[128];
    int bytes = WideCharToMultiByte(CP_UTF8, 0, info.lfFaceName, -1, utf8,
                                    (int)sizeof(utf8), nullptr, nullptr);
    if (bytes <= 1) {
        return StrL("Segoe UI");
    }
    static Str cached = {};
    if (!cached.s) {
        cached = StrDup(Str(utf8, bytes - 1));
    }
    return cached;
}

bool PaintWindowCanBeTransparent() {
    return true;
}

void PaintTargetFree(PaintCtx* ctx) {
    // Before anything is released: the scene's path cache holds geometry
    // realizations, which belong to the device context about to go.
    if (SceneOn()) {
        scene::Reset(ctx);
    }
    if (!ctx || !ctx->rt) {
        return;
    }
    if (ctx->rt->nativeOverlay) {
        FreeWinDibTarget(ctx->rt->nativeOverlay);
        delete ctx->rt->nativeOverlay;
    }
    delete ctx->rt->overlayComposition;
    Rel(&ctx->rt->dcompVisual);
    Rel(&ctx->rt->dcompTarget);
    Rel(&ctx->rt->dcomp);
    Rel(&ctx->rt->brush);
    Rel(&ctx->rt->dcRt);
    if (ctx->rt->dc) {
        ctx->rt->dc->SetTarget(nullptr);
    }
    Rel(&ctx->rt->backBuffer);
    Rel(&ctx->rt->scrollStage);
    Rel(&ctx->rt->dc1);
    Rel(&ctx->rt->dc);
    Rel(&ctx->rt->swap);
    delete ctx->rt;
    ctx->rt = nullptr;
}

// The device group goes as one: a removed D3D device takes its DXGI view and
// the D2D device over it with it, and EnsureDevice makes the next ones.
static void ReleaseDevice(PaintApp* pa) {
    if (!pa) {
        return;
    }
    Rel(&pa->d2dDevice);
    Rel(&pa->dxgiFactory);
    Rel(&pa->dxgi);
    Rel(&pa->d3d);
}

// The shared D3D11 / D2D device, made once and kept for the process. BGRA
// support is what lets D2D interop with the D3D device at all; the
// single-threaded flag matches the single-threaded D2D factory above.
static bool EnsureDevice(PaintApp* pa) {
    if (pa->d3d) {
        return true;
    }
    UINT flags =
        D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_SINGLETHREADED;
    D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0, D3D_FEATURE_LEVEL_9_3,  D3D_FEATURE_LEVEL_9_1,
    };
    UINT nLevels = (UINT)(sizeof(levels) / sizeof(levels[0]));
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   flags, levels, nLevels, D3D11_SDK_VERSION,
                                   &pa->d3d, nullptr, nullptr);
    if (FAILED(hr)) {
        // No hardware device — a VM without a GPU, or a driver that failed to
        // start. WARP draws the same pixels on the CPU rather than nothing.
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
                               levels, nLevels, D3D11_SDK_VERSION, &pa->d3d,
                               nullptr, nullptr);
    }
    if (FAILED(hr)) {
        logf("D3D11CreateDevice failed %08x", (unsigned)hr);
        return false;
    }
    hr = pa->d3d->QueryInterface(__uuidof(IDXGIDevice1), (void**)&pa->dxgi);
    if (FAILED(hr)) {
        Rel(&pa->d3d);
        return false;
    }
    // The frame latency is left at DXGI's default of three, which is what
    // GPUI's renderer does. Pinning it to 1 reads like lower latency and
    // measured ~20% slower here: with one frame in flight, Present blocks the
    // draw on the previous frame's scanout instead of letting the next one
    // start.
    IDXGIAdapter* adapter = nullptr;
    if (SUCCEEDED(pa->dxgi->GetAdapter(&adapter)) && adapter) {
        adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&pa->dxgiFactory);
        adapter->Release();
    }
    if (!pa->dxgiFactory) {
        Rel(&pa->dxgi);
        Rel(&pa->d3d);
        return false;
    }
    hr = pa->d2d->CreateDevice(pa->dxgi, &pa->d2dDevice);
    if (FAILED(hr)) {
        logf("ID2D1Factory1::CreateDevice failed %08x", (unsigned)hr);
        Rel(&pa->dxgiFactory);
        Rel(&pa->dxgi);
        Rel(&pa->d3d);
        return false;
    }
    return true;
}

// The window's flip-model chain of `buffers` BGRA buffers, pxW x pxH, opaque
// and unscaled.
static void FlipChainDesc(DXGI_SWAP_CHAIN_DESC1* desc, int pxW, int pxH,
                          int buffers) {
    *desc = {};
    desc->Width = (UINT)pxW;
    desc->Height = (UINT)pxH;
    desc->Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc->SampleDesc.Count = 1;
    desc->BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc->BufferCount = (UINT)buffers;
    // Flipping is what puts the frame on the redirection surface DWM
    // composites and PrintWindow(PW_RENDERFULLCONTENT) reads; SEQUENTIAL keeps
    // the back buffer's contents across a present, so a frame that only
    // redraws part of the window still comes out whole.
    desc->SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc->AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    // Stretch is the default and is what DWM does with the last buffer while
    // the window is between sizes. None keeps left-side content where it was;
    // the new strip is empty until this frame presents.
    desc->Scaling = DXGI_SCALING_NONE;
}

// Point the device context at the swap chain's current back buffer. Called
// when the chain is made and again after every resize, since ResizeBuffers
// hands out new surfaces.
static bool BindBackBuffer(PaintTarget* t) {
    Rel(&t->backBuffer);
    IDXGISurface* surface = nullptr;
    HRESULT hr = t->swap
                     ->GetBuffer(0, __uuidof(IDXGISurface), (void**)&surface);
    if (FAILED(hr)) {
        return false;
    }
    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                          t->transparent ? D2D1_ALPHA_MODE_PREMULTIPLIED
                                         : D2D1_ALPHA_MODE_IGNORE),
        96.f, 96.f);
    hr = t->dc->CreateBitmapFromDxgiSurface(surface, &props, &t->backBuffer);
    surface->Release();
    if (FAILED(hr)) {
        return false;
    }
    t->dc->SetTarget(t->backBuffer);
    return true;
}

bool PaintTargetBegin(PaintCtx* ctx, void* native, int pxW, int pxH) {
    if (!ctx || !ctx->pa) {
        return false;
    }
    HWND hwnd = (HWND)native;
    if (!hwnd || pxW <= 0 || pxH <= 0) {
        return false;
    }
    if (!EnsureDevice(ctx->pa)) {
        return false;
    }
    // A target belongs to the window it was made for; a window that changed
    // wants a new chain. A size change only needs ResizeBuffers, which keeps
    // the device context and everything cached on it.
    if (ctx->rt &&
        (ctx->rt->hwnd != hwnd || ctx->rt->transparent != ctx->transparent)) {
        PaintTargetFree(ctx);
    }
    if (!ctx->rt) {
        auto* t = new PaintTarget();
        t->generation = PaintResourceGenerationNew();
        t->hwnd = hwnd;
        t->transparent = ctx->transparent;
        // Three buffers, matching GPUI's own DirectX renderer
        // (directx_renderer.rs BUFFER_COUNT).
        DXGI_SWAP_CHAIN_DESC1 desc = {};
        FlipChainDesc(&desc, pxW, pxH, 3);
        HRESULT hr = S_OK;
        if (t->transparent) {
            // A composition chain must stretch and is the one kind that may
            // carry alpha. The visual tree is one visual holding the chain.
            desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
            desc.Scaling = DXGI_SCALING_STRETCH;
            hr = ctx->pa->dxgiFactory->CreateSwapChainForComposition(
                ctx->pa->d3d, &desc, nullptr, &t->swap);
            if (SUCCEEDED(hr)) {
                hr = DCompositionCreateDevice(ctx->pa->dxgi,
                                              __uuidof(IDCompositionDevice),
                                              (void**)&t->dcomp);
            }
            if (SUCCEEDED(hr)) {
                hr = t->dcomp
                         ->CreateTargetForHwnd(hwnd, FALSE, &t->dcompTarget);
            }
            if (SUCCEEDED(hr)) {
                hr = t->dcomp->CreateVisual(&t->dcompVisual);
            }
            if (SUCCEEDED(hr)) {
                t->dcompVisual->SetContent(t->swap);
                t->dcompTarget->SetRoot(t->dcompVisual);
                hr = t->dcomp->Commit();
            }
        } else {
            hr = ctx->pa->dxgiFactory->CreateSwapChainForHwnd(
                ctx->pa->d3d, hwnd, &desc, nullptr, nullptr, &t->swap);
        }
        if (FAILED(hr)) {
            logf("creating the swap chain failed %08x", (unsigned)hr);
            Rel(&t->dcompVisual);
            Rel(&t->dcompTarget);
            Rel(&t->dcomp);
            Rel(&t->swap);
            delete t;
            return false;
        }
        // The window handles its own resizing; DXGI's Alt+Enter fullscreen
        // would fight the message loop for it.
        ctx->pa->dxgiFactory
            ->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
        hr = ctx->pa->d2dDevice->CreateDeviceContext(
            D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &t->dc);
        if (FAILED(hr)) {
            Rel(&t->swap);
            delete t;
            return false;
        }
        if (t->transparent) {
            // ClearType blends per subpixel against what is under the text,
            // which a surface with alpha does not have.
            t->dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        }
        if (!BindBackBuffer(t)) {
            Rel(&t->dc);
            Rel(&t->swap);
            delete t;
            return false;
        }
        t->rt = t->dc;
        t->pxW = pxW;
        t->pxH = pxH;
        hr = t->rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1), &t->brush);
        if (FAILED(hr)) {
            t->dc->SetTarget(nullptr);
            Rel(&t->backBuffer);
            Rel(&t->dc);
            Rel(&t->swap);
            delete t;
            return false;
        }
        ctx->rt = t;
    } else if (ctx->rt->pxW != pxW || ctx->rt->pxH != pxH) {
        PaintTarget* t = ctx->rt;
        t->dc->SetTarget(nullptr);
        Rel(&t->backBuffer);
        HRESULT hr = t->swap->ResizeBuffers(0, (UINT)pxW, (UINT)pxH,
                                            DXGI_FORMAT_UNKNOWN, 0);
        if (FAILED(hr) || !BindBackBuffer(t)) {
            PaintTargetFree(ctx);
            return false;
        }
        t->pxW = pxW;
        t->pxH = pxH;
        // ResizeBuffers hands out new surfaces with nothing in them, so the
        // frame the scene remembers is not what is on this one.
        scene::Invalidate(ctx);
    }
    // Coordinates are DIPs; the context scales them to the window's pixels.
    float dpi = ctx->dpi > 0 ? ctx->dpi : 96.f;
    ctx->rt->rt->SetDpi(dpi, dpi);
    ctx->rt->rt->BeginDraw();
    ctx->rt->rt->SetTransform(D2D1::Matrix3x2F::Identity());
    // The target is open before the recording starts, because the replay at
    // the end of the frame draws into it.
    if (SceneOn()) {
        scene::FrameBegin(ctx);
    }
    return true;
}

// The offscreen target, which the window target is not: a DIB the render
// target draws into with its alpha kept, so what comes out can be blended
// over whatever the OS puts behind it.
static OffscreenTarget gOffscreen;

// An offscreen target is not the window's frame, so the recorder steps aside
// for however long one is open. Saved here because the two entry points are
// what bracket it.
static bool gOffscreenWasRecording = false;

// A begin that fails has no end coming: the recorder it stepped aside for
// resumes here, or the window's scene would stay suspended for the frame.
static bool OffscreenBeginFailed() {
    scene::SuspendEnd(gOffscreenWasRecording);
    return false;
}

static void FreeWinDibTarget(OffscreenTarget* target) {
    if (PaintTarget* painter = target->painter) {
        Rel(&painter->brush);
        Rel(&painter->dcRt);
        delete painter;
    }
    if (target->dc) {
        if (target->oldBmp) SelectObject(target->dc, target->oldBmp);
        DeleteDC(target->dc);
    }
    if (target->bmp) DeleteObject(target->bmp);
    *target = {};
}

static bool CreateWinDibTarget(PaintApp* app, OffscreenTarget* target,
                               int width, int height) {
    target->bmp = WinDib32New(width, height, &target->bits);
    target->dc = target->bmp ? CreateCompatibleDC(nullptr) : nullptr;
    if (!target->dc) {
        FreeWinDibTarget(target);
        return false;
    }
    target->oldBmp = SelectObject(target->dc, target->bmp);
    // A target of its own: the window's ignores alpha, and this one must not.
    auto* t = new PaintTarget();
    target->painter = t;
    t->generation = PaintResourceGenerationNew();
    D2D1_RENDER_TARGET_PROPERTIES rtp = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                          D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.f, 96.f);
    HRESULT hr = app->d2d->CreateDCRenderTarget(&rtp, &t->dcRt);
    if (SUCCEEDED(hr)) {
        t->rt = t->dcRt;
        hr = t->rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1), &t->brush);
    }
    RECT rc = {0, 0, width, height};
    if (SUCCEEDED(hr)) hr = t->dcRt->BindDC(target->dc, &rc);
    if (FAILED(hr)) {
        FreeWinDibTarget(target);
        return false;
    }
    target->w = width;
    target->h = height;
    return true;
}

static void BeginWinDibDraw(OffscreenTarget* target, float dpi) {
    ID2D1RenderTarget* rt = target->painter->rt;
    rt->SetDpi(dpi, dpi);
    rt->BeginDraw();
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    rt->Clear(D2D1::ColorF(0, 0.f));
}

bool PaintTargetBeginOffscreen(PaintCtx* ctx, int pxW, int pxH) {
    gOffscreenWasRecording = scene::SuspendBegin();
    if (!ctx || !ctx->pa || pxW <= 0 || pxH <= 0 ||
        !CreateWinDibTarget(ctx->pa, &gOffscreen, pxW, pxH))
        return OffscreenBeginFailed();
    PaintTargetFree(ctx);
    ctx->rt = gOffscreen.painter;
    BeginWinDibDraw(&gOffscreen, 96.f);
    return true;
}

bool PaintTargetEndOffscreen(PaintCtx* ctx, uint8_t* outBgra) {
    scene::SuspendEnd(gOffscreenWasRecording);
    if (!ctx || !ctx->rt || !gOffscreen.bmp) {
        return false;
    }
    HRESULT hr = ctx->rt->rt->EndDraw();
    bool ok = SUCCEEDED(hr);
    if (ok && outBgra) {
        // The render target wrote through the DC; GDI has to be flushed
        // before the DIB's own bytes are read.
        GdiFlush();
        memcpy(outBgra, gOffscreen.bits,
               (size_t)gOffscreen.w * (size_t)gOffscreen.h * 4);
    }
    PaintTargetFree(ctx);
    gOffscreen.painter = nullptr;
    FreeWinDibTarget(&gOffscreen);
    return ok;
}

static bool PrepareWinOverlayComposition(PaintCtx* ctx) {
    PaintTarget* target = ctx->rt;
    auto*& layer = target->overlayComposition;
    if (!layer) {
        layer = new WinOverlayComposition();
        HRESULT hr = DCompositionCreateDevice(ctx->pa->dxgi,
                                              IID_PPV_ARGS(&layer->device));
        if (SUCCEEDED(hr))
            hr = layer->device
                     ->CreateTargetForHwnd(target->hwnd, TRUE, &layer->target);
        if (SUCCEEDED(hr)) hr = layer->device->CreateVisual(&layer->visual);
        if (SUCCEEDED(hr))
            hr = ctx->pa->d2dDevice->CreateDeviceContext(
                D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &layer->draw);
        if (SUCCEEDED(hr)) hr = layer->target->SetRoot(layer->visual);
        if (FAILED(hr)) {
            delete layer;
            layer = nullptr;
            return false;
        }
        layer->draw->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
        layer->draw->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_COPY);
    }
    if (layer->w == target->pxW && layer->h == target->pxH) return true;
    Rel(&layer->upload);
    Rel(&layer->surface);
    layer->w = layer->h = 0;
    UINT w = (UINT)target->pxW, h = (UINT)target->pxH;
    D2D1_BITMAP_PROPERTIES1 properties = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_NONE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                          D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.f, 96.f);
    HRESULT hr = layer->draw->CreateBitmap(D2D1::SizeU(w, h), nullptr, 0,
                                           &properties, &layer->upload);
    if (SUCCEEDED(hr))
        hr = layer->device->CreateSurface(w, h, DXGI_FORMAT_B8G8R8A8_UNORM,
                                          DXGI_ALPHA_MODE_PREMULTIPLIED,
                                          &layer->surface);
    if (SUCCEEDED(hr)) hr = layer->visual->SetContent(layer->surface);
    if (FAILED(hr)) return false;
    layer->w = target->pxW;
    layer->h = target->pxH;
    return true;
}

static bool PresentWinOverlayComposition(WinOverlayComposition* layer,
                                         const OffscreenTarget* overlay) {
    if (FAILED(layer->upload->CopyFromMemory(nullptr, overlay->bits,
                                             (UINT)overlay->w * 4)))
        return false;
    IDXGISurface* surface = nullptr;
    POINT delta = {};
    HRESULT hr = layer->surface
                     ->BeginDraw(nullptr, IID_PPV_ARGS(&surface), &delta);
    if (FAILED(hr)) return false;
    auto properties = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                          D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.f, 96.f);
    ID2D1Bitmap1* target = nullptr;
    hr = layer->draw
             ->CreateBitmapFromDxgiSurface(surface, &properties, &target);
    if (SUCCEEDED(hr)) {
        layer->draw->SetTarget(target);
        layer->draw->BeginDraw();
        D2D1_RECT_F rect = D2D1::RectF((float)delta.x, (float)delta.y,
                                       (float)(delta.x + overlay->w),
                                       (float)(delta.y + overlay->h));
        layer->draw->DrawBitmap(layer->upload, &rect);
        hr = layer->draw->EndDraw();
        layer->draw->SetTarget(nullptr);
    }
    Rel(&target);
    Rel(&surface);
    HRESULT end = layer->surface->EndDraw();
    return SUCCEEDED(hr) && SUCCEEDED(end) &&
           SUCCEEDED(layer->device->Commit());
}

static bool PrepareNativeOverlayTarget(PaintCtx* ctx) {
    if (!ctx || !ctx->rt || !ctx->rt->hwnd) return false;
    PaintTarget* target = ctx->rt;
    bool useComposition = WinWindowNativeOverlayUsesComposition(ctx->window);
    if (target->overlayRetryAt > TimeNow() ||
        !WinWindowPrepareNativeOverlay(ctx, useComposition) ||
        (useComposition && !PrepareWinOverlayComposition(ctx)))
        return false;
    if (!target->nativeOverlay) target->nativeOverlay = new OffscreenTarget();
    OffscreenTarget* overlay = target->nativeOverlay;
    if (overlay->w != target->pxW || overlay->h != target->pxH) {
        FreeWinDibTarget(overlay);
        if (!CreateWinDibTarget(ctx->pa, overlay, target->pxW, target->pxH))
            return false;
    }
    BeginWinDibDraw(overlay, ctx->dpi > 0 ? ctx->dpi : 96.f);
    target->overlayActive = true;
    target->overlayInputReady = true;
    target->overlayInComposition = useComposition;
    return true;
}

bool PaintEnableNativeOverlay(PaintCtx* ctx) {
    PaintTarget* target = ctx ? ctx->rt : nullptr;
    if (target && target->overlayActive) return target->overlayInputReady;
    return scene::Recording() && PrepareNativeOverlayTarget(ctx);
}

PaintTarget* PaintBeginDirectNativeOverlay(PaintCtx* ctx) {
    if (!PrepareNativeOverlayTarget(ctx)) return nullptr;
    PaintTarget* tree = ctx->rt;
    tree->overlayDirect = true;
    ctx->rt = tree->nativeOverlay->painter;
    return tree;
}

void PaintEndDirectNativeOverlay(PaintCtx* ctx, PaintTarget* tree) {
    ctx->rt = tree;
    // The immediate pass has now registered the actual input shape.
    tree->overlayInputReady =
        WinWindowPrepareNativeOverlay(ctx, tree->overlayInComposition);
}

bool PaintTargetEnd(PaintCtx* ctx) {
    if (!ctx || !ctx->rt) {
        return false;
    }
    PaintTarget* target = ctx->rt;
    bool split = target->overlayActive;
    bool composition = split && target->overlayInComposition;
    if (!composition) {
        delete target->overlayComposition;
        target->overlayComposition = nullptr;
    }
    bool forcePresent = split || target->lastOverlay;
    OffscreenTarget* overlay = split ? target->nativeOverlay : nullptr;
    if (forcePresent && scene::Recording()) {
        if (split != target->lastOverlay) scene::Invalidate(ctx);
        scene::FrameEnd(ctx, nullptr);
        scene::Replay(
            ctx, nullptr,
            split ? scene::ReplayLayers::Tree : scene::ReplayLayers::All);
    } else {
        PaintSceneFinish(ctx, false);
    }
    HRESULT overlayResult = S_OK;
    if (overlay) {
        if (!target->overlayDirect) {
            ctx->rt = overlay->painter;
            scene::Replay(ctx, nullptr, scene::ReplayLayers::Deferred);
            ctx->rt = target;
        }
        overlayResult = overlay->painter->rt->EndDraw();
    }
    target->overlayActive = false;
    target->overlayDirect = false;
    HRESULT hr = target->rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        // The device context sits on the shared device, so this is the
        // device gone, not just the target: keeping `pa->d3d` would have
        // the next frame rebuild the chain on the removed device.
        PaintTargetFree(ctx);
        ReleaseDevice(ctx->pa);
        return false;
    }
    // A frame the scene found identical to the last one is not presented:
    // what is on screen is already it, and presenting would rotate the
    // buffers under the damage rectangles.
    if (SUCCEEDED(hr) && target->swap &&
        (forcePresent || !scene::SkipPresent(ctx))) {
        // Sync interval 0, the way GPUI's renderer presents. On a flip-model
        // chain that hands the frame straight to DWM, which composites it at
        // the next vblank anyway, so nothing tears — but the draw is not held
        // waiting for the scanout, which is what would show up as frame time.
        HRESULT ph = ctx->rt->swap->Present(0, 0);
        if (ph == DXGI_ERROR_DEVICE_REMOVED || ph == DXGI_ERROR_DEVICE_RESET) {
            PaintTargetFree(ctx);
            ReleaseDevice(ctx->pa);
            return false;
        }
    }
    target->lastOverlay = split;
    if (split && target->overlayInputReady && SUCCEEDED(hr) &&
        SUCCEEDED(overlayResult)) {
        GdiFlush();
        bool visualReady =
            !composition ||
            PresentWinOverlayComposition(target->overlayComposition, overlay);
        if (visualReady && WinWindowPresentNativeOverlay(
                               ctx->window, composition ? nullptr : overlay->dc,
                               overlay->w, overlay->h)) {
            target->overlayRetryDelayMs = 0;
            target->overlayRetryAt = 0;
            return true;
        }
    }
    WinWindowHideNativeOverlay(ctx->window);
    if (split) {
        delete target->overlayComposition;
        target->overlayComposition = nullptr;
        // Present the complete scene through the clipped-child fallback
        // first. Recreate the failed overlay resources on a later frame.
        target->overlayRetryDelayMs =
            target->overlayRetryDelayMs
                ? std::min(target->overlayRetryDelayMs * 2, 4000)
                : 250;
        target
            ->overlayRetryAt = TimeNow() + target->overlayRetryDelayMs / 1000.0;
        FreeWinDibTarget(overlay);
        WinWindowScheduleNativeOverlayRetry(ctx->window,
                                            target->overlayRetryDelayMs);
        AppInvalidate(ctx->window);
    }
    return true;
}

void WinPaintNativeOverlayRetryReady(PaintCtx* ctx) {
    if (ctx->rt) ctx->rt->overlayRetryAt = 0;
}

void WinPaintCaptureNativeOverlay(PaintCtx* ctx, HDC dc, int x, int y) {
    PaintTarget* target = ctx->rt;
    if (!target || !target->lastOverlay || target->overlayRetryDelayMs) return;
    OffscreenTarget* overlay = target->nativeOverlay;
    BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    GdiAlphaBlend(dc, x, y, overlay->w, overlay->h, overlay->dc, 0, 0,
                  overlay->w, overlay->h, blend);
}

// ─── canvas ───────────────────────────────────────────────────────────────

static ID2D1SolidColorBrush* Brush(PaintCtx* ctx, Rgba c) {
    if (!ctx || !ctx->rt || !ctx->rt->brush) {
        return nullptr;
    }
    // element_opacity: every colour the backend is handed is faded by the
    // opacity in force, which is the one place all of them pass through.
    ctx->rt->brush->SetColor(ToD2D(PaintFade(ctx, c)));
    return ctx->rt->brush;
}

// A dashed stroke style, or null for a solid one. Caller releases.
static ID2D1StrokeStyle* DashStyle(PaintCtx* ctx, const float* dash,
                                   bool roundCaps) {
    if (!ctx || !ctx->pa) {
        return nullptr;
    }
    if (!dash && !roundCaps) {
        return nullptr;
    }
    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties();
    if (roundCaps) {
        sp.startCap = D2D1_CAP_STYLE_ROUND;
        sp.endCap = D2D1_CAP_STYLE_ROUND;
        sp.dashCap = D2D1_CAP_STYLE_ROUND;
        sp.lineJoin = D2D1_LINE_JOIN_ROUND;
    }
    ID2D1StrokeStyle* ss = nullptr;
    if (dash) {
        sp.dashStyle = D2D1_DASH_STYLE_CUSTOM;
        ctx->pa->d2d->CreateStrokeStyle(sp, dash, 2, &ss);
    } else {
        ctx->pa->d2d->CreateStrokeStyle(sp, nullptr, 0, &ss);
    }
    return ss;
}

// The style object a StrokeStyle asks for, created on demand: D2D wants the
// miter limit at 1 or more, and the default (butt cap, miter join, limit 4) is
// the null style DrawGeometry takes.
static ID2D1StrokeStyle* StrokeStyleFor(PaintCtx* ctx, const float* dash,
                                        int dashN, const StrokeStyle& st) {
    if (!ctx || !ctx->pa) {
        return nullptr;
    }
    bool custom = dash && dashN >= 2;
    bool plain = !custom && st.cap == LineCap::Butt &&
                 st.join == LineJoin::Miter && st.miterLimit == 4.f;
    if (plain) {
        return nullptr;
    }
    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties();
    if (st.cap == LineCap::Round) {
        sp.startCap = D2D1_CAP_STYLE_ROUND;
        sp.endCap = D2D1_CAP_STYLE_ROUND;
        sp.dashCap = D2D1_CAP_STYLE_ROUND;
    } else if (st.cap == LineCap::Square) {
        sp.startCap = D2D1_CAP_STYLE_SQUARE;
        sp.endCap = D2D1_CAP_STYLE_SQUARE;
        sp.dashCap = D2D1_CAP_STYLE_SQUARE;
    }
    if (st.join == LineJoin::Round) {
        sp.lineJoin = D2D1_LINE_JOIN_ROUND;
    } else if (st.join == LineJoin::Bevel) {
        sp.lineJoin = D2D1_LINE_JOIN_BEVEL;
    } else if (st.join == LineJoin::MiterClip) {
        // D2D's miter-or-bevel is the miter clipped to the limit.
        sp.lineJoin = D2D1_LINE_JOIN_MITER_OR_BEVEL;
    }
    sp.miterLimit = st.miterLimit >= 1.f ? st.miterLimit : 1.f;
    ID2D1StrokeStyle* ss = nullptr;
    if (custom) {
        sp.dashStyle = D2D1_DASH_STYLE_CUSTOM;
        ctx->pa->d2d->CreateStrokeStyle(sp, dash, (UINT32)dashN, &ss);
    } else {
        ctx->pa->d2d->CreateStrokeStyle(sp, nullptr, 0, &ss);
    }
    return ss;
}
void PaintBackendCanvasClear(PaintCtx* ctx, Rgba c) {
    if (ctx && ctx->rt) {
        ctx->rt->rt->Clear(ToD2D(c));
    }
}

void PaintBackendCanvasFillRect(PaintCtx* ctx, float x, float y, float w,
                                float h, Rgba c) {
    if (w <= 0 || h <= 0 || c.a == 0) {
        return;
    }
    ID2D1SolidColorBrush* b = Brush(ctx, c);
    if (b) {
        ctx->rt->rt->FillRectangle(D2D1::RectF(x, y, x + w, y + h), b);
    }
}

void PaintBackendCanvasFillRound(PaintCtx* ctx, float x, float y, float w,
                                 float h, float r, Rgba c) {
    if (w <= 0 || h <= 0 || c.a == 0) {
        return;
    }
    ID2D1SolidColorBrush* b = Brush(ctx, c);
    if (!b) {
        return;
    }
    D2D1_ROUNDED_RECT rr;
    rr.rect = D2D1::RectF(x, y, x + w, y + h);
    rr.radiusX = r;
    rr.radiusY = r;
    ctx->rt->rt->FillRoundedRectangle(rr, b);
}

void PaintBackendCanvasStrokeRound(PaintCtx* ctx, float x, float y, float w,
                                   float h, float r, float stroke, Rgba c,
                                   const float* dash) {
    if (stroke <= 0 || w <= 0 || h <= 0) {
        return;
    }
    ID2D1SolidColorBrush* b = Brush(ctx, c);
    if (!b) {
        return;
    }
    // D2D centers a stroke on its path, so drawing on the bounds would split a
    // hairline across two pixel rows.
    D2D1_ROUNDED_RECT rr;
    rr.rect = D2D1::RectF(x + stroke * 0.5f, y + stroke * 0.5f,
                          x + w - stroke * 0.5f, y + h - stroke * 0.5f);
    rr.radiusX = r;
    rr.radiusY = r;
    ID2D1StrokeStyle* ss = DashStyle(ctx, dash, false);
    ctx->rt->rt->DrawRoundedRectangle(rr, b, stroke, ss);
    Rel(&ss);
}

void PaintBackendCanvasLine(PaintCtx* ctx, float x1, float y1, float x2,
                            float y2, float stroke, Rgba c, const float* dash) {
    ID2D1SolidColorBrush* b = Brush(ctx, c);
    if (!b) {
        return;
    }
    ID2D1StrokeStyle* ss = DashStyle(ctx, dash, false);
    ctx->rt->rt
        ->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), b, stroke, ss);
    Rel(&ss);
}

void PaintBackendCanvasEllipse(PaintCtx* ctx, float cx, float cy, float rx,
                               float ry, float stroke, Rgba c) {
    ID2D1SolidColorBrush* b = Brush(ctx, c);
    if (!b) {
        return;
    }
    D2D1_ELLIPSE e = D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry);
    if (stroke > 0) {
        ctx->rt->rt->DrawEllipse(e, b, stroke);
    } else {
        ctx->rt->rt->FillEllipse(e, b);
    }
}

void PaintBackendCanvasPushClip(PaintCtx* ctx, float x, float y, float w,
                                float h) {
    if (ctx && ctx->rt) {
        ctx->rt->rt->PushAxisAlignedClip(D2D1::RectF(x, y, x + w, y + h),
                                         D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    }
}

void PaintBackendCanvasPopClip(PaintCtx* ctx) {
    if (ctx && ctx->rt) {
        ctx->rt->rt->PopAxisAlignedClip();
    }
}

// Device pixels per DIP on each axis of the target `dc` draws into.
static void DcPixelScale(ID2D1DeviceContext* dc, float* sx, float* sy) {
    float dpiX = 96.f, dpiY = 96.f;
    dc->GetDpi(&dpiX, &dpiY);
    *sx = dpiX / 96.f;
    *sy = dpiY / 96.f;
}

bool CanvasScrollRect(PaintCtx* ctx, float x, float y, float w, float h,
                      float dx, float dy) {
    if (!ctx || !ctx->rt || !ctx->rt->dc || w < 1.f || h < 1.f) {
        return false;
    }
    if (dx == 0.f && dy == 0.f) {
        return false;
    }
    ID2D1DeviceContext* dc = ctx->rt->dc;
    float sx = 1.f, sy = 1.f;
    DcPixelScale(dc, &sx, &sy);
    if (sx <= 0.f || sy <= 0.f) {
        return false;
    }
    auto nearPx = [](float dip, float scale, int* px) {
        float exact = dip * scale;
        int rounded = (int)lroundf(exact);
        if (fabsf(exact - (float)rounded) > 0.05f) {
            return false;
        }
        *px = rounded;
        return true;
    };
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0, dxPx = 0, dyPx = 0;
    if (!nearPx(x, sx, &x0) || !nearPx(y, sy, &y0) || !nearPx(x + w, sx, &x1) ||
        !nearPx(y + h, sy, &y1) || !nearPx(dx, sx, &dxPx) ||
        !nearPx(dy, sy, &dyPx)) {
        return false;
    }
    int cw = x1 - x0;
    int ch = y1 - y0;
    if (cw <= 1 || ch <= 1 || (dxPx == 0 && dyPx == 0)) {
        return false;
    }
    if (abs(dxPx) >= cw || abs(dyPx) >= ch) {
        return false;
    }
    // Pixels that stay on screen move by (dxPx, dyPx). The source is the
    // opposite corner of the destination, and it has to lie inside the clip.
    int srcX = x0;
    int srcY = y0;
    int dstX = x0;
    int dstY = y0;
    int copyW = cw;
    int copyH = ch;
    if (dxPx > 0) {
        dstX = x0 + dxPx;
        copyW = cw - dxPx;
    } else if (dxPx < 0) {
        srcX = x0 - dxPx;
        copyW = cw + dxPx;
    }
    if (dyPx > 0) {
        dstY = y0 + dyPx;
        copyH = ch - dyPx;
    } else if (dyPx < 0) {
        srcY = y0 - dyPx;
        copyH = ch + dyPx;
    }
    if (copyW <= 0 || copyH <= 0) {
        return false;
    }
    if (!ctx->rt->scrollStage || ctx->rt->scrollStageW < copyW ||
        ctx->rt->scrollStageH < copyH) {
        Rel(&ctx->rt->scrollStage);
        int sw = copyW;
        int sh = copyH;
        D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                              D2D1_ALPHA_MODE_IGNORE),
            96.f, 96.f);
        HRESULT hr = dc->CreateBitmap(D2D1::SizeU((UINT)sw, (UINT)sh), nullptr,
                                      0, props, &ctx->rt->scrollStage);
        if (FAILED(hr) || !ctx->rt->scrollStage) {
            return false;
        }
        ctx->rt->scrollStageW = sw;
        ctx->rt->scrollStageH = sh;
    }
    dc->Flush();
    D2D1_POINT_2U destPoint = {0, 0};
    D2D1_RECT_U srcRect = {(UINT)srcX, (UINT)srcY, (UINT)(srcX + copyW),
                           (UINT)(srcY + copyH)};
    HRESULT hr = ctx->rt->scrollStage
                     ->CopyFromRenderTarget(&destPoint, dc, &srcRect);
    if (FAILED(hr)) {
        return false;
    }
    D2D1_RECT_F destDip =
        D2D1::RectF((float)dstX / sx, (float)dstY / sy,
                    (float)(dstX + copyW) / sx, (float)(dstY + copyH) / sy);
    D2D1_RECT_F srcDip = D2D1::RectF(0.f, 0.f, (float)copyW, (float)copyH);
    dc->DrawBitmap(ctx->rt->scrollStage, destDip, 1.f,
                   D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR, srcDip);
    return true;
}

bool CanvasReadPixels(PaintCtx* ctx, float x, float y, float w, float h,
                      uint8_t* bgra, int cap, int* outW, int* outH) {
    if (outW) {
        *outW = 0;
    }
    if (outH) {
        *outH = 0;
    }
    if (!ctx || !ctx->rt || !ctx->rt->dc || !bgra || w < 1.f || h < 1.f) {
        return false;
    }
    ID2D1DeviceContext* dc = ctx->rt->dc;
    float sx = 1.f, sy = 1.f;
    DcPixelScale(dc, &sx, &sy);
    int x0 = (int)lroundf(x * sx);
    int y0 = (int)lroundf(y * sy);
    int x1 = (int)lroundf((x + w) * sx);
    int y1 = (int)lroundf((y + h) * sy);
    int pw = x1 - x0;
    int ph = y1 - y0;
    if (pw <= 0 || ph <= 0 || pw > 8192 || ph > 8192) {
        return false;
    }
    if (cap / 4 < pw * ph) {
        return false;
    }
    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        sx * 96.f, sy * 96.f);
    ID2D1Bitmap1* bmp = nullptr;
    HRESULT hr = dc->CreateBitmap(D2D1::SizeU((UINT)pw, (UINT)ph), nullptr, 0,
                                  props, &bmp);
    if (FAILED(hr) || !bmp) {
        return false;
    }
    dc->Flush();
    D2D1_POINT_2U destPoint = {0, 0};
    D2D1_RECT_U srcRect = {(UINT)x0, (UINT)y0, (UINT)x1, (UINT)y1};
    hr = bmp->CopyFromRenderTarget(&destPoint, dc, &srcRect);
    if (FAILED(hr)) {
        bmp->Release();
        return false;
    }
    D2D1_MAPPED_RECT mapped = {};
    hr = bmp->Map(D2D1_MAP_OPTIONS_READ, &mapped);
    if (FAILED(hr) || !mapped.bits) {
        bmp->Release();
        return false;
    }
    for (int row = 0; row < ph; row++) {
        memcpy(bgra + (size_t)row * (size_t)pw * 4,
               mapped.bits + (size_t)row * mapped.pitch, (size_t)pw * 4);
    }
    bmp->Unmap();
    bmp->Release();
    if (outW) {
        *outW = pw;
    }
    if (outH) {
        *outH = ph;
    }
    return true;
}

// ─── paths ────────────────────────────────────────────────────────────────

struct Path {
    ID2D1PathGeometry* geom = nullptr;
    ID2D1GeometrySink* sink = nullptr;
    bool fig = false; // a figure is open
    bool sealed = false;
    float mx = 0, my = 0; // where the open figure started
    // A tessellation D2D built once, from PathRealize. FillGeometry
    // tessellates on every call; DrawGeometryRealization does not, which is
    // the whole reason src/gpui/scene.cpp keeps paths across frames.
    ID2D1GeometryRealization* fillReal = nullptr;
    ID2D1GeometryRealization* strokeReal = nullptr;
    // What width `strokeReal` was built for. A stroke of another width is a
    // different tessellation, and there is one slot, so the realization is
    // rebuilt rather than kept per width — the paths this tree strokes keep
    // one width each.
    float strokeRealW = 0;
};

Path* PaintBackendPathNew(PaintCtx* ctx, bool winding) {
    if (!ctx || !ctx->pa) {
        return nullptr;
    }
    auto* p = new Path();
    if (FAILED(ctx->pa->d2d->CreatePathGeometry(&p->geom)) || !p->geom) {
        delete p;
        return nullptr;
    }
    if (FAILED(p->geom->Open(&p->sink)) || !p->sink) {
        Rel(&p->geom);
        delete p;
        return nullptr;
    }
    p->sink->SetFillMode(winding ? D2D1_FILL_MODE_WINDING
                                 : D2D1_FILL_MODE_ALTERNATE);
    return p;
}

void PaintBackendPathFree(Path* p) {
    if (!p) {
        return;
    }
    if (p->sink) {
        if (p->fig) {
            p->sink->EndFigure(D2D1_FIGURE_END_OPEN);
        }
        if (!p->sealed) {
            p->sink->Close();
        }
        p->sink->Release();
    }
    Rel(&p->fillReal);
    Rel(&p->strokeReal);
    Rel(&p->geom);
    delete p;
}

void PaintBackendPathMoveTo(Path* p, float x, float y) {
    if (!p || !p->sink) {
        return;
    }
    if (p->fig) {
        p->sink->EndFigure(D2D1_FIGURE_END_OPEN);
    }
    // Always FILLED: a HOLLOW figure is skipped by FillGeometry, and a caller
    // that only strokes never asks for a fill anyway.
    p->sink->BeginFigure(D2D1::Point2F(x, y), D2D1_FIGURE_BEGIN_FILLED);
    p->fig = true;
    p->mx = x;
    p->my = y;
}

void PaintBackendPathLineTo(Path* p, float x, float y) {
    if (!p || !p->sink) {
        return;
    }
    if (!p->fig) {
        PathMoveTo(p, x, y);
        return;
    }
    p->sink->AddLine(D2D1::Point2F(x, y));
}

void PaintBackendPathCubicTo(Path* p, float x1, float y1, float x2, float y2,
                             float x, float y) {
    if (!p || !p->sink) {
        return;
    }
    if (!p->fig) {
        PathMoveTo(p, x, y);
        return;
    }
    D2D1_BEZIER_SEGMENT b;
    b.point1 = D2D1::Point2F(x1, y1);
    b.point2 = D2D1::Point2F(x2, y2);
    b.point3 = D2D1::Point2F(x, y);
    p->sink->AddBezier(b);
}

void PaintBackendPathArcTo(Path* p, float cx, float cy, float r, float a0,
                           float a1, bool clockwise) {
    if (!p || !p->sink) {
        return;
    }
    float sx = cx + r * cosf(a0);
    float sy = cy + r * sinf(a0);
    float ex = cx + r * cosf(a1);
    float ey = cy + r * sinf(a1);
    if (!p->fig) {
        PathMoveTo(p, sx, sy);
    } else {
        p->sink->AddLine(D2D1::Point2F(sx, sy));
    }
    float sweep = a1 - a0;
    if (sweep < 0) {
        sweep = -sweep;
    }
    D2D1_ARC_SEGMENT arc = {};
    arc.point = D2D1::Point2F(ex, ey);
    arc.size = D2D1::SizeF(r, r);
    arc.rotationAngle = 0;
    arc.sweepDirection = clockwise ? D2D1_SWEEP_DIRECTION_CLOCKWISE
                                   : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE;
    arc.arcSize =
        sweep > 3.14159265f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL;
    p->sink->AddArc(arc);
}

void PaintBackendPathClose(Path* p) {
    if (!p || !p->sink || !p->fig) {
        return;
    }
    p->sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    p->fig = false;
}

// Finish building so the geometry can be drawn. Idempotent.
static ID2D1PathGeometry* PathSeal(Path* p) {
    if (!p || !p->geom) {
        return nullptr;
    }
    if (!p->sealed) {
        if (p->fig) {
            p->sink->EndFigure(D2D1_FIGURE_END_OPEN);
            p->fig = false;
        }
        p->sink->Close();
        p->sealed = true;
    }
    return p->geom;
}

// The device context as its 1.1 self, which is what knows about geometry
// realizations. Null on a machine whose D2D predates them, and everything
// below falls back to filling the geometry directly.
static ID2D1DeviceContext1* Dc1(PaintCtx* ctx) {
    if (!ctx || !ctx->rt || !ctx->rt->dc) {
        return nullptr;
    }
    // Kept on the target rather than in a function static, which held the
    // last context alive past PaintTargetFree and re-queried on every switch
    // between two windows.
    PaintTarget* t = ctx->rt;
    if (!t->dc1Queried) {
        t->dc1Queried = true;
        HRESULT hr = t->dc->QueryInterface(__uuidof(ID2D1DeviceContext1),
                                           (void**)&t->dc1);
        if (FAILED(hr)) {
            t->dc1 = nullptr;
        }
    }
    return t->dc1;
}

void PathRealize(PaintCtx* ctx, Path* p) {
    if (scene::Recording()) {
        return;
    }
    ID2D1DeviceContext1* dc = Dc1(ctx);
    ID2D1PathGeometry* g = PathSeal(p);
    if (!dc || !g || p->fillReal) {
        return;
    }
    // A realization is tessellated for one scale: the identity transform at
    // the target's dpi.
    float dpi = ctx->dpi > 0 ? ctx->dpi : 96.f;
    float tolerance = D2D1::ComputeFlatteningTolerance(
        D2D1::Matrix3x2F::Identity(), dpi, dpi);
    dc->CreateFilledGeometryRealization(g, tolerance, &p->fillReal);
}

static bool PathOffsetBegin(PaintCtx* ctx, float dx, float dy) {
    if (!ctx || !ctx->rt || (dx == 0 && dy == 0)) {
        return false;
    }
    // Paint.h otherwise draws in one identity-transform DIP space. Clips are
    // already fixed in device space when pushed, so translating only while
    // issuing this geometry leaves its content mask where the scene put it.
    ctx->rt->rt->SetTransform(D2D1::Matrix3x2F::Translation(dx, dy));
    return true;
}

static void PathOffsetEnd(PaintCtx* ctx, bool offset) {
    if (offset) {
        ctx->rt->rt->SetTransform(D2D1::Matrix3x2F::Identity());
    }
}

void PaintBackendPathFill(PaintCtx* ctx, Path* p, Rgba c, float dx, float dy) {
    ID2D1PathGeometry* g = PathSeal(p);
    ID2D1SolidColorBrush* b = Brush(ctx, c);
    if (!g || !b) {
        return;
    }
    bool offset = PathOffsetBegin(ctx, dx, dy);
    if (p->fillReal) {
        ID2D1DeviceContext1* dc = Dc1(ctx);
        if (dc) {
            dc->DrawGeometryRealization(p->fillReal, b);
            PathOffsetEnd(ctx, offset);
            return;
        }
    }
    ctx->rt->rt->FillGeometry(g, b, nullptr);
    PathOffsetEnd(ctx, offset);
}

void PathFillGradientV(PaintCtx* ctx, Path* p, float y0, float y1, Rgba top,
                       Rgba bot) {
    PathFillGradient(ctx, p, 0, y0, 0, y1, top, bot);
}

// A two-stop linear gradient brush from (x0, y0) to (x1, y1), faded for the
// current layer; the caller releases it. Null when Direct2D made none.
static ID2D1LinearGradientBrush* LinearBrush(PaintCtx* ctx, float x0, float y0,
                                             float x1, float y1, Rgba from,
                                             Rgba to) {
    D2D1_GRADIENT_STOP gs[2];
    gs[0].position = 0.f;
    gs[0].color = ToD2D(PaintFade(ctx, from));
    gs[1].position = 1.f;
    gs[1].color = ToD2D(PaintFade(ctx, to));
    ID2D1GradientStopCollection* stops = nullptr;
    ctx->rt->rt->CreateGradientStopCollection(gs, 2, &stops);
    if (!stops) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* gb = nullptr;
    ctx->rt->rt->CreateLinearGradientBrush(
        D2D1::LinearGradientBrushProperties(D2D1::Point2F(x0, y0),
                                            D2D1::Point2F(x1, y1)),
        stops, &gb);
    stops->Release();
    return gb;
}

void PaintBackendPathFillGradient(PaintCtx* ctx, Path* p, float x0, float y0,
                                  float x1, float y1, Rgba from, Rgba to,
                                  float dx, float dy) {
    ID2D1PathGeometry* g = PathSeal(p);
    if (!g || !ctx || !ctx->rt) {
        return;
    }
    ID2D1LinearGradientBrush* gb = LinearBrush(ctx, x0, y0, x1, y1, from, to);
    if (gb) {
        bool offset = PathOffsetBegin(ctx, dx, dy);
        ctx->rt->rt->FillGeometry(g, gb);
        PathOffsetEnd(ctx, offset);
        gb->Release();
    } else {
        PathFill(ctx, p, from, dx, dy);
    }
}

void PaintBackendPathStroke(PaintCtx* ctx, Path* p, float stroke, Rgba c,
                            bool roundCaps, float dx, float dy) {
    ID2D1PathGeometry* g = PathSeal(p);
    ID2D1SolidColorBrush* b = Brush(ctx, c);
    if (!g || !b) {
        return;
    }
    ID2D1StrokeStyle* ss = DashStyle(ctx, nullptr, roundCaps);
    bool offset = PathOffsetBegin(ctx, dx, dy);
    ctx->rt->rt->DrawGeometry(g, b, stroke, ss);
    PathOffsetEnd(ctx, offset);
    Rel(&ss);
}

void PaintBackendPathStrokeGradient(PaintCtx* ctx, Path* p, float stroke,
                                    float x0, float y0, float x1, float y1,
                                    Rgba from, Rgba to, bool roundCaps,
                                    float dx, float dy) {
    ID2D1PathGeometry* g = PathSeal(p);
    if (!g || !ctx || !ctx->rt) {
        return;
    }
    // The brush PathFillGradient builds, handed to DrawGeometry.
    ID2D1LinearGradientBrush* gb = LinearBrush(ctx, x0, y0, x1, y1, from, to);
    if (gb) {
        ID2D1StrokeStyle* ss = DashStyle(ctx, nullptr, roundCaps);
        bool offset = PathOffsetBegin(ctx, dx, dy);
        ctx->rt->rt->DrawGeometry(g, gb, stroke, ss);
        PathOffsetEnd(ctx, offset);
        Rel(&ss);
        gb->Release();
    } else {
        PathStroke(ctx, p, stroke, from, roundCaps, dx, dy);
    }
}

// ─── shaped text ──────────────────────────────────────────────────────────

static IDWriteTextFormat* FontFor(PaintApp* pa, float fontSize,
                                  uint16_t weight) {
    if ((weight & kFontMono) && pa->fontMono) {
        return pa->fontMono;
    }
    if (fontSize >= 22.f && pa->font24) {
        return pa->font24;
    }
    if (fontSize >= 18.f && pa->font20) {
        return pa->font20;
    }
    if (fontSize <= 13.f) {
        return pa->font12;
    }
    if (fontSize <= 15.f) {
        return pa->font14;
    }
    return pa->font16;
}

// The run's font_family as DirectWrite wants it, or null to keep the
// format's own face: unset, or not a family the system collection has. Zed's
// DirectWrite text system falls back the same way when a family is missing.
static const WCHAR* InstalledFamily(PaintApp* pa, uint16_t weight) {
    uint8_t id = FontFamilyOf(weight);
    Str name = FontFamilyName(id);
    if (!pa || !pa->dwrite || id == 0 || len(name) <= 0) {
        return nullptr;
    }
    const WCHAR* wname = ToCWstrTemp(name);
    if (!wname) {
        return nullptr;
    }
    if (pa->familyInstalled[id] == 0) {
        IDWriteFontCollection* fonts = nullptr;
        UINT32 index = 0;
        BOOL exists = FALSE;
        if (SUCCEEDED(pa->dwrite->GetSystemFontCollection(&fonts)) && fonts) {
            fonts->FindFamilyName(wname, &index, &exists);
        }
        Rel(&fonts);
        pa->familyInstalled[id] = exists ? 1 : -1;
    }
    return pa->familyInstalled[id] > 0 ? wname : nullptr;
}

static void AppendWinFallback(IDWriteFontFallbackBuilder* builder,
                              IDWriteFontCollection* collection, Str name,
                              Vec<DWRITE_UNICODE_RANGE>& ranges) {
    const WCHAR* familyName = len(name) ? ToCWstrTemp(name) : nullptr;
    if (!familyName) return;
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (FAILED(collection->FindFamilyName(familyName, &index, &exists)) ||
        !exists)
        return;
    IDWriteFontFamily* family = nullptr;
    if (FAILED(collection->GetFontFamily(index, &family)) || !family) return;
    IDWriteFont* font = nullptr;
    HRESULT hr = family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL,
                                              DWRITE_FONT_STYLE_NORMAL, &font);
    Rel(&family);
    if (FAILED(hr) || !font) return;
    IDWriteFontFace* face = nullptr;
    hr = font->CreateFontFace(&face);
    Rel(&font);
    if (FAILED(hr) || !face) return;
    IDWriteFontFace1* coverage = nullptr;
    hr = face->QueryInterface(IID_PPV_ARGS(&coverage));
    Rel(&face);
    if (FAILED(hr) || !coverage) return;
    UINT32 count = 0;
    hr = coverage->GetUnicodeRanges(0, nullptr, &count);
    VecClear(ranges);
    if ((SUCCEEDED(hr) ||
         hr == HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)) &&
        count > 0 &&
        count <= (UINT32)(INT_MAX / sizeof(DWRITE_UNICODE_RANGE)) &&
        VecAppendBlanks(ranges, (int)count) &&
        SUCCEEDED(coverage->GetUnicodeRanges(count, ranges.els, &count))) {
        if (FAILED(builder->AddMapping(ranges.els, count, &familyName, 1)))
            logf("DirectWrite could not map fallback font %s\n", name);
    }
    Rel(&coverage);
}

static IDWriteFontFallback* WinFontFallbacks(PaintApp* pa, uint8_t id) {
    FontFallbackList list = FontFamilyFallbacks(id);
    if (!list.count) return nullptr;
    auto& fallback = pa->familyFallbacks[id];
    if (fallback) return fallback;
    IDWriteFactory2* factory = nullptr;
    if (FAILED(pa->dwrite->QueryInterface(IID_PPV_ARGS(&factory))) || !factory)
        return nullptr;
    IDWriteFontFallbackBuilder* builder = nullptr;
    IDWriteFontCollection* collection = nullptr;
    IDWriteFontFallback* system = nullptr;
    if (SUCCEEDED(factory->CreateFontFallbackBuilder(&builder)) && builder &&
        SUCCEEDED(pa->dwrite->GetSystemFontCollection(&collection)) &&
        collection && SUCCEEDED(factory->GetSystemFontFallback(&system)) &&
        system) {
        Vec<DWRITE_UNICODE_RANGE> ranges;
        for (int i = 0; i < list.count; i++) {
            AppendWinFallback(builder, collection, list.families[i], ranges);
        }
        if (SUCCEEDED(builder->AddMappings(system)) &&
            FAILED(builder->CreateFontFallback(&fallback)))
            Rel(&fallback);
    }
    Rel(&system);
    Rel(&collection);
    Rel(&builder);
    Rel(&factory);
    return fallback;
}

static IDWriteInlineObject* EllipsisSign(PaintApp* pa, IDWriteTextFormat* fmt) {
    if (!pa || !fmt || !pa->dwrite) {
        return nullptr;
    }
    IDWriteInlineObject** slot = &pa->ellipsis16;
    if (fmt == pa->font12) {
        slot = &pa->ellipsis12;
    } else if (fmt == pa->font14) {
        slot = &pa->ellipsis14;
    } else if (fmt == pa->font16) {
        slot = &pa->ellipsis16;
    } else if (fmt == pa->font20) {
        slot = &pa->ellipsis20;
    } else if (fmt == pa->font24) {
        slot = &pa->ellipsis24;
    } else if (fmt == pa->fontMono) {
        slot = &pa->ellipsisMono;
    }
    if (!*slot) {
        pa->dwrite->CreateEllipsisTrimmingSign(fmt, slot);
    }
    return *slot;
}

static DWRITE_FONT_WEIGHT DwriteWeight(uint16_t weight) {
    switch (weight & kFontWeightMask) {
        case kFontWeightThin:
            return DWRITE_FONT_WEIGHT_THIN;
        case kFontWeightExtraLight:
            return DWRITE_FONT_WEIGHT_EXTRA_LIGHT;
        case kFontWeightLight:
            return DWRITE_FONT_WEIGHT_LIGHT;
        case kFontWeightExplicitNormal:
            return DWRITE_FONT_WEIGHT_NORMAL;
        case kFontWeightMedium:
            return DWRITE_FONT_WEIGHT_MEDIUM;
        case kFontWeightSemibold:
            return DWRITE_FONT_WEIGHT_SEMI_BOLD;
        case kFontWeightBold:
            return DWRITE_FONT_WEIGHT_BOLD;
        case kFontWeightExtraBold:
            return DWRITE_FONT_WEIGHT_EXTRA_BOLD;
        case kFontWeightBlack:
            return DWRITE_FONT_WEIGHT_BLACK;
        default:
            return DWRITE_FONT_WEIGHT_NORMAL;
    }
}

static int Utf8ToWideN(Str s, WCHAR* wbuf, int cap) {
    if (!s.s || len(s) <= 0 || cap < 2) {
        if (wbuf && cap > 0) {
            wbuf[0] = 0;
        }
        return 0;
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, s.s, len(s), wbuf, cap - 1);
    if (n < 0) {
        n = 0;
    }
    wbuf[n] = 0;
    return n;
}

// The UTF-16 of `s`, NUL-terminated: in `stack` when it fits, and in the
// temp arena when it does not, so a paragraph of any length shapes. A fixed
// buffer turned a run over 2047 UTF-16 units into no layout at all — the
// conversion fails on a short buffer — and such a paragraph drew nothing.
static WCHAR* Utf8ToWideAny(Str s, WCHAR* stack, int stackCap, int* outN) {
    *outN = 0;
    if (!s.s || len(s) <= 0) {
        if (stack && stackCap > 0) {
            stack[0] = 0;
        }
        return stack;
    }
    int need = MultiByteToWideChar(CP_UTF8, 0, s.s, len(s), nullptr, 0);
    if (need <= 0) {
        stack[0] = 0;
        return stack;
    }
    WCHAR* buf = stack;
    if (need + 1 > stackCap) {
        buf = (WCHAR*)Alloc(GetTempArena(), (int)sizeof(WCHAR) * (need + 1));
        if (!buf) {
            stack[0] = 0;
            return stack;
        }
    }
    *outN = Utf8ToWideN(s, buf, need + 1);
    return buf;
}

static int Utf8OffToWide(Str s, int u8off) {
    if (u8off <= 0 || !s.s) {
        return 0;
    }
    if (u8off > len(s)) {
        u8off = len(s);
    }
    return MultiByteToWideChar(CP_UTF8, 0, s.s, u8off, nullptr, 0);
}

static int WideOffToUtf8(Str s, int woff) {
    if (woff <= 0 || !s.s) {
        return 0;
    }
    WCHAR stack[2048];
    int wn = 0;
    WCHAR* wbuf = Utf8ToWideAny(s, stack, 2048, &wn);
    if (woff > wn) {
        woff = wn;
    }
    return WideCharToMultiByte(CP_UTF8, 0, wbuf, woff, nullptr, 0, nullptr,
                               nullptr);
}

// ─── images ───────────────────────────────────────────────────────────────
//
// WIC decodes whatever the machine has a codec for — PNG, JPEG, GIF, BMP,
// TIFF, and HEIC / WebP where Windows ships them — into premultiplied BGRA,
// which is the one format D2D takes without conversion. The pixels are kept
// rather than the D2D bitmap: a DC render target is recreated on a resize or
// a lost device, so the bitmap is rebuilt beside it when the target it was
// made for is no longer the one being drawn into.

void ImageFrameFree(ImageFrame* frame) {
    Rel(&frame->bmp);
    Rel(&frame->grayBmp);
    Free(nullptr, frame->bgra);
}

static int WicFrameDurationMs(IWICBitmapFrameDecode* frame) {
    IWICMetadataQueryReader* metadata = nullptr;
    int duration = 100;
    if (SUCCEEDED(frame->GetMetadataQueryReader(&metadata)) && metadata) {
        PROPVARIANT value = {};
        if (SUCCEEDED(metadata
                          ->GetMetadataByName(L"/grctlext/Delay", &value)) &&
            value.vt == VT_UI2 && value.uiVal > 0) {
            duration = (int)value.uiVal * 10;
        }
        PropVariantClear(&value);
        Rel(&metadata);
    }
    return duration;
}

static bool WicDecodeFrame(IWICImagingFactory* wic,
                           IWICBitmapFrameDecode* frame, ImageFrame* out) {
    IWICFormatConverter* conv = nullptr;
    HRESULT hr = wic->CreateFormatConverter(&conv);
    if (SUCCEEDED(hr)) {
        hr = conv->Initialize(frame, GUID_WICPixelFormat32bppPBGRA,
                              WICBitmapDitherTypeNone, nullptr, 0.f,
                              WICBitmapPaletteTypeMedianCut);
    }
    UINT w = 0, h = 0;
    if (SUCCEEDED(hr)) {
        hr = conv->GetSize(&w, &h);
    }
    uint8_t* px = nullptr;
    if (SUCCEEDED(hr) && w > 0 && h > 0 && w <= UINT_MAX / 4 &&
        h <= UINT_MAX / (w * 4)) {
        UINT stride = w * 4;
        UINT size = stride * h;
        if (size <= 0x7fffffffu) {
            px = (uint8_t*)Alloc(nullptr, (int)size);
            if (!px || FAILED(conv->CopyPixels(nullptr, stride, size, px))) {
                Free(nullptr, px);
                px = nullptr;
            }
        }
    }
    if (px) {
        out->bgra = px;
        out->w = (int)w;
        out->h = (int)h;
        out->durationMs = WicFrameDurationMs(frame);
    }
    Rel(&conv);
    return px != nullptr;
}

RenderImage* RenderImageDecode(PaintApp* pa, const uint8_t* bytes, int len) {
    (void)pa;
    if (!bytes || len <= 0) {
        return nullptr;
    }
    IWICImagingFactory* wic = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                  CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
    if (hr == CO_E_NOTINITIALIZED) {
        // Decoding is the one thing here that needs COM, and it can run on a
        // thread the window layer never initialized: a fetch's worker, or the
        // test suite, which makes a PaintApp and no window at all.
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                              CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
    }
    if (FAILED(hr) || !wic) {
        return nullptr;
    }
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    RenderImage* img = nullptr;
    hr = wic->CreateStream(&stream);
    if (SUCCEEDED(hr)) {
        hr = stream->InitializeFromMemory((BYTE*)bytes, (DWORD)len);
    }
    if (SUCCEEDED(hr)) {
        hr = wic->CreateDecoderFromStream(stream, nullptr,
                                          WICDecodeMetadataCacheOnLoad, &dec);
    }
    UINT frameCount = 0;
    if (SUCCEEDED(hr)) {
        hr = dec->GetFrameCount(&frameCount);
    }
    if (SUCCEEDED(hr) && frameCount > 0) {
        img = RenderImageAlloc(RenderImageStatus::Ready);
        for (UINT i = 0; i < frameCount; i++) {
            IWICBitmapFrameDecode* frame = nullptr;
            ImageFrame decoded = {};
            if (SUCCEEDED(dec->GetFrame(i, &frame)) && frame &&
                WicDecodeFrame(wic, frame, &decoded)) {
                VecAppend(img->frames, decoded);
            }
            Rel(&frame);
        }
        if (img->frames.len == 0) {
            delete img;
            img = nullptr;
        }
    }
    Rel(&dec);
    Rel(&stream);
    Rel(&wic);
    return img;
}

RenderImage* RenderImageFromBgra(PaintApp* pa, const uint8_t* bgra, int w,
                                 int h) {
    (void)pa;
    if (!bgra || w <= 0 || h <= 0 || w > 0x7fffffff / 4 / h) return nullptr;
    ImageFrame frame = {};
    frame.w = w;
    frame.h = h;
    frame.bgra = (uint8_t*)Alloc(nullptr, w * h * 4);
    if (!frame.bgra) {
        return nullptr;
    }
    memcpy(frame.bgra, bgra, (size_t)w * (size_t)h * 4);
    return RenderImageWithFrame(frame);
}

static ID2D1Bitmap* ImageBitmap(PaintCtx* ctx, ImageFrame* frame,
                                bool grayscale) {
    if (frame->bmpTargetGeneration != ctx->rt->generation) {
        Rel(&frame->bmp);
        Rel(&frame->grayBmp);
        frame->bmpTargetGeneration = 0;
    }
    ID2D1Bitmap** out = grayscale ? &frame->grayBmp : &frame->bmp;
    if (*out) {
        return *out;
    }
    uint8_t* pixels = frame->bgra;
    uint8_t* gray = nullptr;
    if (grayscale) {
        size_t n = (size_t)frame->w * (size_t)frame->h * 4;
        if (n > 0x7fffffffu) {
            return nullptr;
        }
        gray = AllocArray<uint8_t>((int)n);
        if (!gray) {
            return nullptr;
        }
        PaintGrayBgraRows(gray, (size_t)frame->w * 4, pixels,
                          (size_t)frame->w * 4, frame->w, frame->h);
        pixels = gray;
    }
    D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(D2D1::PixelFormat(
        DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    D2D1_SIZE_U size = D2D1::SizeU((UINT32)frame->w, (UINT32)frame->h);
    UINT32 pitch = (UINT32)frame->w * 4;
    HRESULT hr = ctx->rt->rt->CreateBitmap(size, pixels, pitch, props, out);
    Free(nullptr, gray);
    if (FAILED(hr) || !*out) {
        return nullptr;
    }
    frame->bmpTargetGeneration = ctx->rt->generation;
    return *out;
}

void PaintBackendRenderImageDraw(PaintCtx* ctx, RenderImage* img, Bounds bounds,
                                 Bounds imageBounds, int frameIndex,
                                 float radius, bool grayscale) {
    if (!ctx || !ctx->rt || !ctx->rt->rt || !img || len(img->frames) <= 0 ||
        bounds.w <= 0 || bounds.h <= 0 || imageBounds.w <= 0 ||
        imageBounds.h <= 0) {
        return;
    }
    frameIndex = RenderImageFrameIndex(img, frameIndex);
    ID2D1RenderTarget* rt = ctx->rt->rt;
    ID2D1Bitmap* bitmap = ImageBitmap(ctx, &img->frames[frameIndex], grayscale);
    if (!bitmap) {
        return;
    }
    D2D1_RECT_F outer = D2D1::RectF(bounds.x, bounds.y, bounds.x + bounds.w,
                                    bounds.y + bounds.h);
    D2D1_RECT_F dst =
        D2D1::RectF(imageBounds.x, imageBounds.y, imageBounds.x + imageBounds.w,
                    imageBounds.y + imageBounds.h);
    float op = ctx->opacity < 0 ? 0.f : (ctx->opacity > 1 ? 1.f : ctx->opacity);
    ID2D1Layer* layer = nullptr;
    ID2D1RoundedRectangleGeometry* geometry = nullptr;
    if (radius > 0) {
        float half = (bounds.w < bounds.h ? bounds.w : bounds.h) * 0.5f;
        float r = radius > half ? half : radius;
        HRESULT hr = ctx->pa->d2d->CreateRoundedRectangleGeometry(
            D2D1::RoundedRect(outer, r, r), &geometry);
        if (SUCCEEDED(hr) && geometry && SUCCEEDED(rt->CreateLayer(&layer)) &&
            layer) {
            D2D1_LAYER_PARAMETERS params = {};
            params.contentBounds = D2D1::InfiniteRect();
            params.geometricMask = geometry;
            params.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
            params.maskTransform = D2D1::IdentityMatrix();
            params.opacity = 1.f;
            params.layerOptions = D2D1_LAYER_OPTIONS_NONE;
            rt->PushLayer(params, layer);
        } else {
            rt->PushAxisAlignedClip(outer, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        }
    } else {
        rt->PushAxisAlignedClip(outer, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    }
    rt->DrawBitmap(bitmap, dst, op, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    if (layer) {
        rt->PopLayer();
    } else {
        rt->PopAxisAlignedClip();
    }
    Rel(&geometry);
    Rel(&layer);
}

// gpui text_system: padding_top = (line_height - ascent - descent) / 2.
static void ApplyLineHeight(IDWriteTextLayout* layout, float fontSize,
                            float mult) {
    if (!layout || fontSize <= 0) {
        return;
    }
    // Every line of one layout has the same metrics, so only the first is
    // wanted — but DirectWrite answers a buffer shorter than the line count
    // with E_NOT_SUFFICIENT_BUFFER and writes nothing, so a wrapped run has
    // to be asked for in full. Without this the spacing was left alone on
    // exactly the runs that have more than one line, and a wrapped paragraph
    // came out at the font's natural leading instead of GPUI's phi box.
    UINT32 n = 0;
    layout->GetLineMetrics(nullptr, 0, &n);
    if (n == 0) {
        return;
    }
    // A run of more lines than the stack buffer holds is asked for in full
    // too: a short buffer is the same E_NOT_SUFFICIENT_BUFFER, and a
    // paragraph past 256 lines kept the font's natural leading.
    enum : uint16_t {
        kMaxLines = 256
    };
    DWRITE_LINE_METRICS stack[kMaxLines] = {};
    DWRITE_LINE_METRICS* lm = stack;
    if (n > kMaxLines) {
        lm = (DWRITE_LINE_METRICS*)Alloc(
            GetTempArena(), (int)(sizeof(DWRITE_LINE_METRICS) * n));
        if (!lm) {
            return;
        }
    }
    UINT32 got = 0;
    if (FAILED(layout->GetLineMetrics(lm, n, &got)) || got == 0 ||
        lm[0].height <= 0) {
        return;
    }
    float box = fontSize * (mult > 0 ? mult : kLineHeight);
    float baseline = lm[0].baseline + (box - lm[0].height) * 0.5f;
    layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, box, baseline);
}

struct TextLayout {
    TextLayoutHead head;
    IDWriteTextLayout* layout = nullptr;
    bool bidiGeometry = false;
};

static IDWriteTextLayout* Dw(TextLayout* tl) {
    return tl ? tl->layout : nullptr;
}

bool TextLayoutClusterWidths(TextLayout* tl, Str s, float* widths) {
    if (!tl) return false;
    UINT32 count = 0;
    DWRITE_CLUSTER_METRICS local[128];
    auto* metrics = local;
    UINT32 capacity = dimofi(local);
    Vec<DWRITE_CLUSTER_METRICS> overflow;
    HRESULT hr = Dw(tl)->GetClusterMetrics(metrics, capacity, &count);
    if (hr == HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) &&
        count <= (UINT32)len(s)) {
        capacity = count;
        metrics = VecAppendBlanks(overflow, (int)capacity);
        if (!metrics) return false;
        hr = Dw(tl)->GetClusterMetrics(metrics, capacity, &count);
    }
    if (FAILED(hr) || count > capacity) return false;
    int byte = 0;
    int utf16 = 0;
    int end = 0;
    for (UINT32 i = 0; i < count && byte < len(s); i++) {
        widths[byte] = metrics[i].width;
        end += metrics[i].length;
        while (byte < len(s) && utf16 < end) {
            uint32_t codepoint;
            int size = Utf8At(s, byte, &codepoint);
            utf16 += codepoint > 0xffff ? 2 : 1;
            byte += size;
        }
    }
    return byte == len(s) && utf16 == end;
}

TextLayout* TextLayoutNew(PaintCtx* ctx, Str s, float fontSize, float maxW,
                          bool wrap, uint16_t weight, float lineH,
                          Size* outSize, TextAlign align) {
    if (!ctx || !ctx->pa || !ctx->pa->dwrite || !s.s || len(s) <= 0) {
        return nullptr;
    }
    IDWriteTextFormat* fmt = FontFor(ctx->pa, fontSize, weight);
    if (!fmt) {
        return nullptr;
    }
    WCHAR stack[2048];
    int n = 0;
    WCHAR* wbuf = Utf8ToWideAny(s, stack, 2048, &n);
    if (n <= 0) {
        return nullptr;
    }
    IDWriteTextLayout* layout = nullptr;
    float layoutW = maxW > 0 ? maxW : 10000.f;
    HRESULT hr = ctx->pa->dwrite->CreateTextLayout(wbuf, (UINT32)n, fmt,
                                                   layoutW, 4000.f, &layout);
    if (FAILED(hr) || !layout) {
        return nullptr;
    }
    DWRITE_TEXT_RANGE range = {0, (UINT32)n};
    if (fontSize > 0) {
        layout->SetFontSize(fontSize, range);
    }
    // font_family: the named family over the format's default face, when
    // the system collection has it.
    if (const WCHAR* family = InstalledFamily(ctx->pa, weight)) {
        layout->SetFontFamilyName(family, range);
    }
    if (auto* fallback = WinFontFallbacks(ctx->pa, FontFamilyOf(weight))) {
        IDWriteTextLayout2* custom = nullptr;
        if (SUCCEEDED(layout->QueryInterface(IID_PPV_ARGS(&custom))) &&
            custom && FAILED(custom->SetFontFallback(fallback)))
            logf("DirectWrite could not apply the font fallback list\n");
        Rel(&custom);
    }
    if (weight & kFontWeightMask) {
        layout->SetFontWeight(DwriteWeight(weight), range);
    }
    if (weight & kFontUnderline) {
        layout->SetUnderline(TRUE, range);
    }
    if (weight & kFontStrike) {
        layout->SetStrikethrough(TRUE, range);
    }
    if (weight & kFontItalic) {
        layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, range);
    }
    const TextFontRanges& fonts = ctx->textFontRanges;
    for (int i = 0; i < fonts.count; i++) {
        const TextFontRange& span = fonts.ranges[i];
        int lo = Utf8OffToWide(s, span.lo);
        int hi = Utf8OffToWide(s, span.hi);
        if (hi <= lo) continue;
        DWRITE_TEXT_RANGE bytes = {(UINT32)lo, (UINT32)(hi - lo)};
        if (span.weight &&
            FAILED(layout->SetFontWeight(DwriteWeight(span.weight), bytes))) {
            layout->Release();
            return nullptr;
        }
        if (span.style != HighlightFontStyle::Inherit) {
            DWRITE_FONT_STYLE style = DWRITE_FONT_STYLE_NORMAL;
            if (span.style == HighlightFontStyle::Italic)
                style = DWRITE_FONT_STYLE_ITALIC;
            if (span.style == HighlightFontStyle::Oblique)
                style = DWRITE_FONT_STYLE_OBLIQUE;
            if (FAILED(layout->SetFontStyle(style, bytes))) {
                layout->Release();
                return nullptr;
            }
        }
    }
    // font_features: gpui_windows hands a run's features to DirectWrite as
    // an IDWriteTypography over the whole run.
    if (weight & kFontTabularNums) {
        IDWriteTypography* typo = nullptr;
        if (SUCCEEDED(ctx->pa->dwrite->CreateTypography(&typo)) && typo) {
            DWRITE_FONT_FEATURE tnum = {DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES,
                                        1};
            if (SUCCEEDED(typo->AddFontFeature(tnum))) {
                layout->SetTypography(typo, range);
            }
        }
        Rel(&typo);
    }
    layout->SetWordWrapping(wrap && maxW > 0 ? DWRITE_WORD_WRAPPING_WRAP
                                             : DWRITE_WORD_WRAPPING_NO_WRAP);
    ApplyLineHeight(layout, fontSize, lineH);
    // The paragraph takes its first strong character's direction, as Pango
    // and Core Text do. DirectWrite defaults to LTR, which put the trailing
    // "..." of an Arabic or Hebrew label on the right, before the words.
    bool rtl = FirstStrongBidi(s) == ParagraphBidi::Right;
    if (rtl) {
        layout->SetReadingDirection(DWRITE_READING_DIRECTION_RIGHT_TO_LEFT);
    }
    DWRITE_TEXT_METRICS m = {};
    layout->GetMetrics(&m);
    if (align != TextAlign::Left || rtl) {
        // An unconstrained run was laid into a 10000-DIP box; its lines align
        // inside the widest of them instead, as they do on the other backends.
        if (maxW <= 0) {
            layout->SetMaxWidth(m.widthIncludingTrailingWhitespace);
        }
        // TextAlign is visual; in an RTL paragraph DirectWrite's leading
        // edge is the right one.
        DWRITE_TEXT_ALIGNMENT a = DWRITE_TEXT_ALIGNMENT_LEADING;
        if (align == TextAlign::Center) {
            a = DWRITE_TEXT_ALIGNMENT_CENTER;
        } else if ((align == TextAlign::Right) != rtl) {
            a = DWRITE_TEXT_ALIGNMENT_TRAILING;
        }
        layout->SetTextAlignment(a);
    }
    if (outSize) {
        outSize->w = m.widthIncludingTrailingWhitespace;
        outSize->h = m.height;
    }
    auto* tl = new TextLayout();
    tl->head.textLen = len(s);
    tl->layout = layout;
    tl->bidiGeometry = rtl || m.maxBidiReorderingDepth > 1;
    tl->head.generation = PaintResourceGenerationNew();
    return tl;
}

Size TextLayoutSize(TextLayout* tl) {
    if (!tl) {
        return Size{0, 0};
    }
    DWRITE_TEXT_METRICS m = {};
    if (FAILED(Dw(tl)->GetMetrics(&m))) {
        return Size{0, 0};
    }
    // An aligned run's lines start `left` in; a left-aligned one's at zero.
    float left = m.left > 0 ? m.left : 0.f;
    return Size{left + m.widthIncludingTrailingWhitespace, m.height};
}

void TextLayoutDestroy(TextLayout* tl) {
    Rel(&tl->layout);
    delete tl;
}

bool PaintBackendTextLayoutSpansAccepted(const TextLayout* tl, int n) {
    return tl && n > 0;
}

bool PaintBackendTextLayoutSpans(PaintCtx* ctx, TextLayout* tl, Str text,
                                 float x, float y, Rgba base,
                                 const TextSpan* spans, int n) {
    if (!ctx || !ctx->rt || !ctx->rt->rt) return false;
    // Drawing the whole line through one clip per token made Direct2D
    // submit the same glyphs repeatedly. Drawing effects partition that
    // same shaped layout into colored runs in one DrawTextLayout call.
    // Effects own their brushes; clear them before returning because this
    // cached layout may next be drawn in another color or render target.
    IDWriteTextLayout* layout = Dw(tl);
    bool ok = true;
    for (int i = 0; i < n; i++) {
        int lo = Utf8OffToWide(text, spans[i].lo);
        int hi = Utf8OffToWide(text, spans[i].hi);
        if (hi <= lo) continue;
        ID2D1SolidColorBrush* brush = nullptr;
        HRESULT hr = ctx->rt->rt->CreateSolidColorBrush(
            ToD2D(PaintFade(ctx, spans[i].color)), &brush);
        if (SUCCEEDED(hr)) {
            hr = layout
                     ->SetDrawingEffect(brush, {(UINT32)lo, (UINT32)(hi - lo)});
        }
        Rel(&brush);
        if (FAILED(hr)) {
            ok = false;
            break;
        }
    }
    if (ok) {
        TextLayoutDraw(ctx, tl, x, y, base, false);
    }
    layout->SetDrawingEffect(nullptr, {0, UINT32_MAX});
    return ok;
}

void PaintBackendTextLayoutDraw(PaintCtx* ctx, TextLayout* tl, float x, float y,
                                Rgba c, bool clip, float clipW) {
    ID2D1SolidColorBrush* b = Brush(ctx, c);
    if (!tl || !b) {
        return;
    }
    // GPUI's `truncate()` is `text_overflow: Ellipsis`, so a run that does not
    // fit ends in one rather than being cut through a glyph. DirectWrite draws
    // it from a trimming sign against the layout's own max width — and a
    // non-wrapping run was shaped unconstrained, so both are set here, on the
    // way in, and cleared on the way out: the same cached run can be drawn
    // truncated in one cell and whole in another.
    //
    // CreateEllipsisTrimmingSign takes IDWriteTextFormat. The layout is one,
    // but feeding it back copies its current trimming sign into the new sign's
    // inner layout. Each truncated draw then nests another InlineLayout, and
    // Release of a cached run recurses until the stack overflows. A factory
    // format has no trimming.
    IDWriteTextLayout* layout = Dw(tl);
    FLOAT savedW = 0;
    bool ellipsized = false;
    if (clip && clipW > 0) {
        savedW = layout->GetMaxWidth();
        layout->SetMaxWidth(clipW);
        DWRITE_TRIMMING trim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        IDWriteInlineObject* sign =
            EllipsisSign(ctx->pa, FontFor(ctx->pa, layout->GetFontSize(), 0));
        if (sign) {
            layout->SetTrimming(&trim, sign);
        }
        ellipsized = true;
    }
    // Not D2D1_DRAW_TEXT_OPTIONS_CLIP: it cuts to the layout box, whose
    // height is the line box, and a descender's ink runs below a line box of
    // relative 1.0 — which is what hid the tails of "g" and "y". The trimming
    // sign above already ends the run at its width, and the element-level
    // clip still bounds it horizontally, so the ellipsis survives without the
    // `overflow_hidden` upstream dropped.
    // ENABLE_COLOR_FONT: an emoji is drawn in its own colours, as GPUI's
    // text system rasterizes colour glyphs, rather than as a monochrome
    // outline in the run's colour.
    D2D1_DRAW_TEXT_OPTIONS opt = D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT;
    ctx->rt->rt->DrawTextLayout(D2D1::Point2F(x, y), layout, b, opt);
    if (ellipsized) {
        DWRITE_TRIMMING none = {DWRITE_TRIMMING_GRANULARITY_NONE, 0, 0};
        layout->SetTrimming(&none, nullptr);
        layout->SetMaxWidth(savedW);
    }
}

int TextLayoutHitPoint(TextLayout* tl, Str s, float relX, float relY) {
    if (!tl) {
        return 0;
    }
    int wn = Utf8OffToWide(s, len(s));
    BOOL trailing = FALSE;
    BOOL inside = FALSE;
    DWRITE_HIT_TEST_METRICS m = {};
    Dw(tl)->HitTestPoint(relX, relY, &trailing, &inside, &m);
    int wpos = (int)m.textPosition;
    if (trailing) {
        wpos += (int)m.length;
    }
    wpos = ClampI(wpos, 0, wn);
    return WideOffToUtf8(s, wpos);
}

bool TextLayoutCaretPoint(TextLayout* tl, Str text, int offset, bool trailing,
                          float* x, float* y, float* height) {
    if (!tl || !tl->bidiGeometry) return false;
    offset = ClampI(offset, 0, len(text));
    trailing = trailing && offset > 0;
    int at = trailing ? Utf8Prev(text, offset) : offset;
    FLOAT px = 0, py = 0;
    DWRITE_HIT_TEST_METRICS hit = {};
    if (FAILED(Dw(tl)->HitTestTextPosition((UINT32)Utf8OffToWide(text, at),
                                           trailing, &px, &py, &hit))) {
        return false;
    }
    *x = px;
    *y = hit.top;
    *height = hit.height;
    return true;
}

float TextLayoutBaseline(TextLayout* tl) {
    if (!tl) {
        return 0;
    }
    DWRITE_LINE_METRICS line = {};
    UINT32 actual = 0;
    if (FAILED(Dw(tl)->GetLineMetrics(&line, 1, &actual)) || actual == 0) {
        return 0;
    }
    return (float)line.baseline;
}

static int DwriteBidiRangeRects(IDWriteTextLayout* layout, int lo, int hi,
                                float top, float height, float extendRight,
                                Bounds* out, int max) {
    DWRITE_HIT_TEST_METRICS local[16];
    auto* ranges = local;
    UINT32 count = 0;
    UINT32 capacity = dimofi(local);
    HRESULT hr =
        layout->HitTestTextRange(lo, hi - lo, 0, 0, ranges, capacity, &count);
    Vec<DWRITE_HIT_TEST_METRICS> overflow;
    if (hr == HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) &&
        count <= INT_MAX / sizeof(*ranges)) {
        capacity = count;
        ranges = VecAppendBlanks(overflow, (int)count);
        if (!ranges) return -1;
        hr = layout->HitTestTextRange(lo, hi - lo, 0, 0, ranges, capacity,
                                      &count);
    }
    if (FAILED(hr) || count > capacity) return -1;
    // Hit testing returns logical runs. Emit visual ranges from left to
    // right, merging only where the runs touch.
    if (count > 1) {
        qsort(ranges, count, sizeof(*ranges), [](const void* a, const void* b) {
            float left = static_cast<const DWRITE_HIT_TEST_METRICS*>(a)->left;
            float right = static_cast<const DWRITE_HIT_TEST_METRICS*>(b)->left;
            return (left > right) - (left < right);
        });
    }
    int n = 0;
    for (UINT32 i = 0; i < count && n < max;) {
        float left = ranges[i].left;
        float right = left + ranges[i].width;
        ++i;
        while (i < count && ranges[i].left <= right) {
            right = std::max(right, ranges[i].left + ranges[i].width);
            ++i;
        }
        if (i == count && extendRight > 0.f)
            right = std::max(right, extendRight);
        out[n++] = {left, top, right - left, height};
    }
    return n;
}

int TextLayoutRangeRects(TextLayout* tl, Str s, int u8a, int u8b, Bounds* out,
                         int max) {
    if (!tl || !out || max <= 0 || u8a >= u8b) {
        return 0;
    }
    IDWriteTextLayout* layout = Dw(tl);
    int wa = Utf8OffToWide(s, u8a);
    int wb = Utf8OffToWide(s, u8b);
    if (wa > wb) {
        int t = wa;
        wa = wb;
        wb = t;
    }
    DWRITE_TEXT_METRICS tm = {};
    if (FAILED(layout->GetMetrics(&tm))) return 0;
    UINT32 lineCount = tm.lineCount;
    if (lineCount == 0) {
        return 0;
    }
    // Every line, however many the run wraps to: a range on the 33rd line of
    // a long paragraph is as findable as one on the first. GetLineMetrics
    // answers the full count even when the buffer is short, so a fixed
    // buffer read past its end for any run longer than it.
    DWRITE_LINE_METRICS stackLines[32] = {};
    DWRITE_LINE_METRICS* lines = stackLines;
    if (lineCount > 32) {
        lines = (DWRITE_LINE_METRICS*)Alloc(
            GetTempArena(), (int)(sizeof(DWRITE_LINE_METRICS) * lineCount));
        if (!lines) {
            return 0;
        }
    }
    UINT32 actual = 0;
    if (FAILED(layout->GetLineMetrics(lines, lineCount, &actual)) ||
        actual > lineCount) {
        return 0;
    }
    UINT32 pos = 0;
    int n = 0;
    // Each rectangle is its line's box, from the line's top: the hit-test y
    // is where the glyphs start, which under the phi line box is half the
    // leading further down, and a rectangle from there reached that far into
    // the line below.
    float lineTop = tm.top;
    for (UINT32 i = 0; i < actual && n < max; i++) {
        int lineStart = (int)pos;
        int lineEnd = lineStart + (int)lines[i].length;
        int visEnd = lineEnd - (int)lines[i].newlineLength;
        pos = (UINT32)lineEnd;
        float top = lineTop;
        lineTop += lines[i].height;
        int lo = wa > lineStart ? wa : lineStart;
        int hi = wb < visEnd ? wb : visEnd;
        if (lo >= hi) {
            continue;
        }
        if (tl->bidiGeometry) {
            float extendRight = wb > visEnd ? tm.layoutWidth : 0.f;
            int got = DwriteBidiRangeRects(layout, lo, hi, top, lines[i].height,
                                           extendRight, out + n, max - n);
            if (got >= 0) {
                n += got;
                continue;
            }
        }
        FLOAT x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        DWRITE_HIT_TEST_METRICS a = {}, b = {};
        layout->HitTestTextPosition((UINT32)lo, FALSE, &x0, &y0, &a);
        float left = x0;
        float right;
        if (hi >= visEnd && hi > lineStart) {
            // The position *at* the end of a wrapped line hit-tests to the
            // start of the next one — x of zero, y a line down — so the end
            // of the run is the trailing edge of the last character on this
            // line. Reading it as a leading hit put the right edge left of
            // the left one, and the swap below then painted the whole line.
            layout->HitTestTextPosition((UINT32)(hi - 1), TRUE, &x1, &y1, &b);
            right = x1;
        } else {
            layout->HitTestTextPosition((UINT32)hi, FALSE, &x1, &y1, &b);
            right = x1;
        }
        if (right < left) {
            float tmp = left;
            left = right;
            right = tmp;
        }
        // A selection that carries on past this line covers the rest of its
        // line box, the way a text editor draws it.
        if (wb > visEnd && lo < visEnd) {
            right = tm.layoutWidth;
        }
        out[n].x = left;
        out[n].y = top;
        out[n].w = right - left;
        out[n].h = lines[i].height;
        n++;
    }
    return n;
}

void PaintBackendPathStrokeStyled(PaintCtx* ctx, Path* p, float stroke, Rgba c,
                                  const StrokeStyle& style, float dx, float dy) {
    ID2D1PathGeometry* g = PathSeal(p);
    ID2D1SolidColorBrush* b = Brush(ctx, c);
    if (!g || !b) {
        return;
    }
    ID2D1StrokeStyle* ss = StrokeStyleFor(ctx, nullptr, 0, style);
    bool offset = PathOffsetBegin(ctx, dx, dy);
    ctx->rt->rt->DrawGeometry(g, b, stroke, ss);
    PathOffsetEnd(ctx, offset);
    Rel(&ss);
}

void PaintBackendPathStrokeGradientStyled(PaintCtx* ctx, Path* p, float stroke,
                                          float x0, float y0, float x1,
                                          float y1, Rgba from, Rgba to,
                                          const StrokeStyle& style, float dx,
                                          float dy) {
    ID2D1PathGeometry* g = PathSeal(p);
    if (!g || !ctx || !ctx->rt) {
        return;
    }
    ID2D1LinearGradientBrush* gb = LinearBrush(ctx, x0, y0, x1, y1, from, to);
    if (!gb) {
        PathStrokeStyled(ctx, p, stroke, from, style, dx, dy);
        return;
    }
    ID2D1StrokeStyle* ss = StrokeStyleFor(ctx, nullptr, 0, style);
    bool offset = PathOffsetBegin(ctx, dx, dy);
    ctx->rt->rt->DrawGeometry(g, gb, stroke, ss);
    PathOffsetEnd(ctx, offset);
    Rel(&ss);
    gb->Release();
}
} // namespace gpui
