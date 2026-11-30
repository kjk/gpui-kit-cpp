/* The browser window: the canvas, the DOM events, the animation-frame loop,
   and the process entry point. The mirror of Window_win.cpp and
   Window_linux.cpp; everything any of them decides is delegated to
   WindowCommon.cpp.

   Like the cairo target, the canvas runs at 96 dpi, so one DIP is one CSS
   pixel. Pointer positions are translated from viewport to canvas coordinates
   so an embedding page may place the canvas away from the origin.

   Where a page is not a desktop:

   - One window. A tab has one canvas, and a second WindowOpen answers null
     rather than pretending. Every example in this tree opens one.
   - A standalone window fills the viewport; an embedded one uses the host's
     canvas bounds. There is no frame to minimize, and the maximize control
     asks for fullscreen; a drag on the caption cannot move a browser tab.
   - The clipboard is asynchronous. ClipboardSetText writes through
     navigator.clipboard, which works because every path to it here is inside
     a keystroke; ClipboardGetText answers a mirror that the DOM `paste` event
     fills in, and the paste chord is driven by that event rather than by its
     keydown so the mirror is never a keystroke behind. Outside that event the
     synchronous read is empty, and a Paste from a menu reads through
     ClipboardReadAsync (navigator.clipboard.readText) instead.
   - AppRun does not return. emscripten_set_main_loop unwinds the stack and
     hands the tab back to the browser, which is the only way a C main loop
     and an event loop can share one thread. Nothing after AppRun in an
     example runs, which on a page is what closing the tab is for. */

#include "gpui/platform.h"
#include "gpui/paint.h"
#include "sys/executor.h"

#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#include <math.h>

namespace gpui {

struct PlatWindow {
    // The canvas box, in CSS pixels, which are DIPs here.
    int cssW = 0;
    int cssH = 0;
    // Monotonic deadline for the next tick; 0 when the timer is off.
    double nextTick = 0;
    bool open = true;
};

// One canvas per tab, so one window per App, held here the way the X11 half
// holds its Display.
static Window* gWin = nullptr;
static Str gClipboard = {};

// The canvas id the shell page provides, and which Paint_wasm.cpp binds.
static const char* kCanvasSel = "#gpui-canvas";

double TimeNow() {
    double simulated = 0;
    if (TestPlatformNow(&simulated)) {
        return simulated;
    }
    static double start = -1;
    double now = emscripten_get_now() / 1000.0;
    if (start < 0) {
        start = now;
    }
    return now - start;
}

// ─── the page ─────────────────────────────────────────────────────────────

// clang-format off

// Find or make the canvas, hand it to the paint backend, and answer its CSS
// size. The shell page normally supplies the element; making one
// here means a bare page still runs.
EM_JS(void, GpJsAttach, (int* outW, int* outH), {
    let c = document.getElementById("gpui-canvas");
    if (!c) {
        c = document.createElement("canvas");
        c.id = "gpui-canvas";
        c.style.position = "fixed";
        c.style.inset = "0";
        c.style.width = "100%";
        c.style.height = "100%";
        c.style.display = "block";
        document.body.appendChild(c);
    }
    // The canvas takes keystrokes, so it has to be able to hold the focus.
    if (!c.hasAttribute("tabindex")) {
        c.setAttribute("tabindex", "0");
    }
    c.style.outline = "none";
    const G = globalThis.__gpui;
    G.canvas = c;
    G.ctx = c.getContext("2d");
    // The embeddable host API corresponding to story-web::set_theme. The
    // exported C entry point handles lifetime and dispatches to the app.
    Module.set_theme = function(dark) {
        Module._gpui_wasm_set_theme(dark ? 1 : 0);
    };
    if (!G.resizeObserver && typeof ResizeObserver !== "undefined") {
        G.resizeObserver = new ResizeObserver(function() {
            _gpui_wasm_resize();
        });
        G.resizeObserver.observe(c);
    }
    const r = c.getBoundingClientRect();
    HEAP32[outW >> 2] = Math.max(1, Math.round(r.width));
    HEAP32[outH >> 2] = Math.max(1, Math.round(r.height));
});

EM_JS(void, GpJsCanvasOrigin, (float* outX, float* outY), {
    const r = globalThis.__gpui.canvas.getBoundingClientRect();
    HEAPF32[outX >> 2] = r.left;
    HEAPF32[outY >> 2] = r.top;
});

// story-web's run(story, dark): the standalone page may name one embedded
// story and its initial theme. Existing command-line arguments still win.
EM_JS(int, GpJsPageOptions, (char* slug, int cap), {
    const q = new URLSearchParams(globalThis.location?.search || "");
    const name = q.get("story") || "";
    const bytes = new TextEncoder().encode(name);
    const n = Math.min(bytes.length, cap - 1);
    HEAPU8.set(bytes.subarray(0, n), slug);
    HEAPU8[slug + n] = 0;
    const dark = q.get("dark");
    return (n > 0 ? 1 : 0) | (dark === "1" || dark === "true" ? 2 : 0);
});

EM_JS(void, GpJsViewport, (int* outW, int* outH), {
    const c = globalThis.__gpui.canvas;
    const r = c.getBoundingClientRect();
    HEAP32[outW >> 2] = Math.max(1, Math.round(r.width));
    HEAP32[outH >> 2] = Math.max(1, Math.round(r.height));
});

EM_JS(void, GpJsSetTitle, (const char* s, int len), {
    document.title = globalThis.__gpui.str(s, len);
});

EM_JS(void, GpJsSetCursor, (int kind), {
    // In CursorKind order.
    const names = [
        "default", "text", "pointer", "col-resize", "row-resize", "crosshair",
        "grabbing", "grab", "w-resize", "e-resize", "ew-resize", "n-resize",
        "s-resize", "ns-resize", "nwse-resize", "nesw-resize", "vertical-text",
        "not-allowed", "alias", "copy", "context-menu"
    ];
    const c = globalThis.__gpui.canvas;
    if (c) {
        c.style.cursor = kind === names.length ? "none" : (names[kind] || "default");
    }
});

// A CursorImage as a CSS url() cursor, made once per image and kept in
// __gpui.cursorImages by id. CSS takes straight alpha in CSS pixels, so the
// premultiplied device pixels are unpremultiplied and drawn at 1/dpr.
EM_JS(void, GpJsSetCursorImage,
      (int id, const uint8_t* rgba, int w, int h, int hotX, int hotY,
       int kind), {
    const g = globalThis.__gpui;
    const c = g.canvas;
    if (!c) {
        return;
    }
    g.cursorImages = g.cursorImages || {};
    let css = g.cursorImages[id];
    if (!css) {
        const src = document.createElement("canvas");
        src.width = w;
        src.height = h;
        const data = new ImageData(w, h);
        for (let i = 0; i < w * h * 4; i += 4) {
            const a = HEAPU8[rgba + i + 3];
            const k = a ? 255 / a : 0;
            data.data[i] = Math.min(255, Math.round(HEAPU8[rgba + i] * k));
            data.data[i + 1] = Math.min(255, Math.round(HEAPU8[rgba + i + 1] * k));
            data.data[i + 2] = Math.min(255, Math.round(HEAPU8[rgba + i + 2] * k));
            data.data[i + 3] = a;
        }
        src.getContext("2d").putImageData(data, 0, 0);
        const dpr = globalThis.devicePixelRatio || 1;
        let out = src;
        if (dpr !== 1) {
            out = document.createElement("canvas");
            out.width = Math.max(1, Math.round(w / dpr));
            out.height = Math.max(1, Math.round(h / dpr));
            out.getContext("2d").drawImage(src, 0, 0, out.width, out.height);
        }
        css = "url(" + out.toDataURL("image/png") + ") " +
              Math.round(hotX / dpr) + " " + Math.round(hotY / dpr);
        g.cursorImages[id] = css;
    }
    const names = [
        "default", "text", "pointer", "col-resize", "row-resize", "crosshair",
        "grabbing", "grab", "w-resize", "e-resize", "ew-resize", "n-resize",
        "s-resize", "ns-resize", "nwse-resize", "nesw-resize", "vertical-text",
        "not-allowed", "alias", "copy", "context-menu"
    ];
    c.style.cursor = css + ", " + (names[kind] || "default");
});

EM_JS(void, GpJsCursorImageFree, (int id), {
    const g = globalThis.__gpui;
    if (g && g.cursorImages) {
        delete g.cursorImages[id];
    }
});

EM_JS(void, GpJsOpenUrl, (const char* s, int len), {
    globalThis.open(globalThis.__gpui.str(s, len), "_blank", "noopener");
});

EM_JS(void, GpJsClipboardWrite, (const char* s, int len), {
    const text = globalThis.__gpui.str(s, len);
    globalThis.__gpuiClip = text;
    if (navigator.clipboard && navigator.clipboard.writeText) {
        navigator.clipboard.writeText(text).catch(function() {});
    }
});

// How many bytes the mirror holds, so the caller can size a buffer for it.
EM_JS(int, GpJsClipboardLen, (), {
    const t = globalThis.__gpuiClip;
    return t ? globalThis.__gpui.u8len(t) : 0;
});

EM_JS(void, GpJsClipboardRead, (char* out, int cap), {
    const t = globalThis.__gpuiClip || "";
    const b = new TextEncoder().encode(t);
    const n = Math.min(b.length, cap);
    HEAPU8.set(b.subarray(0, n), out);
});

EM_JS(int, GpJsClipboardImageLen, (), {
    const b = globalThis.__gpuiClipImage;
    return b ? b.length : 0;
});

EM_JS(void, GpJsClipboardImageRead, (char* out, int cap), {
    const b = globalThis.__gpuiClipImage;
    if (b) {
        HEAPU8.set(b.subarray(0, cap), out);
    }
});

// read_from_clipboard_async: navigator.clipboard.readText, started inside the
// click that asked for it so the browser allows it. The answer lands in its
// own slot and is handed back through gpui_wasm_clipboard_read. A page without
// the API (an insecure origin) answers the in-page mirror instead, which holds
// the last copy or paste this page saw.
EM_JS(void, GpJsClipboardReadAsync, (), {
    const done = function(t, image) {
        globalThis.__gpuiClipAsync = t || "";
        globalThis.__gpuiClipAsyncImage = image || null;
        _gpui_wasm_clipboard_read();
    };
    if (navigator.clipboard && navigator.clipboard.read) {
        navigator.clipboard.read().then(async function(items) {
            let text = "";
            let image = null;
            const imageTypes = ["image/png", "image/jpeg", "image/bmp", "image/tiff"];
            for (const item of items) {
                if (!text && item.types.includes("text/plain")) {
                    text = await (await item.getType("text/plain")).text();
                }
                if (!image) {
                    const type = imageTypes.find(function(t) { return item.types.includes(t); });
                    if (type) {
                        image = new Uint8Array(await (await item.getType(type)).arrayBuffer());
                    }
                }
            }
            done(text, image);
        }, function(e) {
            console.warn("failed to read the clipboard for paste: " + e);
            done("", null);
        });
        return;
    }
    if (navigator.clipboard && navigator.clipboard.readText) {
        navigator.clipboard.readText().then(function(t) { done(t, null); }, function(e) {
            console.warn("failed to read the clipboard for paste: " + e);
            done("", null);
        });
    } else {
        done(globalThis.__gpuiClip || "", null);
    }
});

EM_JS(int, GpJsClipboardAsyncLen, (), {
    const t = globalThis.__gpuiClipAsync;
    return t ? globalThis.__gpui.u8len(t) : 0;
});

EM_JS(void, GpJsClipboardAsyncRead, (char* out, int cap), {
    const t = globalThis.__gpuiClipAsync || "";
    globalThis.__gpuiClipAsync = "";
    const b = new TextEncoder().encode(t);
    const n = Math.min(b.length, cap);
    HEAPU8.set(b.subarray(0, n), out);
});

EM_JS(int, GpJsClipboardAsyncImageLen, (), {
    const b = globalThis.__gpuiClipAsyncImage;
    return b ? b.length : 0;
});

EM_JS(void, GpJsClipboardAsyncImageRead, (char* out, int cap), {
    const b = globalThis.__gpuiClipAsyncImage;
    globalThis.__gpuiClipAsyncImage = null;
    if (b) {
        HEAPU8.set(b.subarray(0, cap), out);
    }
});

EM_JS(int, GpJsReduceMotion, (), {
    return globalThis.matchMedia &&
           globalThis.matchMedia("(prefers-reduced-motion: reduce)").matches
        ? 1 : 0;
});

EM_JS(int, GpJsFullscreen, (), {
    return document.fullscreenElement ? 1 : 0;
});

EM_JS(void, GpJsSetFullscreen, (int on), {
    if (!on && document.fullscreenElement) {
        document.exitFullscreen();
    } else if (on && !document.fullscreenElement && document.documentElement.requestFullscreen) {
        document.documentElement.requestFullscreen().catch(function() {});
    }
});

// The paste chord is driven by the DOM `paste` event rather than by its
// keydown: the event is where the text actually is, and reading
// navigator.clipboard instead would answer a promise the keystroke cannot
// wait for. The keydown lets ctrl-V through untouched so this fires, and
// this then raises the chord with the mirror already filled in.
EM_JS(void, GpJsInstallClipboard, (), {
    globalThis.__gpuiClip = globalThis.__gpuiClip || "";
    document.addEventListener("paste", function(e) {
        if (!e.clipboardData ||
            !globalThis.__gpui.canvas.contains(document.activeElement)) {
            return;
        }
        globalThis.__gpuiClip = e.clipboardData.getData("text/plain") || "";
        e.preventDefault();
        const imageTypes = ["image/png", "image/jpeg", "image/bmp", "image/tiff"];
        let file = null;
        for (const type of imageTypes) {
            for (const item of e.clipboardData.items) {
                if (item.kind === "file" && item.type === type) {
                    file = item.getAsFile();
                    break;
                }
            }
            if (file) break;
        }
        if (file) {
            file.arrayBuffer().then(function(bytes) {
                globalThis.__gpuiClipImage = new Uint8Array(bytes);
                _gpui_wasm_paste();
            }, function() {
                globalThis.__gpuiClipImage = null;
                _gpui_wasm_paste();
            });
            return;
        }
        globalThis.__gpuiClipImage = null;
        _gpui_wasm_paste();
    });
});

// A file dragged onto the canvas. The browser will not give a filesystem
// path, so the names are what ExternalPaths carries. dragover has to
// preventDefault or the drop never fires. Names are often empty until drop,
// and the drop sends Entered again with them before Submit.
EM_JS(void, GpJsInstallFileDrop, (), {
    const c = globalThis.__gpui.canvas;
    if (!c || c.__gpuiFileDrop) {
        return;
    }
    c.__gpuiFileDrop = 1;
    function hasFiles(dt) {
        const types = dt && dt.types;
        if (!types) {
            return false;
        }
        for (let i = 0; i < types.length; i++) {
            if (types[i] === "Files") {
                return true;
            }
        }
        return false;
    }
    function stash(dt) {
        const names = [];
        const files = dt && dt.files;
        if (files) {
            for (let i = 0; i < files.length; i++) {
                names.push(files[i].name);
            }
        }
        globalThis.__gpuiFileNames = names.join("\n");
    }
    c.addEventListener("dragenter", function(e) {
        if (!hasFiles(e.dataTransfer)) {
            return;
        }
        e.preventDefault();
        stash(e.dataTransfer);
        _gpui_wasm_file_drop(0, e.clientX, e.clientY);
    });
    c.addEventListener("dragover", function(e) {
        if (!hasFiles(e.dataTransfer)) {
            return;
        }
        e.preventDefault();
        e.dataTransfer.dropEffect = "copy";
        _gpui_wasm_file_drop(1, e.clientX, e.clientY);
    });
    c.addEventListener("dragleave", function(e) {
        _gpui_wasm_file_drop(3, e.clientX, e.clientY);
    });
    c.addEventListener("drop", function(e) {
        e.preventDefault();
        stash(e.dataTransfer);
        _gpui_wasm_file_drop(0, e.clientX, e.clientY);
        _gpui_wasm_file_drop(2, e.clientX, e.clientY);
    });
});

EM_JS(int, GpJsFileNamesLen, (), {
    const t = globalThis.__gpuiFileNames;
    if (!t) {
        return 0;
    }
    return new TextEncoder().encode(t).length;
});

EM_JS(void, GpJsFileNamesRead, (char* out, int cap), {
    const t = globalThis.__gpuiFileNames;
    if (!t) {
        return;
    }
    const b = new TextEncoder().encode(t);
    const n = Math.min(b.length, cap);
    HEAPU8.set(b.subarray(0, n), out);
});
// clang-format on

// ─── waking and repainting ────────────────────────────────────────────────

// Called from JavaScript when something the page owns has finished and the
// frame that asked for it was drawn without it: a picture that has decoded,
// or a paste that has arrived. Both are reasons to draw again.
extern "C" EMSCRIPTEN_KEEPALIVE void gpui_wasm_wake(void) {
    if (gWin && gWin->plat) {
        gWin->dirty = true;
    }
}

// Set only while a DOM paste event's chord is dispatched: the mirror is the
// clipboard then and at no other time, so every other synchronous read is
// empty, as Rust's web read_from_clipboard always is, and a Paste from a menu
// falls back to the asynchronous read.
static bool gInPasteEvent = false;

static Point CanvasPoint(float clientX, float clientY);

// phase is FileDropPhase: 0 entered, 1 pending, 2 submit, 3 exited.
// x and y are viewport coordinates; CanvasPoint makes them canvas DIPs.
extern "C" EMSCRIPTEN_KEEPALIVE void gpui_wasm_file_drop(int phase, float x,
                                                         float y) {
    if (!gWin || phase < 0 || phase > 3) {
        return;
    }
    Point p = CanvasPoint(x, y);
    Arena* scratch = ArenaNew();
    Str paths = {};
    if (phase == (int)FileDropPhase::Entered) {
        int n = GpJsFileNamesLen();
        if (n > 0 && n < 1024 * 1024) {
            char* buf = (char*)Alloc(scratch, n + 1);
            if (buf) {
                GpJsFileNamesRead(buf, n);
                buf[n] = 0;
                paths = Str(buf, n);
            }
        }
    }
    PlatformInput in = InputFileDrop((FileDropPhase)phase, p.x, p.y, paths);
    WindowDispatchInput(gWin, &in);
    ArenaDelete(scratch);
}

extern "C" EMSCRIPTEN_KEEPALIVE void gpui_wasm_paste(void) {
    if (!gWin || !gWin->plat) {
        return;
    }
    // ctrl-V everywhere, cmd-V on a Mac keyboard: the keymap binds
    // `cmd-v` on macOS and `ctrl-v` elsewhere, and GPUI_OS_MAC is 0 for a
    // wasm build, so this is the chord the keymap is holding.
    gInPasteEvent = true;
    WindowKeyDown(gWin, KeyV, false, true, false, false);
    gInPasteEvent = false;
}

// The one read ClipboardReadAsync has in flight. A page has one user
// activation at a time, so a second read replaces the first.
static ClipboardReadFn gClipboardReadDone = nullptr;
static void* gClipboardReadData = nullptr;

extern "C" EMSCRIPTEN_KEEPALIVE void gpui_wasm_clipboard_read(void) {
    ClipboardReadFn done = gClipboardReadDone;
    void* data = gClipboardReadData;
    gClipboardReadDone = nullptr;
    gClipboardReadData = nullptr;
    if (!done || !gWin || !gWin->plat) {
        return;
    }
    ClipboardItem item;
    int n = GpJsClipboardAsyncLen();
    if (n > 0) {
        Str text = AllocStrTemp(n);
        if (text.s) {
            GpJsClipboardAsyncRead(text.s, n);
            item.text = text;
        }
    }
    n = GpJsClipboardAsyncImageLen();
    if (n > 0) {
        Str image = AllocStrTemp(n);
        if (image.s) {
            GpJsClipboardAsyncImageRead(image.s, n);
            item.imageBytes = (const uint8_t*)image.s;
            item.imageBytesLen = n;
        }
    }
    done(data, gWin->app, gWin, item);
    gWin->dirty = true;
}

extern "C" EMSCRIPTEN_KEEPALIVE void gpui_wasm_set_theme(int dark) {
    if (gWin && gWin->plat && gWin->plat->open) {
        AppHostSetTheme(gWin->app, dark != 0);
    }
}

void PlatWake(App* app) {
    (void)app;
    // Nothing to do: the animation-frame loop drains the queue every pass, so
    // a worker's completion is picked up on the next frame at the latest.
    // There is no worker either — see sys/executor.h, which runs a spawned
    // job on this queue when no thread can be started.
}

static void Redraw(Window* win) {
    PlatWindow* pw = win->plat;
    if (!pw || pw->cssW <= 0 || pw->cssH <= 0) {
        return;
    }
    win->dirty = false;
    win->paint.dpi = 96;
    WindowDrawFrame(win, (void*)pw, pw->cssW, pw->cssH, (float)pw->cssW,
                    (float)pw->cssH);
}

// ─── keys ─────────────────────────────────────────────────────────────────
//
// A DOM keyCode is a Windows VK code — that is where the numbering came from
// — so the Key* constants in gpui.h need no table at all. `code` is only
// consulted for the two bracket keys, which older engines number differently.

static int KeyFor(const EmscriptenKeyboardEvent* e) {
    int vk = (int)e->keyCode;
    if (vk == 0) {
        vk = (int)e->which;
    }
    if (vk == 0) {
        Str code = Str(e->code);
        if (StrEq(code, StrL("BracketLeft"))) {
            return KeyLeftBracket;
        }
        if (StrEq(code, StrL("BracketRight"))) {
            return KeyRightBracket;
        }
    }
    return vk;
}

// The one codepoint `key` names, or 0 when it names a key rather than a
// character ("Enter", "ArrowLeft", "Shift").
static uint32_t CharOf(const EmscriptenKeyboardEvent* e) {
    Str key = Str(e->key);
    if (!key) {
        return 0;
    }
    uint32_t cp = 0;
    if (Utf8At(key, 0, &cp) != len(key)) {
        // More than one codepoint: a name, not a character.
        return 0;
    }
    return cp;
}

// Browser chords such as reload, the address bar and developer tools stay in
// the browser. Editing chords go to the focused canvas and are consumed there.
static bool EditingChord(int vk) {
    return vk == KeyA || vk == KeyC || vk == KeyX || vk == KeyZ || vk == KeyY;
}

static bool AltGraphText(const EmscriptenKeyboardEvent* e) {
    return e->ctrlKey && e->altKey && CharOf(e) >= 32;
}

static bool BrowserKeepsIt(const EmscriptenKeyboardEvent* e, int vk) {
    if (AltGraphText(e)) {
        return false;
    }
    // Ctrl/Cmd+Shift+C opens the browser's inspector.
    if (e->shiftKey && vk == KeyC && (e->ctrlKey || e->metaKey)) {
        return true;
    }
    if (e->metaKey) {
        return !EditingChord(vk);
    }
    if (e->ctrlKey) {
        // The editing chords the tree binds, and nothing else. V is not one
        // of them: it is let through so the DOM paste event fires.
        return !EditingChord(vk);
    }
    // F1..F12 and the function-key row.
    return vk >= 112 && vk <= 123;
}

static EM_BOOL OnKeyDown(int, const EmscriptenKeyboardEvent* e, void*) {
    Window* win = gWin;
    if (!win || !win->plat || !win->plat->open) {
        return EM_FALSE;
    }
    int vk = KeyFor(e);
    bool keep = BrowserKeepsIt(e, vk);
    if (keep) {
        return EM_FALSE;
    }
    // GPUI_OS_WASM uses the ctrl bindings. macOS browsers send meta for the
    // same editing chords, so translate those before dispatching to the tree.
    bool altGraph = AltGraphText(e);
    bool ctrl = (e->ctrlKey && !altGraph) || (e->metaKey && EditingChord(vk));
    if (vk) {
        // gpui_web events.rs: `is_held: event.repeat()`. A keydown with
        // keyCode 229 ("Process") is one the input method has taken for its
        // composition, which types nothing itself.
        KeyDownFlags flags;
        flags.held = e->repeat != 0;
        flags.imeInProgress =
            e->keyCode == 229 || strcmp(e->key, "Process") == 0;
        WindowKeyDown(win, vk, e->shiftKey != 0, ctrl, e->altKey && !altGraph,
                      false, false, flags);
    }
    // Backspace arrives as WM_CHAR 8 on Windows and the bound InputState
    // edits on that; the DOM only reports the key, so raise it here the way
    // the X11 window does.
    if (vk == KeyBack) {
        WindowChar(win, 8, ctrl, e->altKey != 0);
        return EM_TRUE;
    }
    if (ctrl || e->metaKey || (e->altKey && !altGraph) || vk == KeyReturn ||
        vk == KeyTab || vk == KeyEscape) {
        return EM_TRUE;
    }
    uint32_t cp = CharOf(e);
    if (cp >= 32 && cp != 127) {
        WindowChar(win, cp, false, false);
    }
    return EM_TRUE;
}

static EM_BOOL OnKeyUp(int, const EmscriptenKeyboardEvent* e, void*) {
    Window* win = gWin;
    if (!win || !win->plat || !win->plat->open) {
        return EM_FALSE;
    }
    int vk = KeyFor(e);
    if (BrowserKeepsIt(e, vk)) {
        return EM_FALSE;
    }
    bool altGraph = AltGraphText(e);
    if (vk) {
        WindowKeyUp(
            win, vk, e->shiftKey != 0,
            (e->ctrlKey && !altGraph) || (e->metaKey && EditingChord(vk)),
            e->altKey && !altGraph, false);
    }
    return EM_TRUE;
}

// ─── the mouse ────────────────────────────────────────────────────────────
//
// DOM client coordinates belong to the viewport; GPUI's belong to the canvas.
static Point CanvasPoint(float clientX, float clientY) {
    float left = 0, top = 0;
    GpJsCanvasOrigin(&left, &top);
    return {clientX - left, clientY - top};
}

static Modifiers ModsOf(const EmscriptenMouseEvent* e) {
    Modifiers m;
    m.control = e->ctrlKey != 0;
    m.alt = e->altKey != 0;
    m.shift = e->shiftKey != 0;
    m.platform = e->metaKey != 0;
    return m;
}

static bool ButtonOf(unsigned short b, MouseButton* out) {
    switch (b) {
        case 0:
            *out = MouseButton::Left;
            return true;
        case 1:
            *out = MouseButton::Middle;
            return true;
        case 2:
            *out = MouseButton::Right;
            return true;
        case 3:
            *out = MouseButton::NavigateBack;
            return true;
        case 4:
            *out = MouseButton::NavigateForward;
            return true;
        default:
            return false;
    }
}

// Rust's Option<MouseButton> on a move: the first button held in the mask.
static bool HeldButton(unsigned short buttons, MouseButton* out) {
    if (buttons & 1) {
        *out = MouseButton::Left;
        return true;
    }
    if (buttons & 4) {
        *out = MouseButton::Middle;
        return true;
    }
    if (buttons & 2) {
        *out = MouseButton::Right;
        return true;
    }
    return false;
}

static EM_BOOL OnMouseDown(int, const EmscriptenMouseEvent* e, void*) {
    Window* win = gWin;
    if (!win || !win->plat || !win->plat->open) {
        return EM_FALSE;
    }
    Point p = CanvasPoint((float)e->clientX, (float)e->clientY);
    float x = p.x;
    float y = p.y;
    MouseButton button = MouseButton::Left;
    if (!ButtonOf(e->button, &button)) {
        return EM_FALSE;
    }
    Modifiers mods = ModsOf(e);
    // Before the chrome, because the chrome needs the answer: the caption
    // zooms on the second click.
    int clicks = WindowClickCount(win, x, y, button);
    if (button == MouseButton::Left) {
        int chrome = WindowChromeHit(win, x, y);
        if (chrome == ClickWinMin) {
            AppMinimize(win);
            return EM_TRUE;
        }
        if (chrome == ClickWinMax) {
            AppToggleMaximize(win);
            return EM_TRUE;
        }
        if (chrome == ClickWinClose) {
            AppClose(win);
            return EM_TRUE;
        }
        if (chrome == ClickWinCaption) {
            if (clicks == 2) {
                AppToggleMaximize(win);
            }
            // A single press on the caption would start a window drag on a
            // desktop. A tab cannot move itself, so it does nothing.
            return EM_TRUE;
        }
    }
    PlatformInput in = InputMouseDown(button, x, y, mods, clicks, false);
    WindowDispatchInput(win, &in);
    return EM_TRUE;
}

static EM_BOOL OnMouseUp(int, const EmscriptenMouseEvent* e, void*) {
    Window* win = gWin;
    if (!win || !win->plat || !win->plat->open) {
        return EM_FALSE;
    }
    MouseButton button = MouseButton::Left;
    if (!ButtonOf(e->button, &button)) {
        return EM_FALSE;
    }
    Point p = CanvasPoint((float)e->clientX, (float)e->clientY);
    PlatformInput in =
        InputMouseUp(button, p.x, p.y, ModsOf(e), WindowCurrentClickCount(win));
    WindowDispatchInput(win, &in);
    return EM_TRUE;
}

// A move or a leave: where the pointer is on the canvas and which button,
// if any, is held, made into the PlatformInput `make` builds.
static EM_BOOL DispatchPointer(const EmscriptenMouseEvent* e,
                               PlatformInput (*make)(float, float, bool,
                                                     MouseButton, Modifiers)) {
    Window* win = gWin;
    if (!win || !win->plat || !win->plat->open) {
        return EM_FALSE;
    }
    MouseButton held = MouseButton::Left;
    bool any = HeldButton(e->buttons, &held);
    Point p = CanvasPoint((float)e->clientX, (float)e->clientY);
    PlatformInput in = make(p.x, p.y, any, held, ModsOf(e));
    WindowDispatchInput(win, &in);
    return EM_TRUE;
}

static EM_BOOL OnMouseMove(int, const EmscriptenMouseEvent* e, void*) {
    return DispatchPointer(e, InputMouseMove);
}

static EM_BOOL OnMouseLeave(int, const EmscriptenMouseEvent* e, void*) {
    return DispatchPointer(e, InputMouseExited);
}

static EM_BOOL OnWheel(int, const EmscriptenWheelEvent* e, void*) {
    Window* win = gWin;
    if (!win || !win->plat || !win->plat->open) {
        return EM_FALSE;
    }
    // A DOM wheel delta grows downwards and rightwards; GPUI's grows the way
    // the content moves, so both are negated. A line-mode delta gets the same
    // notch that the Windows and X11 windows use; a pixel-mode one
    // is already in the units this tree draws in.
    float scale = 1.f;
    if (e->deltaMode == DOM_DELTA_LINE) {
        scale = WheelNotchPixels(win->app);
    } else if (e->deltaMode == DOM_DELTA_PAGE) {
        scale = (float)win->plat->cssH;
    }
    Point p = CanvasPoint((float)e->mouse.clientX, (float)e->mouse.clientY);
    PlatformInput in = InputScrollWheel(
        p.x, p.y, -(float)e->deltaX * scale, -(float)e->deltaY * scale,
        e->deltaMode == DOM_DELTA_PIXEL, ModsOf(&e->mouse), TouchPhase::Moved);
    WindowDispatchInput(win, &in);
    return EM_TRUE;
}

static EM_BOOL OnResize(int, const EmscriptenUiEvent*, void*) {
    Window* win = gWin;
    if (!win || !win->plat) {
        return EM_FALSE;
    }
    int w = 0, h = 0;
    GpJsViewport(&w, &h);
    if (w != win->plat->cssW || h != win->plat->cssH) {
        win->plat->cssW = w;
        win->plat->cssH = h;
        win->dirty = true;
    }
    return EM_TRUE;
}

extern "C" EMSCRIPTEN_KEEPALIVE void gpui_wasm_resize(void) {
    OnResize(0, nullptr, nullptr);
}

static void DetachBrowserAccessibility();

// ─── window commands ──────────────────────────────────────────────────────

static void DestroyPlatWindow(Window* win) {
    PlatWindow* pw = win ? win->plat : nullptr;
    if (!pw) {
        return;
    }
    pw->open = false;
    DetachBrowserAccessibility();
    // Clears win->plat and stops the window; the loop then cancels itself.
    // WindowClosed still reaches win->plat (PlatSetTimer), so free it after.
    WindowClosed(win);
    delete pw;
    if (gWin == win) {
        gWin = nullptr;
    }
}

void AppQuit(Window* win) {
    if (win && win->plat) {
        DestroyPlatWindow(win);
    }
}

bool WindowClientDecorated(Window* win) {
    // A tab has no frame at all, so what the page draws is all there is.
    return win && (win->opts.clientTitleBar || win->opts.borderless);
}

// A tab cannot raise itself either — only the browser decides which one is
// in front, and window.focus() is ignored for anything but a popup a script
// opened.
EM_JS(double, GpJsDevicePixelRatio, (), {
    const dpr = globalThis.devicePixelRatio;
    return typeof dpr == "number" && dpr > 0 ? dpr : 1;
});

float WindowScaleFactor(Window*) {
    return (float)GpJsDevicePixelRatio();
}

void AppActivate(Window* win) {
    (void)win;
}

// A tab cannot iconify itself. GPUI's minimize has no meaning here and the
// title bar's control is left drawing nothing.
void AppMinimize(Window* win) {
    (void)win;
}

void AppToggleMaximize(Window* win) {
    if (!win || !win->plat) {
        return;
    }
    bool fullScreen = !GpJsFullscreen();
    GpJsSetFullscreen(fullScreen);
    win->maximized = fullScreen;
    win->dirty = true;
}

void WindowSetFullScreen(Window* win, bool fullScreen) {
    if (!win || !win->plat || (GpJsFullscreen() != 0) == fullScreen) {
        return;
    }
    GpJsSetFullscreen(fullScreen);
    win->maximized = fullScreen;
    win->dirty = true;
}

// A tab is as solid as the browser draws it and takes the pointer the browser
// gives it.
void AppWindowSetOpacity(Window* win, int percent) {
    (void)win;
    (void)percent;
}

void AppWindowSetClickThrough(Window* win, bool on) {
    (void)win;
    (void)on;
}

bool PlatWindowCanBeTransparent() {
    return false;
}

// The window is the tab, and the tab belongs to the browser.
void AppDrag(Window* win) {
    (void)win;
}

void WindowResize(Window* win, float w, float h) {
    if (!win || !win->plat || w <= 0 || h <= 0) {
        return;
    }
    win->plat->cssW = (int)w;
    win->plat->cssH = (int)h;
    GpJsResizeCanvas((int)w, (int)h);
}

void AppHide(App*) {}

void AppUnhide(App*) {}
void AppSetTitle(Window* win, Str title) {
    (void)win;
    if (title.s) {
        GpJsSetTitle(title.s, len(title));
    }
}

void PlatSetTimer(Window* win, int ms) {
    if (!win || !win->plat) {
        return;
    }
    win->plat->nextTick = ms > 0 ? TimeNow() + ms / 1000.0 : 0;
}

static void CursorImageFreeJs(void* plat) {
    GpJsCursorImageFree((int)(intptr_t)plat);
}

void PlatSetCursor(Window* win, CursorKind kind) {
    CursorImage* img = win && !win->cursorHidden ? win->cursorImage : nullptr;
    if (img) {
        static int nextId = 1;
        if (!img->plat) {
            img->plat = (void*)(intptr_t)nextId++;
            img->platFree = CursorImageFreeJs;
        }
        GpJsSetCursorImage((int)(intptr_t)img->plat, img->rgba, img->w, img->h,
                           img->hotX, img->hotY, (int)kind);
        return;
    }
    GpJsSetCursor(win && win->cursorHidden ? (int)CursorKind::Count
                                           : (int)kind);
}

// The browser holds the pointer for a press on its own — a mousemove and a
// mouseup outside the canvas still reach a listener on the document, which is
// where the two are registered — so there is nothing to take or give back.
void PlatSetMouseCapture(Window* win, bool capture) {
    (void)win;
    (void)capture;
}

// No setting to read: 500 ms is what every engine uses for dblclick.
int PlatDoubleClickMs() {
    return 500;
}

// A tab is not told what its panel runs at, so the headline stays uncapped.
uint64_t PlatWindowDisplay(Window*) {
    return 0;
}

double PlatDisplayRefreshPeriod(uint64_t) {
    return 0;
}

void* PlatWindowHandle(Window*) {
    // A tab has no window handle; whatever would want one draws into the
    // same canvas everything else does.
    return nullptr;
}

void PlatInstallAccessibilityHitTest(Window* win) {
    (void)win;
}

EM_JS(void, GpJsAnnounceStatus, (int assertive, const char* bytes, int size), {
    const text = UTF8ToString(bytes, size);
    const id = assertive ? "gpui-assertive-status" : "gpui-polite-status";
    let region = document.getElementById(id);
    if (!region) {
        region = document.createElement("div");
        region.id = id;
        region.setAttribute("aria-live", assertive ? "assertive" : "polite");
        region.style.cssText =
            "position:absolute;width:1px;height:1px;overflow:hidden;" +
            "clip-path:inset(50%)";
        document.body.appendChild(region);
    }
    requestAnimationFrame(function() {
        const message = document.createElement("div");
        message.textContent = text;
        region.appendChild(message);
        setTimeout(function() { message.remove(); }, 5000);
    });
});

extern "C" EMSCRIPTEN_KEEPALIVE void gpui_wasm_accessibility_active(
    int active) {
    if (gWin && gWin->plat && gWin->plat->open) {
        WindowSetActive(gWin, active != 0);
    }
}

extern "C" EMSCRIPTEN_KEEPALIVE void gpui_wasm_accessibility_action(uint32_t id,
                                                                    int focus) {
    if (gWin && gWin->plat && gWin->plat->open) {
        WindowAccessibilityPerform(
            gWin, id,
            focus ? AccessibilityAction::Focus : AccessibilityAction::Default);
    }
}

extern "C" EMSCRIPTEN_KEEPALIVE void gpui_wasm_accessibility_set_value(
    uint32_t id, char* value, int size) {
    if (gWin && gWin->plat && gWin->plat->open) {
        WindowAccessibilityPerform(gWin, id, AccessibilityAction::SetValue,
                                   Str(value, size));
    }
    free(value);
}

extern "C" EMSCRIPTEN_KEEPALIVE float gpui_wasm_accessibility_set_number(
    uint32_t id, float value) {
    float applied = NAN;
    if (gWin && gWin->plat && gWin->plat->open) {
        WindowAccessibilitySetNumericValue(gWin, id, value, &applied);
    }
    return applied;
}

// A textarea exposes CRLF as one LF, and supplementary characters as two
// UTF-16 units. The portable selection still uses document byte offsets.
static int BrowserTextChar(Str text, int offset, int* units) {
    if (text.s[offset] == '\r' && offset + 1 < len(text) &&
        text.s[offset + 1] == '\n') {
        *units = 1;
        return 2;
    }
    uint32_t code;
    int bytes = Utf8At(text, offset, &code);
    *units = code >= 0x10000 ? 2 : 1;
    return bytes;
}

static int BrowserTextUnits(Str text, int stop) {
    int units = 0;
    for (int at = 0; at < stop;) {
        int width;
        at += BrowserTextChar(text, at, &width);
        units += width;
    }
    return units;
}

static int BrowserTextByte(Str text, int stop, bool trailing) {
    int at = 0;
    for (int units = 0; at < len(text) && units < stop;) {
        int width;
        int bytes = BrowserTextChar(text, at, &width);
        units += width;
        if (units > stop && !trailing) break;
        at += bytes;
    }
    return at;
}

extern "C" EMSCRIPTEN_KEEPALIVE void gpui_wasm_accessibility_select_text(
    uint32_t id, int start, int end, int reversed, uint32_t revisionLow,
    uint32_t revisionHigh) {
    Window* win = gWin;
    if (!win || !win->plat || !win->plat->open || start < 0 || end < start)
        return;
    const AccessibilityNode* node = WindowAccessibilityNode(win, id);
    if (!node || !node->input) return;
    Str text = WindowAccessibilityTextValue(*node);
    if (!text.s) return;
    // The requested DOM range may snap back to the current GPUI range.
    // Publish the canonical selection even when the tree hash would match.
    win->accessibilityHash = 0;
    uint64_t revision = ((uint64_t)revisionHigh << 32) | revisionLow;
    if (revision != node->input->docVersion) {
        AppInvalidate(win);
        return;
    }
    int lo = BrowserTextByte(text, start, false);
    int hi = start == end ? lo : BrowserTextByte(text, end, true);
    WindowAccessibilitySetTextSelection(win, *node, {lo, hi}, reversed != 0);
}

// clang-format off

// Canvas fallback content is focusable and exposed to assistive technology
// even while the canvas paints. Keyboard events on it bubble to the canvas.
EM_JS(void, GpJsAccessibilityAttach, (), {
    const g = globalThis.__gpui;
    const canvas = g.canvas;
    const root = document.createElement("div");
    const abort = new AbortController();
    const state = {root, abort, nodes: new Map(), focus: 0, syncing: false};
    g.accessibility = state;
    canvas.appendChild(root);
    const listen = function(name, fn) {
        canvas.addEventListener(name, fn, {signal: abort.signal});
    };
    const inside = target => target instanceof Node && canvas.contains(target);
    listen("focusin", function(e) {
        if (state.syncing) return;
        if (!inside(e.relatedTarget)) _gpui_wasm_accessibility_active(1);
        const node = e.target.gpuiAccessible;
        if (node && node.canFocus) {
            _gpui_wasm_accessibility_action(node.id, 1);
        } else if (e.target === canvas && state.focus) {
            queueMicrotask(function() {
                const target = state.nodes.get(state.focus);
                if (target && document.activeElement === canvas) {
                    state.syncing = true;
                    target.focus({preventScroll: true});
                    state.syncing = false;
                }
            });
        }
    });
    listen("focusout", function(e) {
        if (!state.syncing && !inside(e.relatedTarget)) {
            _gpui_wasm_accessibility_active(0);
        }
    });
    listen("click", function(e) {
        const node = e.target.gpuiAccessible;
        if (node && node.canClick) {
            _gpui_wasm_accessibility_action(node.id, 0);
        }
    });
    const setNumber = function(el, node) {
        if (state.syncing || el.valueAsNumber === node.projectedNumber) return;
        const applied = el.disabled ? NaN :
            _gpui_wasm_accessibility_set_number(node.id, el.valueAsNumber);
        if (el.gpuiAccessible !== node) return;
        if (Number.isFinite(applied)) node.number = applied;
        el.valueAsNumber = node.number;
        node.projectedNumber = el.valueAsNumber;
    };
    listen("input", function(e) {
        const node = e.target.gpuiAccessible;
        if (node?.range) {
            setNumber(e.target, node);
            return;
        }
        if (!node || !node.canEdit) return;
        const size = lengthBytesUTF8(e.target.value);
        const ptr = _malloc(size + 1);
        if (!ptr) return;
        stringToUTF8(e.target.value, ptr, size + 1);
        _gpui_wasm_accessibility_set_value(node.id, ptr, size);
    });
    listen("change", function(e) {
        const node = e.target.gpuiAccessible;
        if (node?.range) setNumber(e.target, node);
    });
    const selectText = function(e) {
        const el = e.target;
        const node = el.gpuiAccessible;
        if (state.syncing || !node?.selection || node.selectionText !== el.value) return;
        const start = el.selectionStart, end = el.selectionEnd;
        const reversed = start !== end && el.selectionDirection === "backward";
        if (start === node.selection[0] && end === node.selection[1] &&
            reversed === node.selection[2]) return;
        node.selection = [start, end, reversed];
        _gpui_wasm_accessibility_select_text(node.id, start, end, reversed ? 1 : 0,
                                            node.selectionRevisionLow, node.selectionRevisionHigh);
    };
    listen("select", selectText);
    listen("selectionchange", selectText);
});

EM_JS(void, GpJsAccessibilityDetach, (), {
    const g = globalThis.__gpui;
    const state = g.accessibility;
    if (!state) return;
    state.abort.abort();
    state.root.remove();
    g.accessibility = null;
});

EM_JS(void, GpJsAccessibilityBegin, (), {
    const g = globalThis.__gpui;
    const state = g.accessibility;
    if (!state) return;
    state.inside = g.canvas.contains(document.activeElement);
    state.syncing = true;
    state.seen = new Set();
    state.last = new Map();
});

EM_JS(void, GpJsAccessibilityNode,
      (uint32_t id, uint32_t parent, const char* role, int field, int flags,
       const char* label, int labelLen, const char* description, int descLen,
       const char* value, int valueLen, const char* placeholder, int placeholderLen,
       int selected, int expanded, int checked, int orient, int level), {
    const state = globalThis.__gpui.accessibility;
    if (!state) return;
    id = id >>> 0;
    parent = parent >>> 0;
    const tag = field === 2 ? "textarea" : field ? "input" : "div";
    let el = state.nodes.get(id);
    if (!el || el.localName !== tag) {
        if (el) el.remove();
        el = document.createElement(tag);
        state.nodes.set(id, el);
    }
    if (tag === "input") {
        const type = field === 3 ? "password" : field === 4 ? "search" :
                     field === 5 ? "range" : "text";
        if (el.type !== type) el.type = type;
    }
    const attr = function(name, text) {
        if (text === null) {
            if (el.hasAttribute(name)) el.removeAttribute(name);
        } else if (el.getAttribute(name) !== text) el.setAttribute(name, text);
    };
    const read = (ptr, size) => ptr ? UTF8ToString(ptr, size) : null;
    const native = tag !== "div";
    const semanticRole = role ? UTF8ToString(role) : null;
    const canEdit = !!(flags & 4);
    el.gpuiAccessible = {id, canClick: !!(flags & 1),
                         canFocus: !!(flags & 2), canEdit, range: field === 5};
    // GPUI handles Tab within its focus scope. The DOM nodes also accept
    // direct focus by assistive tools and the active descendant of a widget.
    attr("tabindex", native || (flags & 3) || state.focus === id ? "-1" : null);
    attr("role", native && semanticRole !== "combobox" &&
                 semanticRole !== "spinbutton" ? null : semanticRole);
    attr("aria-description", read(description, descLen));
    attr("aria-disabled", flags & 8 ? "true" : null);
    attr("aria-selected", selected === -1 ? null : String(!!selected));
    attr("aria-expanded", expanded === -1 ? null : String(!!expanded));
    const toggled = checked === 0 ? null :
                    checked === 3 ? "mixed" : String(checked === 2);
    const pressed = semanticRole === "button";
    attr("aria-checked", pressed ? null : toggled);
    attr("aria-pressed", pressed ? toggled : null);
    attr("aria-orientation", orient === 1 ? "horizontal" :
                             orient === 2 ? "vertical" : null);
    attr("aria-level", level ? String(level) : null);
    if (field === 5) {
        el.disabled = !!(flags & 8);
    } else if (native) {
        el.disabled = false;
        el.readOnly = !canEdit;
        const text = read(value, valueLen) ?? "";
        if (el.value !== text) el.value = text;
        if (field !== 3 && value) {
            el.gpuiAccessible.selectionText = el.value;
        }
        attr("placeholder", read(placeholder, placeholderLen));
    }
    if (flags & 16) {
        attr("aria-label", null);
        const text = read(label, labelLen) ?? read(value, valueLen) ?? "";
        if (!el.gpuiText) {
            el.gpuiText = document.createTextNode(text);
            el.prepend(el.gpuiText);
        } else if (el.gpuiText.data !== text) el.gpuiText.data = text;
    } else {
        if (el.gpuiText) {
            el.gpuiText.remove();
            el.gpuiText = null;
        }
        attr("aria-label", read(label, labelLen));
    }
    const owner = state.nodes.get(parent) || state.root;
    const previous = state.last.get(parent) || owner.gpuiText;
    const next = previous ? previous.nextSibling : owner.firstChild;
    if (next !== el && owner.localName !== "input" &&
                       owner.localName !== "textarea") owner.insertBefore(el, next);
    state.last.set(parent, el);
    state.seen.add(id);
});

EM_JS(void, GpJsAccessibilityTextSelection,
      (uint32_t id, int start, int end, int reversed, int length,
       uint32_t revisionLow, uint32_t revisionHigh), {
    const el = globalThis.__gpui.accessibility?.nodes.get(id >>> 0);
    const node = el?.gpuiAccessible;
    if (!node || node.selectionText === undefined || el.value.length !== length) return;
    const direction = reversed ? "backward" : "forward";
    const backwards = () => el.selectionStart !== el.selectionEnd &&
                           el.selectionDirection === "backward";
    if (el.selectionStart !== start || el.selectionEnd !== end ||
        backwards() !== !!reversed) {
        el.setSelectionRange(start, end, direction);
    }
    // Applying the range can queue a DOM selection event after this frame.
    node.selection = [el.selectionStart, el.selectionEnd, backwards()];
    node.selectionRevisionLow = revisionLow;
    node.selectionRevisionHigh = revisionHigh;
});

EM_JS(void, GpJsAccessibilityNumeric,
      (uint32_t id, int flags, float value, float min, float max, float step,
       int position, int size, int rows, int columns, int row, int column), {
    const el = globalThis.__gpui.accessibility?.nodes.get(id >>> 0);
    if (!el) return;
    const attr = function(name, enabled, val) {
        if (!enabled) {
            if (el.hasAttribute(name)) el.removeAttribute(name);
        } else if (el.getAttribute(name) !== String(val)) {
            el.setAttribute(name, String(val));
        }
    };
    const node = el.gpuiAccessible;
    if (node.range) {
        attr("min", true, min);
        attr("max", true, max);
        const ticks = Math.round((value - min) / step);
        const stepFits = step > 0 && Number.isFinite(ticks) &&
                         Math.fround(min + ticks * step) === value;
        attr("step", true, stepFits ? step : "any");
        el.valueAsNumber = value;
        node.number = value;
        node.projectedNumber = el.valueAsNumber;
    } else {
        attr("min", false, 0);
        attr("max", false, 0);
        attr("step", false, 0);
    }
    attr("aria-valuenow", !node.range && (flags & 1), value);
    attr("aria-valuemin", !node.range && (flags & 2), min);
    attr("aria-valuemax", !node.range && (flags & 4), max);
    attr("aria-posinset", flags & 8, position);
    attr("aria-setsize", flags & 16, size);
    attr("aria-rowcount", flags & 32, rows);
    attr("aria-colcount", flags & 64, columns);
    attr("aria-rowindex", flags & 128, row);
    attr("aria-colindex", flags & 256, column);
});

EM_JS(void, GpJsAccessibilityFocus, (uint32_t id, int finish), {
    const g = globalThis.__gpui;
    const state = g.accessibility;
    if (!state) return;
    if (finish) {
        for (const [key, el] of state.nodes) {
            if (!state.seen.has(key)) {
                el.remove();
                state.nodes.delete(key);
            }
        }
        state.seen = state.last = null;
    }
    const inside = finish ? state.inside : g.canvas.contains(document.activeElement);
    state.focus = id >>> 0;
    const target = state.nodes.get(state.focus) || g.canvas;
    // Keep DOM focus on the matching fallback element. Never take focus
    // from an embedding control elsewhere on the page.
    if (inside && target !== document.activeElement && target.isConnected) {
        if (target !== g.canvas && !target.hasAttribute("tabindex")) {
            target.tabIndex = -1;
        }
        state.syncing = true;
        target.focus({preventScroll: true});
    }
    state.syncing = false;
});

// clang-format on

static void DetachBrowserAccessibility() {
    GpJsAccessibilityDetach();
}

static const char* BrowserAccessibilityRole(AccessibilityRole role) {
    using Role = AccessibilityRole;
    switch (role) {
        case Role::Alert:
            return "alert";
        case Role::AlertDialog:
            return "alertdialog";
        case Role::Application:
            return "application";
        case Role::Article:
            return "article";
        case Role::Button:
        case Role::DefaultButton:
        case Role::DisclosureTriangle:
            return "button";
        case Role::Cell:
            return "cell";
        case Role::CheckBox:
            return "checkbox";
        case Role::ColumnHeader:
            return "columnheader";
        case Role::ComboBox:
        case Role::EditableComboBox:
            return "combobox";
        case Role::Dialog:
            return "dialog";
        case Role::Document:
            return "document";
        case Role::Figure:
            return "figure";
        case Role::Form:
            return "form";
        case Role::Grid:
            return "grid";
        case Role::GridCell:
            return "gridcell";
        case Role::Heading:
            return "heading";
        case Role::Image:
            return "img";
        case Role::Link:
            return "link";
        case Role::List:
            return "list";
        case Role::ListBox:
        case Role::MenuListPopup:
            return "listbox";
        case Role::ListBoxOption:
        case Role::MenuListOption:
            return "option";
        case Role::ListItem:
            return "listitem";
        case Role::Log:
            return "log";
        case Role::Main:
            return "main";
        case Role::Menu:
            return "menu";
        case Role::MenuBar:
            return "menubar";
        case Role::MenuItem:
            return "menuitem";
        case Role::MenuItemCheckBox:
            return "menuitemcheckbox";
        case Role::MenuItemRadio:
            return "menuitemradio";
        case Role::Meter:
            return "meter";
        case Role::Navigation:
            return "navigation";
        case Role::ProgressIndicator:
            return "progressbar";
        case Role::RadioButton:
            return "radio";
        case Role::RadioGroup:
            return "radiogroup";
        case Role::Region:
            return "region";
        case Role::Row:
            return "row";
        case Role::RowGroup:
            return "rowgroup";
        case Role::RowHeader:
            return "rowheader";
        case Role::ScrollBar:
            return "scrollbar";
        case Role::Search:
            return "search";
        case Role::Slider:
            return "slider";
        case Role::SpinButton:
            return "spinbutton";
        case Role::Splitter:
            return "separator";
        case Role::Switch:
            return "switch";
        case Role::Tab:
            return "tab";
        case Role::TabList:
            return "tablist";
        case Role::TabPanel:
            return "tabpanel";
        case Role::Table:
            return "table";
        case Role::Toolbar:
            return "toolbar";
        case Role::Tooltip:
            return "tooltip";
        case Role::Tree:
            return "tree";
        case Role::TreeGrid:
            return "treegrid";
        case Role::TreeItem:
            return "treeitem";
        case Role::Label:
        case Role::Paragraph:
        case Role::TextRun:
        case Role::Status:
            return nullptr;
        default:
            return "group";
    }
}

static uint32_t BrowserAccessibilityFocus(const Window* win) {
    int index = WindowAccessibilityFocusIndex(win);
    return index >= 0 ? win->accessibility[index].id : 0;
}

void PlatAccessibilityTreeChanged(Window* win) {
    if (!win || !win->plat) return;
    GpJsAccessibilityBegin();
    for (int i = 0; i < len(win->accessibility); i++) {
        const auto& node = win->accessibility[i];
        const AccessibilityInfo& info = node.info;
        using Role = AccessibilityRole;
        int field = 0;
        if (node.input && AccessibilityRoleTakesText(info.role)) {
            field = InputIsMultiLine(node.input) ? 2 : 1;
            if (info.role == Role::SearchInput) field = 4;
            if (info.role == Role::PasswordInput || node.input->masked)
                field = 3;
        }
        if (node.slider && info.role == Role::Slider && info.hasNumericValue &&
            info.hasMinNumericValue && info.hasMaxNumericValue &&
            isfinite(info.minNumericValue) && isfinite(info.maxNumericValue) &&
            info.numericValue >= info.minNumericValue &&
            info.numericValue <= info.maxNumericValue) {
            field = 5;
        }
        Str label = info.PlatformName();
        Str value = node.input && field ? WindowAccessibilityTextValue(node)
                                        : info.value;
        bool text = info.role == Role::Label || info.role == Role::TextRun ||
                    info.role == Role::Paragraph || info.role == Role::Status;
        bool editable = (node.actions & AccessibilityActionSetValue) &&
                        !node.textExcerpt.s && field != 3;
        int flags = (node.actions & AccessibilityActionDefault ? 1 : 0) |
                    (node.actions & AccessibilityActionFocus ? 2 : 0) |
                    (editable ? 4 : 0) | (info.disabled ? 8 : 0) |
                    (text ? 16 : 0);
        uint32_t parent =
            node.parent >= 0 ? win->accessibility[node.parent].id : 0;
        GpJsAccessibilityNode(
            node.id, parent, BrowserAccessibilityRole(info.role), field, flags,
            label.s, len(label), info.description.s, len(info.description),
            value.s, len(value), info.placeholder.s, len(info.placeholder),
            info.hasSelected ? (int)info.selected : -1,
            info.hasExpanded ? (int)info.expanded : -1, (int)info.toggled,
            (int)info.orientation, info.hasLevel ? info.level : 0);
        Selection selection;
        if (node.input && value.s &&
            WindowAccessibilityTextSelection(node, &selection)) {
            bool backwards = selection.start < selection.end &&
                             WindowAccessibilityTextCaret(node) == selection
                                                                       .start;
            GpJsAccessibilityTextSelection(
                node.id, BrowserTextUnits(value, selection.start),
                BrowserTextUnits(value, selection.end), backwards,
                BrowserTextUnits(value, len(value)),
                (uint32_t)node.input->docVersion,
                (uint32_t)(node.input->docVersion >> 32));
        }
        int numeric =
            (info.hasNumericValue ? 1 : 0) | (info.hasMinNumericValue ? 2 : 0) |
            (info.hasMaxNumericValue ? 4 : 0) |
            (info.hasPositionInSet ? 8 : 0) | (info.hasSizeOfSet ? 16 : 0) |
            (info.hasRowCount ? 32 : 0) | (info.hasColumnCount ? 64 : 0) |
            (info.hasRowIndex ? 128 : 0) | (info.hasColumnIndex ? 256 : 0);
        int adjust = info.zeroBasedGridIndices ? 1 : 0;
        GpJsAccessibilityNumeric(
            node.id, numeric, info.numericValue, info.minNumericValue,
            info.maxNumericValue,
            info.hasNumericValueStep ? info.numericValueStep : 0,
            info.positionInSet, info.sizeOfSet, info.rowCount, info.columnCount,
            info.rowIndex + adjust, info.columnIndex + adjust);
        if (node.liveChanged) {
            Str text = node.info.label;
            GpJsAnnounceStatus(node.info.live == AccessibilityLive::Assertive,
                               text.s, len(text));
        }
    }
    GpJsAccessibilityFocus(BrowserAccessibilityFocus(win), 1);
}

void PlatAccessibilityFocusChanged(Window* win, int) {
    if (win && win->plat) {
        GpJsAccessibilityFocus(BrowserAccessibilityFocus(win), 0);
    }
}

bool PlatAccessibilityWanted(Window* win) {
    return win && win->plat;
}

bool PlatReduceMotion() {
    return GpJsReduceMotion() != 0;
}

void OpenUrl(Str url) {
    if (url.s && len(url) > 0 && !OpenExternalHooked(url, false)) {
        GpJsOpenUrl(url.s, len(url));
    }
}

void OpenPath(Str) {}

// cx.prompt_for_paths. A page cannot open a file picker of its own and read
// what it chose without a user gesture and a callback, and nothing here has
// asked for one, so this says so rather than pretending.
TempStr PromptForPathTemp(Window* win, const PathPrompt& opts) {
    (void)win;
    if (opts.filters.chosen) {
        *opts.filters.chosen = -1;
    }
    return {};
}

// cx.prompt_for_new_path: a page has no save dialog that answers a path.
TempStr PromptForNewPathTemp(Window* win, const NewPathPrompt& opts) {
    (void)win;
    if (opts.filters.chosen) {
        *opts.filters.chosen = -1;
    }
    return {};
}

void PlatClipboardSetText(Window* win, Str text) {
    (void)win;
    GpJsClipboardWrite(text.s, len(text));
}

// TODO: the web's prefers-color-scheme, Linux's XDG portal color-scheme
WindowAppearance PlatWindowAppearance() {
    return WindowAppearance::Light;
}

void PlatWatchWindowAppearance() {}

bool PlatClipboardSetImage(Window* win, const uint8_t* png, int pngLen) {
    (void)win;
    (void)png;
    (void)pngLen;
    return false;
}

bool PlatClipboardSetPaths(Window* win, Str paths, bool cut) {
    (void)win, (void)paths, (void)cut;
    return false;
}

bool PlatClipboardHasPaths(Window* win) {
    (void)win;
    return false;
}

void PlatClipboardClear(Window* win) {
    (void)win;
}

Str PlatClipboardGetText(Arena* a, Window* win) {
    (void)win;
    if (!gInPasteEvent) {
        return {};
    }
    int n = GpJsClipboardLen();
    if (n <= 0) {
        return {};
    }
    Str tmp = AllocStrTemp(n);
    if (!tmp.s) {
        return {};
    }
    GpJsClipboardRead(tmp.s, n);
    return StrDup(a, tmp);
}

ClipboardItem PlatClipboardGetItem(Arena* a, Window* win) {
    ClipboardItem out;
    out.text = PlatClipboardGetText(a, win);
    if (!gInPasteEvent) {
        return out;
    }
    int n = GpJsClipboardImageLen();
    if (n <= 0) {
        return out;
    }
    Str image = AllocStrTemp(n);
    if (!image.s) {
        return out;
    }
    GpJsClipboardImageRead(image.s, n);
    out.imageBytes = (const uint8_t*)StrDup(a, image).s;
    out.imageBytesLen = n;
    return out;
}

bool ClipboardReadAsync(Window* win, ClipboardReadFn done, void* data) {
    (void)win;
    ClipboardItem simulated;
    if (!done || TestPlatformClipboardRead(GetTempArena(), &simulated)) {
        return false;
    }
    gClipboardReadDone = done;
    gClipboardReadData = data;
    GpJsClipboardReadAsync();
    return true;
}

// ─── app lifecycle ────────────────────────────────────────────────────────

static void UpdateImePosition(Window* win) {
    (void)win;
}

bool PlatInit(App* app) {
    (void)app;
    PlatInstallImePositionUpdate(UpdateImePosition);
    return true;
}

void PlatShutdown(App* app) {
    (void)app;
    if (gClipboard.s) {
        StrFree(gClipboard);
        gClipboard = {};
    }
}

Window* WindowOpen(App* app, Str title, int dipW, int dipH, WinOpts opts) {
    (void)dipW;
    (void)dipH;
    if (gWin) {
        logf("gpui/wasm: a tab has one canvas, so it has one window");
        return nullptr;
    }
    Window* win = WindowAlloc(app, opts);
    if (!win) {
        return nullptr;
    }
    auto* pw = new PlatWindow();
    win->plat = pw;
    gWin = win;

    // The requested desktop size is ignored. The host page owns the canvas
    // box and may resize it independently of the viewport.
    int w = 0, h = 0;
    GpJsAttach(&w, &h);
    pw->cssW = w;
    pw->cssH = h;

    AppSetTitle(win, title);
    GpJsInstallClipboard();
    GpJsInstallFileDrop();
    GpJsAccessibilityAttach();

    const char* canvas = kCanvasSel;
    // Press and wheel on the canvas; move and release on the document, so a
    // drag that leaves the canvas still delivers its moves and its release.
    emscripten_set_mousedown_callback(canvas, nullptr, EM_FALSE, OnMouseDown);
    emscripten_set_mouseup_callback(EMSCRIPTEN_EVENT_TARGET_DOCUMENT, nullptr,
                                    EM_FALSE, OnMouseUp);
    emscripten_set_mousemove_callback(EMSCRIPTEN_EVENT_TARGET_DOCUMENT, nullptr,
                                      EM_FALSE, OnMouseMove);
    emscripten_set_mouseleave_callback(canvas, nullptr, EM_FALSE, OnMouseLeave);
    emscripten_set_wheel_callback(canvas, nullptr, EM_FALSE, OnWheel);
    emscripten_set_keydown_callback(canvas, nullptr, EM_FALSE, OnKeyDown);
    emscripten_set_keyup_callback(canvas, nullptr, EM_FALSE, OnKeyUp);
    emscripten_set_resize_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr,
                                   EM_FALSE, OnResize);

    PlatSetTimer(win, WindowTimerMs(win));
    return win;
}

// One pass of the loop, run from an animation frame. The same three things
// the X11 loop does between polls: drain what the main thread was handed,
// fire whatever timers are due, and repaint a window that has asked for it.
static void Tick(void* arg) {
    App* app = (App*)arg;
    ExecDrain();

    if (!AppAnyWindowOpen(app)) {
        emscripten_cancel_main_loop();
        return;
    }

    double now = TimeNow();
    for (int i = 0; i < app->windows.len; i++) {
        Window* w = app->windows[i];
        if (!w->plat || w->plat->nextTick <= 0) {
            continue;
        }
        if (now >= w->plat->nextTick) {
            // WindowTimerTick re-arms through PlatSetTimer.
            WindowTimerTick(w);
        }
    }
    for (int i = 0; i < app->windows.len; i++) {
        Window* w = app->windows[i];
        if (w->plat && w->dirty && w->plat->open) {
            Redraw(w);
        }
    }
}

// Does not return. emscripten_set_main_loop with simulate_infinite_loop
// unwinds this stack and gives the tab back to the browser, which then calls
// Tick from an animation frame for as long as a window is open. There is no
// other shape available: a C loop that blocked would block the page.
int AppRun(App* app) {
    if (!app) {
        return 1;
    }
    // 0 fps means requestAnimationFrame, which is the display's own cadence
    // and what AppRequestAnim wants anyway.
    emscripten_set_main_loop_arg(Tick, app, 0, 1);
    return app->exitCode;
}

// cx.displays(): one screen, the canvas box. A tab has one display, and the
// page's viewport is what bounds it.
int AppDisplayCount(App*) {
    return 1;
}

ScreenBounds AppDisplayBoundsAt(App*, int ix) {
    if (ix != 0) {
        return {};
    }
    if (gWin && gWin->plat) {
        return {0, 0, gWin->plat->cssW, gWin->plat->cssH};
    }
    return {};
}
} // namespace gpui

// The process entry point. Examples implement GpuiMain(argc, argv).
int main(int argc, char** argv) {
    // Strip the -gpui-* flags here too, so an example parses the same argv on
    // every platform.
    argc = gpui::GpuiTakeRuntimeArgs(argc, argv);
    char slug[128] = {};
    int options = gpui::GpJsPageOptions(slug, sizeof(slug));
    char* args[128] = {};
    int count = argc < 125 ? argc : 125;
    for (int i = 0; i < count; i++) {
        args[i] = argv[i];
    }
    if (options & 1) {
        args[count++] = slug;
    }
    if (options & 2) {
        args[count++] = (char*)"--dark";
    }
    return GpuiMain(count, args);
}
