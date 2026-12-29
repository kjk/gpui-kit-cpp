#ifndef BASE_H_
#define BASE_H_
/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: Simplified BSD (see COPYING.BSD) */

#ifndef UNICODE
#define UNICODE
#endif

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <algorithm>
#include <utility>

// Emscripten first: it is POSIX-shaped and would otherwise match below.
#if defined(__EMSCRIPTEN__)
#define GPUI_OS_WINDOWS 0
#define GPUI_OS_LINUX 0
#define GPUI_OS_MAC 0
#define GPUI_OS_IOS 0
#define GPUI_OS_ANDROID 0
#define GPUI_OS_WASM 1
#elif defined(_WIN32)
#define GPUI_OS_WINDOWS 1
#define GPUI_OS_LINUX 0
#define GPUI_OS_MAC 0
#define GPUI_OS_IOS 0
#define GPUI_OS_ANDROID 0
#define GPUI_OS_WASM 0
#elif defined(__ANDROID__)
#define GPUI_OS_WINDOWS 0
#define GPUI_OS_LINUX 0
#define GPUI_OS_MAC 0
#define GPUI_OS_IOS 0
#define GPUI_OS_ANDROID 1
#define GPUI_OS_WASM 0
#elif defined(__APPLE__) && \
    defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__)
#define GPUI_OS_WINDOWS 0
#define GPUI_OS_LINUX 0
#define GPUI_OS_MAC 0
#define GPUI_OS_IOS 1
#define GPUI_OS_ANDROID 0
#define GPUI_OS_WASM 0
#elif defined(__APPLE__)
#define GPUI_OS_WINDOWS 0
#define GPUI_OS_LINUX 0
#define GPUI_OS_MAC 1
#define GPUI_OS_IOS 0
#define GPUI_OS_ANDROID 0
#define GPUI_OS_WASM 0
#elif defined(__linux__)
#define GPUI_OS_WINDOWS 0
#define GPUI_OS_LINUX 1
#define GPUI_OS_MAC 0
#define GPUI_OS_IOS 0
#define GPUI_OS_ANDROID 0
#define GPUI_OS_WASM 0
#else
#error "unsupported platform"
#endif

#define GPUI_OS_POSIX (!GPUI_OS_WINDOWS)
// Apple kernels answer process CPU and resident size through Mach's
// task_info; Linux and Android through getrusage and procfs. Read by
// base_mem_posix.cpp's PlatSelfUsage.
#define GPUI_HAVE_MACH_TASK_INFO (GPUI_OS_MAC || GPUI_OS_IOS)

#if GPUI_OS_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
// ComQueryInterface below spells __uuidof(IUnknown). windows.h brings
// unknwn.h in only without WIN32_LEAN_AND_MEAN, and an application is free
// to define that before this header, so it is named here.
#include <unknwn.h>
#else
#include <pthread.h>
#include <limits.h>
#endif

namespace base {

template <typename T, size_t N>
char (&DimofSizeHelper(T (&array)[N]) noexcept)[N];
#ifndef dimof
#define dimof(array) (sizeof(::base::DimofSizeHelper(array)))
#endif
#ifndef dimofi
#define dimofi(array) ((int)sizeof(::base::DimofSizeHelper(array)))
#endif

enum : uint16_t {
    kMaxPath = 1024
};

struct Arena;

struct Str {
    char* s;
    int len;

    constexpr Str() noexcept : s(nullptr), len(0) {}
    // Explicit: literals go through StrL(), runtime pointers through Str(p).
    explicit Str(const char* s_) : s((char*)s_), len(0) {
        len = s_ ? (int)strlen(s_) : 0;
    }
    constexpr explicit Str(const char* s_, int len_) noexcept
        : s((char*)s_), len(len_) {}
    explicit Str(char* s_) : s(s_), len(0) { len = s ? (int)strlen(s) : 0; }
    constexpr explicit Str(char* s_, int len_) noexcept : s(s_), len(len_) {}

    explicit operator bool() const { return len > 0 && s; }
};

// Call sites read length with len(s). The field is what constructors write.
constexpr int len(Str s) noexcept {
    return s.len;
}
// The same through a pointer: len(p) rather than p->len.
constexpr int len(const Str* s) noexcept {
    return s->len;
}

float StrToFloatUnchecked(Str s);

void log(Str s);

// Rust's panic!: a broken contract the program cannot carry on from, such as
// an `.expect(..)` on something the caller had to set up. Logs `msg` and
// aborts the process. A hook (SetPanicHook) is told instead and nothing
// aborts, so a test can see that a call panics; the caller then returns as
// if the call had not been made.
using PanicHook = void (*)(const char* msg);
// Installs `hook` (null for none) and answers the one it replaced.
PanicHook SetPanicHook(PanicHook hook);
void Panic(const char* msg);

using TempStr = Str;

#define StrL(lit) ::base::Str{(char*)(lit), dimofi(lit) - 1}

TempStr AllocStrTemp(int size);
TempStr StrDupTemp(Str s);
TempStr ReadBoundedFileTemp(Str path, int limit);

// fopen, remove and rename for a UTF-8 path. Windows' C runtime reads a
// char* path in the ANSI code page, so a user profile with a non-ASCII name
// broke every file under it; these widen the path there instead.
FILE* PlatFileOpen(Str path, const char* mode);
FILE* PlatFileOpenRegular(Str path); // Read-only binary stream.
bool PlatFileRemove(Str path);
// Replaces nothing on Windows: remove the destination first if it may exist.
bool PlatFileRename(Str from, Str to);

#if GPUI_OS_WINDOWS
WCHAR* ToCWstrTemp(Str s);
#endif

uint64_t PlatPageSize();
uint64_t PlatLargePageSize();
// First-block guess, not a limit. Wasm has no reserve/commit split.
uint64_t PlatArenaReserveSize();
// The first block of ArenaNewSmall.
uint64_t PlatArenaSmallReserveSize();
void* PlatMemReserve(uint64_t size);
// True for an empty range, false for a null base; otherwise
// PlatMemCommitPages, the platform half, commits the range.
bool PlatMemCommit(void* base, uint64_t size, bool largePages);
bool PlatMemCommitPages(void* base, uint64_t size, bool largePages);
void* PlatMemReserveCommit(uint64_t size, bool largePages);
void PlatMemRelease(void* base, uint64_t size);

int StrCmpI(const char* a, const char* b);
int StrCmpNI(const char* a, const char* b, int n);
// `src` into the `cap`-byte buffer `dst`, cut to cap - 1 bytes and
// NUL-terminated; returns how many bytes it copied. A null `dst` or a cap
// below 1 copies nothing.
int StrCopyCapped(char* dst, int cap, Str src);
// The same from a NUL-terminated string; null copies "".
void StrCopyZ(char* dst, int cap, const char* src);

bool PlatDirExists(const char* path);
bool PlatFileExists(const char* path);
bool PlatFileIsRegular(const char* path);
void PlatGetCwd(char* out, int cap);
bool PlatCanonicalPath(const char* path, char* out, int cap);
void PlatGetExeDir(char* out, int cap);
// The running executable's path. False when this platform has none.
bool PlatGetExePath(char* out, int cap);
// PlatGetExePath, then strip the file name: PlatGetExeDir wherever the
// executable's directory is where it sits.
void PlatExeDirFromExePath(char* out, int cap);
// Strip the file name off an absolute '/'-separated path, in place.
void PlatDirNameInPlace(char* path);
// readlink("/proc/self/exe"): the executable path on Linux and Android.
bool PlatProcSelfExePath(char* out, int cap);
// macOS speech example: relaunch so this binary, not the terminal, is the
// TCC responsible process (`responsibility_spawnattrs_setdisclaim`). True
// means keep running. False means *status is the child's exit code and the
// caller must return it. Other platforms always return true. The env
// SPEECH_RESPONSIBILITY_DISCLAIMED=1 skips the relaunch.
bool PlatDisclaimSpeechResponsibility(int argc, char** argv, int* status);
// Unix mode & 0111. False on Windows, where a bundle records no execute bit.
bool PlatFileIsExecutable(const char* path);
// chmod 0755. True without doing anything where the OS has no mode bit.
bool PlatMakeExecutable(const char* path);
// Walk the process environment. `name` and `value` live only for the
// call: the callback copies what it keeps. A name may be a slice of a
// longer entry and is not necessarily terminated at `len`. False when
// the block cannot be read. Entries that are not text, or whose name is
// empty, are skipped. Windows also skips the `=X:` drive mappings.
bool PlatVisitEnv(void (*visit)(Str name, Str value, void* user), void* user);

struct DirEntry {
    char name[260] = {};
    bool isDir = false;
    bool isFile = false;
    bool isSymlink = false;
    uint64_t size = 0;
    uint64_t modified = 0;
};

// Set `failed` when the directory could not be opened or fully read.
int PlatListDir(const char* dir, DirEntry* out, int max,
                bool* failed = nullptr);
int PlatCoreCount();
bool PlatSelfUsage(uint64_t* cpu100ns, uint64_t* memBytes);

// Facts a portable translation unit may ask. Each Plat* function below is
// defined once, in base.cpp, and returns its field of kPlatFacts. Each
// platform file (base_{win,linux,mac,wasm,ios,android}.cpp) defines
// kPlatFacts, naming only the facts where it differs from these defaults:
// the value is data, one line per platform, and the function exists once.
struct PlatFacts {
    char pathSep = '/';
    bool pathsCaseFold = false;
    bool isWindows = false;
    bool isMac = false;
    // The shortcut modifier, Rust's `secondary-`, is Command (macOS).
    bool secondaryIsCommand = false;
    // Shortcut glyphs. macOS and iOS spell them the Apple way.
    bool kbdApple = false;
    // Ctrl+Delete stops after blanks or a line break. macOS Option+Delete
    // continues to the next word end.
    bool wordDeleteStopsAtWhitespace = true;
    // macOS text views move past the first/last visual row to the text edge.
    bool plainVerticalMoveReachesEdge = false;
    // The title bar draws its own minimize/maximize/close buttons.
    bool showsWindowControls = true;
    // Linux draws the title-bar close button as an element click. Elsewhere
    // the window manager owns closing, so a script close handler is not that
    // button.
    bool titleBarCloseIsElement = false;
    // blink_cursor.rs CURSOR_WIDTH: 1px on every platform. Paint snaps the
    // caret onto the device pixel grid so that width stays one device pixel.
    float caretWidth = 1.f;
    // An overscrolled view rubber-bands back.
    bool scrollBounce = false;
    // Android delivers its back button as Escape, so clean_on_escape must
    // not clear the field there. iOS has no back button; Escape still clears.
    bool cleanOnEscape = true;
    // The UIScrollView feel (tracking 0.55, no stretch cap). iOS and Android.
    // macOS bounces too, with the NSScrollView feel, so this is not that.
    bool scrollBounceTouch = false;
    // A smooth-scrolling mouse on macOS sends precise packets with no phase.
    // NSScrollView does not bounce those. Other platforms still throw the
    // edge.
    bool overscrollPhaselessStops = false;
    // Platforms without a native scrollbar preference use their default.
    bool autoHideScrollbars = true;
    const char* monoFontName = "DejaVu Sans Mono";
    const char* monoFontAlternates[4] = {"Noto Sans Mono", "Liberation Mono",
                                         "Ubuntu Mono", nullptr};
    // Appended to the home directory for the shell's data directory.
    const char* shellDataDir = "/.local/share";
    // The shell's platform name. iOS and Android answer "linux" too.
    const char* shellPlatformName = "linux";
    // Alt+click block selection also takes Ghostty's Ctrl+Alt (Linux).
    bool blockSelectUsesControl = false;
    // Precise scroll deltas keep the OngoingScroll axis lock for the gesture.
    bool scrollGestureLocks = true;
    // Requests answer asynchronously instead of on a worker (the browser).
    bool asyncIo = false;
    // A lone Alt or F10 gives the app menu bar the keyboard. macOS Option
    // and F10 mean nothing to a menu; on the web they belong to the browser.
    bool appMenuBarTakesKeys = true;
    // The shadow a client-decorated window draws around itself.
    float windowShadowSize = 0.f;
    // 64 MB. Untouched address space costs nothing on a hosted OS, so an
    // arena reserves far more than it will ever commit and rarely has to
    // chain a second block.
    uint64_t arenaReserveSize = 64ull * 1024ull * 1024ull;
    uint64_t arenaSmallReserveSize = 64ull * 1024ull * 1024ull;
    // PlatGetExePath's platform half, handed a buffer that is not empty and
    // already starts with 0. Null where there is no executable path.
    bool (*exePath)(char* out, int cap) = nullptr;
    // PlatDisclaimSpeechResponsibility's platform half. Null (everywhere but
    // macOS) keeps running.
    bool (*disclaimSpeechResponsibility)(int argc, char** argv,
                                         int* status) = nullptr;
};
extern const PlatFacts kPlatFacts;

char PlatPathSep();
bool PlatPathsCaseFold();
bool PlatIsWindows();
bool PlatIsMac();
bool PlatSecondaryIsCommand();
bool PlatKbdApple();
bool PlatWordDeleteStopsAtWhitespace();
bool PlatPlainVerticalMoveReachesEdge();
bool PlatShowsWindowControls();
bool PlatTitleBarCloseIsElement();
float PlatCaretWidth();
bool PlatScrollBounce();
bool PlatCleanOnEscape();
bool PlatScrollBounceTouch();
bool PlatOverscrollPhaselessStops();
const char* PlatMonoFontName();
const char* const* PlatMonoFontAlternates();
const char* PlatShellDataDir();
const char* PlatShellPlatformName();
bool PlatBlockSelectUsesControl();
bool PlatScrollGestureLocks();
bool PlatAsyncIo();
bool PlatAppMenuBarTakesKeys();
float PlatWindowShadowSize();

void* AllocZero(int count, int size);

template <typename T>
inline T* AllocArray(int n) {
    return (T*)AllocZero(n, (int)sizeof(T));
}

template <typename T>
inline void ZeroStruct(T* s) {
    memset((void*)s, 0, sizeof(T));
}

// `x` held to [lo, hi]. The low bound is tested first, so when lo > hi the
// answer is hi.
constexpr int ClampI(int x, int lo, int hi) {
    if (x < lo) x = lo;
    if (x > hi) x = hi;
    return x;
}
constexpr float ClampF(float x, float lo, float hi) {
    if (x < lo) x = lo;
    if (x > hi) x = hi;
    return x;
}
constexpr double ClampD(double x, double lo, double hi) {
    if (x < lo) x = lo;
    if (x > hi) x = hi;
    return x;
}

struct Func0 {
    // Even sentinel: Func1 steals bit 0 of userData.
    static constexpr uintptr_t kFuncNoArg = ~(uintptr_t)1;

    void* fn = nullptr;
    uintptr_t userData = 0;

    Func0() = default;

    bool IsValid() const { return fn != nullptr; }
    void Call() const {
        if (!fn) {
            return;
        }
        if (userData == kFuncNoArg) {
            auto func = (void (*)())fn;
            func();
            return;
        }
        auto func = (void (*)(uintptr_t))fn;
        func(userData);
    }
};

template <typename T>
Func0 MkFunc0(void (*fn)(T*), T* d) {
    auto res = Func0{};
    res.fn = (void*)fn;
    res.userData = (uintptr_t)d;
    return res;
}

inline Func0 MkFunc0Void(void (*fn)()) {
    auto res = Func0{};
    res.fn = (void*)fn;
    res.userData = Func0::kFuncNoArg;
    return res;
}

template <typename T>
struct Func1 {
    static constexpr uintptr_t kDropsArgBit = 1;
    static constexpr uintptr_t kFuncNoArg = Func0::kFuncNoArg;

    void* fn = nullptr;
    uintptr_t userData = 0;

    Func1() = default;
    Func1(const Func0& that) { // NOLINT
        this->fn = that.fn;
        this->SetData(that.userData, true);
    }

    void SetData(uintptr_t d, bool dropsArg) {
        userData = d | (dropsArg ? kDropsArgBit : 0);
    }
    bool IsValid() const { return fn != nullptr; }
    void Call(T arg) const {
        if (!fn) {
            return;
        }
        uintptr_t d = userData & ~kDropsArgBit;
        if (userData & kDropsArgBit) {
            if (d == kFuncNoArg) {
                auto func = (void (*)())fn;
                func();
            } else {
                auto func = (void (*)(uintptr_t))fn;
                func(d);
            }
            return;
        }
        if (d == kFuncNoArg) {
            auto func = (void (*)(T))fn;
            func(arg);
            return;
        }
        auto func = (void (*)(uintptr_t, T))fn;
        func(d, arg);
    }
};

template <typename T1, typename T2>
Func1<T2> MkFunc1(void (*fn)(T1*, T2), T1* d) {
    auto res = Func1<T2>{};
    res.fn = (void*)fn;
    res.SetData((uintptr_t)d, false);
    return res;
}

template <typename T2>
Func1<T2> MkFunc1Void(void (*fn)(T2)) {
    auto res = Func1<T2>{};
    res.fn = (void*)fn;
    res.SetData(Func1<T2>::kFuncNoArg, false);
    return res;
}

struct Mutex {
#if GPUI_OS_WINDOWS
    SRWLOCK lock = SRWLOCK_INIT;
    void Lock() { AcquireSRWLockExclusive(&lock); }
    void Unlock() { ReleaseSRWLockExclusive(&lock); }
#else
    pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    void Lock() { pthread_mutex_lock(&lock); }
    void Unlock() { pthread_mutex_unlock(&lock); }
#endif
    Mutex() = default;
    ~Mutex() = default;
};

// Wait() with `m` held; re-takes it. Spurious wakes are expected.
struct CondVar {
#if GPUI_OS_WINDOWS
    CONDITION_VARIABLE cv = CONDITION_VARIABLE_INIT;
    void Wait(Mutex* m, int timeoutMs) {
        DWORD t = timeoutMs < 0 ? INFINITE : (DWORD)timeoutMs;
        SleepConditionVariableSRW(&cv, &m->lock, t, 0);
    }
    void WakeOne() { WakeConditionVariable(&cv); }
    void WakeAll() { WakeAllConditionVariable(&cv); }
#else
    pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
    void Wait(Mutex* m, int timeoutMs);
    void WakeOne() { pthread_cond_signal(&cv); }
    void WakeAll() { pthread_cond_broadcast(&cv); }
#endif
    CondVar() = default;
    ~CondVar() = default;
};

#if GPUI_OS_WINDOWS
// QueryInterface over `self`: IUnknown answers with `First`, and each of
// `First, Rest...` with its own base. A hit is AddRef'd through `self`.
template <typename First, typename... Rest, typename Self>
HRESULT ComQueryInterface(Self* self, REFIID riid, void** ppv) {
    if (!ppv) {
        return E_POINTER;
    }
    *ppv = nullptr;
    if (riid == __uuidof(IUnknown)) {
        *ppv = static_cast<First*>(self);
    }
    ((!*ppv && riid == __uuidof(Rest) ? (void)(*ppv = static_cast<Rest*>(self))
                                      : (void)0),
     ...);
    if (!*ppv && riid == __uuidof(First)) {
        *ppv = static_cast<First*>(self);
    }
    if (!*ppv) {
        return E_NOINTERFACE;
    }
    self->AddRef();
    return S_OK;
}

// The IUnknown half of every COM object this tree writes out itself. It is
// created with one reference and deleted on the last Release; QueryInterface
// answers IUnknown with the first interface and each of `Is` with its own
// base. A class implementing several interfaces lists them all here instead
// of deriving from them.
template <typename... Is>
struct ComObject : Is... {
    LONG refs = 1;

    virtual ~ComObject() = default;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        return ComQueryInterface<Is...>(this, riid, ppv);
    }
    ULONG STDMETHODCALLTYPE AddRef() override {
        return (ULONG)InterlockedIncrement(&refs);
    }
    ULONG STDMETHODCALLTYPE Release() override {
        LONG left = InterlockedDecrement(&refs);
        if (left == 0) {
            delete this;
        }
        return (ULONG)left;
    }
};
#endif

bool PlatThreadRun(Func0 f);
uint64_t PlatThreadId();
uint64_t PlatProcessId();
void PlatSleepMs(int ms);

static const uint64_t kArenaHeaderSize = 256;

struct Arena {
    Arena* prev;
    Arena* current;
    uint64_t flags;
    uint64_t commitChunkSize;
    uint64_t reserveChunkSize;
    uint64_t basePos;
    uint64_t pos;
    uint64_t committed;
    uint64_t reserved;
    const char* allocationSiteFile;
    int allocationSiteLine;
    const char* name;
    bool usesExternalBuffer;
    Mutex lock;
    uint64_t nAllocsSinceReset;

    void* Alloc(int size);
    void Reset();
    void* Push(uint64_t size, uint64_t align = 8, bool zero = true);
    void PopTo(uint64_t pos);

    Arena() = delete;
    ~Arena() = delete;
};

Arena* ArenaNew();
// For an arena that lives long and mostly stays small, with many alive at
// once, as one per document. Where a reservation is memory (wasm) the first
// block is small and the ones chained to it have the usual size. Elsewhere it
// is ArenaNew.
Arena* ArenaNewSmall();
void ArenaDelete(Arena* arena);

uint64_t ArenaUsed(Arena* arena);

// LEB128. `dst` needs at most five bytes.
int VarintSize(uint32_t v);
int VarintPut(char* dst, uint32_t v);
int VarintGet(const char* src, uint32_t* out);

// Offset into the arena's position space. Layout is [varint len][bytes][NUL].
// Invalid after Reset/PopTo past it. Empty/null src is kArenaStrNone.
using ArenaStr = uint32_t;

constexpr ArenaStr kArenaStrNone = 0;

constexpr bool ArenaStrIsSet(ArenaStr s) {
    return s != kArenaStrNone;
}

ArenaStr ArenaStrDup(Arena* a, Str src);
uint32_t ArenaStrLen(Arena* a, ArenaStr s);
// In-place if `s` is still the newest allocation; otherwise copies both halves.
ArenaStr ArenaStrAppend(Arena* a, ArenaStr s, Str more);
Str ArenaStrGet(Arena* a, ArenaStr s);

// Offset into the same position space as ArenaStr. Zero is null (the header).
constexpr uint32_t kArenaPtrNone = 0;

uint32_t ArenaOffsetOf(Arena* a, const void* p);

inline void* ArenaAtOffset(Arena* a, uint32_t off) {
    if (off == kArenaPtrNone || !a) {
        return nullptr;
    }
    Arena* node = a->current;
    if (node && node->basePos <= (uint64_t)off) {
        return (char*)node + ((uint64_t)off - node->basePos);
    }
    while (node && node->basePos > (uint64_t)off) {
        node = node->prev;
    }
    return node ? (char*)node + ((uint64_t)off - node->basePos) : nullptr;
}

template <typename T>
struct ArenaPtr {
    uint32_t off = kArenaPtrNone;

    bool IsSet() const { return off != kArenaPtrNone; }
    bool operator==(const ArenaPtr<T>& o) const { return off == o.off; }
    bool operator!=(const ArenaPtr<T>& o) const { return off != o.off; }
};

template <typename T>
ArenaPtr<T> ArenaPtrOf(Arena* a, const T* p) {
    return ArenaPtr<T>{ArenaOffsetOf(a, p)};
}

template <typename T>
T* ArenaPtrGet(Arena* a, ArenaPtr<T> p) {
    return (T*)ArenaAtOffset(a, p.off);
}

// The per-frame scratch arena that fmt() / AllocStrTemp() carve out of.
Arena* GetTempArena();
void ResetTempArena();
void DestroyTempArena();

void* Alloc(struct Arena* arena, int size);
void Free(struct Arena* arena, void* mem);

template <typename T, typename... Args>
T* ArenaNew(Arena* arena, Args&&... args) {
    void* mem = Alloc(arena, (int)sizeof(T));
    return new (mem) T(std::forward<Args>(args)...);
}

// Kept out of line so the Vec<T> templates stay small at every use site.
#if GPUI_OS_WINDOWS
#define GPUI_NOINLINE __declspec(noinline)
#else
#define GPUI_NOINLINE __attribute__((noinline))
#endif

// One arena block for an ArenaVec segment: `hdrSize` bytes of header
// followed by `count` elements. Out of line so the template does not
// carry the overflow checks into every instantiation.
void* ArenaVecAlloc(struct Arena* a, int count, int elSize, int align,
                    int hdrSize = 0);

GPUI_NOINLINE bool VecRealloc(struct Arena* a, void** els, int len, int* cap,
                              int newCap, int elSize);

// Doubling, never from a first capacity of one. The byte-sensitive floor is
// the policy measured by cmd/vec-log.ts.
inline int VecNextCap(int cap, int wanted, int elSize) {
    if (cap == 0) {
        int floorCap = elSize == 1 ? 8 : elSize <= 1024 ? 4 : 1;
        return std::max(floorCap, wanted);
    }
    return std::max(cap * 2, wanted);
}

// A negative cap is borrowed storage; the magnitude is the real capacity.
inline int VecAbsCap(int cap) {
    return cap < 0 ? -cap : cap;
}

// Debug-only `GPUI_VEC_LOG` lines (cmd/vec-log.ts). `needed`/`want` are what
// the caller asked for. An id of 0 is an ArenaVec that never ran a constructor;
// NextSegment assigns one lazily. Location comes from __builtin_FILE/LINE at
// the call site.
//   B <id> <V|A> <elSize> <func> <file>:<line>
//   G <id> <len> <oldCap> <needed> <newCap>
//   S <id> <len> <want> <lastSegCap> <newSegCap> <totalCap> <reused>
//   D <id> <len> <cap>
//   E <id> <len> <totalCap> <segCount>
#if defined(DEBUG)
int VecDbgBirth(const char* file, int line, const char* func, char kind,
                int elSize) noexcept;
void VecDbgGrow(int id, int len, int oldCap, int needed, int newCap) noexcept;
void VecDbgSegment(int id, int len, int want, int lastSegCap, int newSegCap,
                   int totalCap, bool reused) noexcept;
void VecDbgDeath(int id, int len, int cap) noexcept;
void VecDbgArenaDeath(int id, int len, int totalCap, int segCount) noexcept;

// Macros so clang-format can count braces through the constructors.
#define GPUI_VEC_DBG_ARGS0                                            \
    const char *dbgF = __builtin_FILE(), int dbgL = __builtin_LINE(), \
               const char *dbgFn = __builtin_FUNCTION()
#define GPUI_VEC_DBG_ARGS , GPUI_VEC_DBG_ARGS0
#define GPUI_VEC_DBG_INIT(kind) \
    : dbgId(VecDbgBirth(dbgF, dbgL, dbgFn, kind, (int)sizeof(T)))
#else
#define GPUI_VEC_DBG_ARGS0
#define GPUI_VEC_DBG_ARGS
#define GPUI_VEC_DBG_INIT(kind)
#endif

template <typename T>
struct Vec;

template <typename T>
struct VecIdentity {
    using type = T;
};
template <typename T>
using VecIdentityT = typename VecIdentity<T>::type;

#if defined(__GNUC__) || defined(__clang__)
// Without may_alias, gcc can keep fields across VecReset and double-free.
struct __attribute__((__may_alias__)) VecNonTemplated {
#else
struct VecNonTemplated {
#endif
    int len;
    int cap;
    void* els;
};

bool VecReserveNT(Arena* arena, VecNonTemplated* v, int elSize, int wantedSize);
void* VecInsertSpaceNT(VecNonTemplated* v, int elSize, int idx, int count);
bool VecResizeNT(VecNonTemplated* v, int elSize, int newSize);
void VecRemoveAtNT(VecNonTemplated* v, int elSize, int idx, int count);
void VecRemoveAtFastNT(VecNonTemplated* v, int elSize, int idx);
void VecFreeElementsNT(VecNonTemplated* v);
void VecClearNT(VecNonTemplated* v, int elSize);
void* VecTakeNT(VecNonTemplated* v, int elSize);
void VecCopyFromNT(VecNonTemplated* v, int elSize, int srcLen,
                   const void* srcEls, bool zeroTail);

template <typename T>
VecNonTemplated* VecNT(Vec<T>& v);

template <typename T>
struct Vec {
    int len = 0;
    // Negative cap: borrowed storage of magnitude -cap. Growing copies out;
    // freeing leaves the buffer alone. Do not steal els/cap by hand.
    int cap = 0;
    T* els = nullptr;
#if defined(DEBUG)
    int dbgId = 0;
#endif

    explicit Vec(GPUI_VEC_DBG_ARGS0) noexcept GPUI_VEC_DBG_INIT('V') {}

    Vec(const Vec& other GPUI_VEC_DBG_ARGS) GPUI_VEC_DBG_INIT('V') {
        VecCopyFromNT(VecNT(*this), (int)sizeof(T), other.len,
                      (const void*)other.els, false);
    }

    Vec& operator=(const Vec& other) {
        if (this == &other) {
            return *this;
        }
        VecReset(*this);
        VecCopyFromNT(VecNT(*this), (int)sizeof(T), other.len,
                      (const void*)other.els, true);
        return *this;
    }

    // Leaves other empty. Borrowed storage is copied: it belongs to other.
    Vec(Vec&& other GPUI_VEC_DBG_ARGS) noexcept GPUI_VEC_DBG_INIT('V') {
        MoveFrom(other);
    }

    Vec& operator=(Vec&& other) noexcept {
        if (this != &other) {
            VecReset(*this);
            MoveFrom(other);
        }
        return *this;
    }

    ~Vec() {
#if defined(DEBUG)
        VecDbgDeath(dbgId, len, VecAbsCap(cap));
#endif
        VecReset(*this);
    }

    T& operator[](int idx) const { return els[idx]; }

    using iterator = T*;
    using const_iterator = const T*;
    iterator begin() { return els; }
    const_iterator begin() const { return els; }
    iterator end() { return els ? els + len : nullptr; }
    const_iterator end() const { return els ? els + len : nullptr; }

    void MoveFrom(Vec& other) noexcept {
        if (other.cap < 0) {
            VecCopyFromNT(VecNT(*this), (int)sizeof(T), other.len,
                          (const void*)other.els, false);
            other.len = 0;
            return;
        }
        len = other.len;
        cap = other.cap;
        els = other.els;
        other.len = 0;
        other.cap = 0;
        other.els = nullptr;
    }
};

// The erased view is a cast, not a copy. Debug Vec adds one field after these
// three; their offsets still do not depend on T.
static_assert(offsetof(Vec<char>, len) == offsetof(VecNonTemplated, len));
static_assert(offsetof(Vec<char>, cap) == offsetof(VecNonTemplated, cap));
static_assert(offsetof(Vec<char>, els) == offsetof(VecNonTemplated, els));
static_assert(offsetof(Vec<double>, els) == offsetof(VecNonTemplated, els));
#if !defined(DEBUG)
static_assert(sizeof(Vec<char>) == sizeof(VecNonTemplated));
static_assert(sizeof(Vec<double>) == sizeof(VecNonTemplated));
#endif

template <typename T>
VecNonTemplated* VecNT(Vec<T>& v) {
    return (VecNonTemplated*)&v;
}

// Call sites read length with len(v). The field is what the helpers write.
template <typename T>
inline int len(const Vec<T>& v) {
    return v.len;
}
template <typename T>
inline int len(const Vec<T>* v) {
    return v->len;
}

template <typename T>
auto VecReserve(Arena* arena, T& v, int n) -> decltype(v.els) {
    static_assert(offsetof(T, len) == offsetof(VecNonTemplated, len));
    static_assert(offsetof(T, cap) == offsetof(VecNonTemplated, cap));
    static_assert(offsetof(T, els) == offsetof(VecNonTemplated, els));
    if (!VecReserveNT(arena, (VecNonTemplated*)&v, (int)sizeof(*v.els), n)) {
        return nullptr;
    }
    return v.els;
}

// Lend `v` a stack array. `buf` must outlive `v`; growing copies off it.
template <typename T, int N>
inline void VecUseExternalBuffer(Vec<T>& v, T (&buf)[N]) {
    v.els = buf;
    v.cap = -N;
    v.len = 0;
}

template <typename T>
inline T* VecReserve(Vec<T>& v, int n) {
#if defined(DEBUG)
    int curCap = VecAbsCap(v.cap);
    if (n > curCap) {
        VecDbgGrow(v.dbgId, len(v), curCap, n,
                   VecNextCap(curCap, n, (int)sizeof(T)));
    }
#endif
    return VecReserve(nullptr, v, n);
}

template <typename T>
T* VecInsertSpace(Vec<T>& v, int idx, int count) {
    return (T*)VecInsertSpaceNT(VecNT(v), (int)sizeof(T), idx, count);
}

template <typename T>
bool VecResize(Vec<T>& v, int newSize) {
    return VecResizeNT(VecNT(v), (int)sizeof(T), newSize);
}

template <typename T>
void VecClear(Vec<T>& v) {
    VecClearNT(VecNT(v), (int)sizeof(T));
}

template <typename T>
void VecReset(Vec<T>& v) {
    VecFreeElementsNT(VecNT(v));
}

template <typename T>
T* VecTake(Vec<T>& v) {
    return (T*)VecTakeNT(VecNT(v), (int)sizeof(T));
}

template <typename T>
bool VecAppend(Vec<T>& v, const VecIdentityT<T>& el) {
    return VecInsertAt(v, len(v), el);
}

template <typename T>
bool VecAppendVec(Vec<T>& v, const Vec<T>& other) {
    return VecAppendN(v, other.els, len(other));
}

template <typename T>
bool VecAppendN(Vec<T>& v, const T* src, int count) {
    if (count == 0) {
        return true;
    }
    T* dst = VecInsertSpace(v, len(v), count);
    if (!dst) {
        return false;
    }
    memcpy((void*)dst, (const void*)src, (size_t)count * sizeof(T));
    return true;
}

template <typename T>
T* VecAppendBlanks(Vec<T>& v, int count) {
    return VecInsertSpace(v, len(v), count);
}

template <typename T>
bool VecInsertAt(Vec<T>& v, int idx, const VecIdentityT<T>& el) {
    T* p = VecInsertSpace(v, idx, 1);
    if (!p) {
        return false;
    }
    p[0] = el;
    return true;
}

template <typename T, typename E>
bool VecPush(Arena* arena, T& v, E el) {
    if (!VecReserve(arena, v, v.len + 1)) {
        return false;
    }
    v.els[v.len++] = el;
    return true;
}

template <typename T>
void VecRemoveAtN(Vec<T>& v, int idx, int count) {
    VecRemoveAtNT(VecNT(v), (int)sizeof(T), idx, count);
}

template <typename T>
void VecRemoveAt(Vec<T>& v, int idx) {
    VecRemoveAtN(v, idx, 1);
}

template <typename T>
T VecPopAt(Vec<T>& v, int idx) {
    T el = v.els[idx];
    VecRemoveAt(v, idx);
    return el;
}

template <typename T>
void VecRemoveAtFast(Vec<T>& v, int idx) {
    VecRemoveAtFastNT(VecNT(v), (int)sizeof(T), idx);
}

template <typename T>
void VecRemoveLast(Vec<T>& v) {
    if (len(v) > 0) {
        VecRemoveAt(v, len(v) - 1);
    }
}

template <typename T>
T VecPop(Vec<T>& v) {
    T el = v.els[len(v) - 1];
    VecRemoveAtFast(v, len(v) - 1);
    return el;
}

template <typename T>
int VecRemove(Vec<T>& v, const T& el) {
    int i = VecFind(v, el);
    if (i >= 0) {
        VecRemoveAt(v, i);
    }
    return i;
}

template <typename T>
bool VecIsValidIndex(const Vec<T>& v, int idx) {
    return idx >= 0 && idx < len(v);
}

template <typename T>
T& VecLast(const Vec<T>& v) {
    return v.els[len(v) - 1];
}

template <typename T>
int VecFind(const Vec<T>& v, const T& el, int startAt = 0) {
    for (int i = startAt; i < len(v); i++) {
        if (v.els[i] == el) {
            return i;
        }
    }
    return -1;
}

template <typename T>
bool VecContains(const Vec<T>& v, const T& el) {
    return VecFind(v, el) >= 0;
}

// Segmented arena array: no destructor, elements never move. `next` is an
// ArenaPtr (not a delta — two reservations can sit further apart than int32).
template <typename T>
struct ArenaVecSegment {
    ArenaPtr<ArenaVecSegment<T>> next;
    int base;
    int len;
    int cap;

    static constexpr int HeaderSize() {
        return ((int)sizeof(ArenaVecSegment<T>) + (int)alignof(T) - 1) &
               ~((int)alignof(T) - 1);
    }

    T* Els() const { return (T*)((char*)(void*)this + HeaderSize()); }
};

// 4/16/64 elements, capped at 64/256/1024 bytes (wide T starts smaller).
constexpr int kArenaVecCap0 = 4;
constexpr int kArenaVecCap1 = 16;
constexpr int kArenaVecCap2 = 64;
constexpr int kArenaVecBytes0 = 64;
constexpr int kArenaVecBytes1 = 256;
constexpr int kArenaVecBytes2 = 1024;

template <typename T>
struct ArenaVec {
    using Segment = ArenaVecSegment<T>;

    // `last` is the append target; Truncate keeps empty segments linked for
    // reuse.
    Arena* a = nullptr;
    ArenaPtr<Segment> first = {};
    ArenaPtr<Segment> last = {};
    int len = 0;
#if defined(DEBUG)
    int dbgId = 0;
    int dbgTotalCap = 0;
    int dbgSegs = 0;

    ArenaVec(GPUI_VEC_DBG_ARGS0) noexcept GPUI_VEC_DBG_INIT('A') {}

    ~ArenaVec() { VecDbgArenaDeath(dbgId, len, dbgTotalCap, dbgSegs); }
#endif

    T& operator[](int idx) const {
        Segment* seg = ArenaPtrGet(a, first);
        if (first == last) {
            return seg->Els()[idx];
        }
        while (idx >= seg->base + seg->len) {
            seg = ArenaPtrGet(a, seg->next);
        }
        return seg->Els()[idx - seg->base];
    }

    struct Iter {
        Arena* a;
        Segment* seg;
        int idx;

        void Normalize() {
            while (seg && idx >= seg->len) {
                seg = ArenaPtrGet(a, seg->next);
                idx = 0;
            }
        }
        T& operator*() const { return seg->Els()[idx]; }
        T* operator->() const { return &seg->Els()[idx]; }
        Iter& operator++() {
            idx++;
            if (idx >= seg->len) {
                seg = ArenaPtrGet(a, seg->next);
                idx = 0;
                Normalize();
            }
            return *this;
        }
        bool operator!=(const Iter& o) const {
            return seg != o.seg || idx != o.idx;
        }
    };

    Iter begin() const {
        Iter it = {a, ArenaPtrGet(a, first), 0};
        it.Normalize();
        return it;
    }
    Iter end() const { return Iter{a, nullptr, 0}; }

    bool Append(Arena* arena, const T& el) { return AppendMany(arena, &el, 1); }

    bool AppendMany(Arena* arena, const T* src, int n) {
        while (n > 0) {
            Segment* seg = ArenaPtrGet(a, last);
            if (!seg || seg->len >= seg->cap) {
                seg = NextSegment(arena, n);
                if (!seg) {
                    return false;
                }
            }
            int room = seg->cap - seg->len;
            int take = n < room ? n : room;
            for (int i = 0; i < take; i++) {
                seg->Els()[seg->len + i] = src[i];
            }
            seg->len += take;
            len += take;
            src += take;
            n -= take;
        }
        return true;
    }

    // Room for `n` more appends without allocating. A caller who knows the
    // count skips the 4/16/64 climb, which is all the segment sizes cost.
    bool Reserve(Arena* arena, int n) {
        Segment* seg = ArenaPtrGet(a, last);
        if (seg && seg->cap - seg->len >= n) {
            return true;
        }
        return NextSegment(arena, n) != nullptr;
    }

    // Drop everything from `newLen` on. The segments that held it stay linked
    // and empty, for the next appends to fill again.
    void Truncate(int newLen) {
        if (newLen < 0) {
            newLen = 0;
        }
        if (newLen >= len) {
            return;
        }
        ArenaPtr<Segment> at = first;
        Segment* seg = ArenaPtrGet(a, at);
        while (seg && seg->base + seg->len <= newLen) {
            at = seg->next;
            seg = ArenaPtrGet(a, at);
        }
        if (seg) {
            seg->len = newLen - seg->base;
            last = at;
            for (Segment* s = ArenaPtrGet(a, seg->next); s;
                 s = ArenaPtrGet(a, s->next)) {
                s->len = 0;
            }
        }
        len = newLen;
    }

    void Pop() { Truncate(len - 1); }

    // The elements as one array, for a callee that takes a `const T*`. Free
    // for a vec that never grew past its first segment; a copy into `a`
    // otherwise.
    T* Flatten(Arena* into) const {
        if (len == 0) {
            return nullptr;
        }
        if (first == last) {
            return ArenaPtrGet(a, first)->Els();
        }
        T* out = (T*)ArenaVecAlloc(into, len, (int)sizeof(T), (int)alignof(T));
        if (!out) {
            return nullptr;
        }
        int at = 0;
        for (const T& el : *this) {
            out[at++] = el;
        }
        return out;
    }

    static constexpr int CapFor(int count, int bytes) {
        int byBytes = bytes / (int)sizeof(T);
        if (byBytes < 1) {
            byBytes = 1;
        }
        return byBytes < count ? byBytes : count;
    }

    static int NextCap(int prevCap) {
        const int steps[3] = {
            CapFor(kArenaVecCap0, kArenaVecBytes0),
            CapFor(kArenaVecCap1, kArenaVecBytes1),
            CapFor(kArenaVecCap2, kArenaVecBytes2),
        };
        for (int s : steps) {
            if (prevCap < s) {
                return s;
            }
        }
        return prevCap * 2;
    }

    GPUI_NOINLINE Segment* NextSegment(Arena* arena, int want) {
        a = arena;
#if defined(DEBUG)
        if (dbgId == 0) {
            dbgId = VecDbgBirth("<no-constructor>", 0, "", 'A', (int)sizeof(T));
        }
#endif
        Segment* lastSeg = ArenaPtrGet(a, last);
#if defined(DEBUG)
        int dbgPrevCap = lastSeg ? lastSeg->cap : 0;
#endif
        ArenaPtr<Segment> reuseAt =
            lastSeg ? lastSeg->next : ArenaPtr<Segment>{};
        Segment* reuse = ArenaPtrGet(a, reuseAt);
        if (reuse && reuse->cap >= want) {
            reuse->len = 0;
            reuse->base = len;
            last = reuseAt;
#if defined(DEBUG)
            VecDbgSegment(dbgId, len, want, dbgPrevCap, reuse->cap, dbgTotalCap,
                          true);
#endif
            return reuse;
        }
        int cap = NextCap(lastSeg ? lastSeg->cap : 0);
        if (cap < want) {
            cap = want;
        }
        int align = (int)alignof(T) > 8 ? (int)alignof(T) : 8;
        void* mem =
            ArenaVecAlloc(a, cap, (int)sizeof(T), align, Segment::HeaderSize());
        if (!mem) {
            return nullptr;
        }
        Segment* seg = (Segment*)mem;
        seg->next = {};
        seg->base = len;
        seg->len = 0;
        seg->cap = cap;
        ArenaPtr<Segment> at = ArenaPtrOf(a, seg);
        if (lastSeg) {
            lastSeg->next = at;
        } else {
            first = at;
        }
        last = at;
#if defined(DEBUG)
        dbgTotalCap += cap;
        dbgSegs++;
        VecDbgSegment(dbgId, len, want, dbgPrevCap, cap, dbgTotalCap, false);
#endif
        return seg;
    }
};

template <typename T>
inline int len(const ArenaVec<T>& v) {
    return v.len;
}
template <typename T>
inline int len(const ArenaVec<T>* v) {
    return v->len;
}

struct PointF {
    float x = 0.0f;
    float y = 0.0f;

    static constexpr PointF Zero() { return {0.0f, 0.0f}; }
};

constexpr bool operator==(PointF a, PointF b) {
    return a.x == b.x && a.y == b.y;
}

constexpr bool operator!=(PointF a, PointF b) {
    return !(a == b);
}

constexpr PointF operator+(PointF a, PointF b) {
    return {a.x + b.x, a.y + b.y};
}

struct SizeF {
    float w = 0.0f;
    float h = 0.0f;

    static constexpr SizeF Zero() { return {0.0f, 0.0f}; }
};

constexpr bool operator==(SizeF a, SizeF b) {
    return a.w == b.w && a.h == b.h;
}

constexpr bool operator!=(SizeF a, SizeF b) {
    return !(a == b);
}

constexpr SizeF operator+(SizeF a, SizeF b) {
    return {a.w + b.w, a.h + b.h};
}

constexpr SizeF operator-(SizeF a, SizeF b) {
    return {a.w - b.w, a.h - b.h};
}

struct RectF {
    float left = 0.0f;
    float right = 0.0f;
    float top = 0.0f;
    float bottom = 0.0f;

    static constexpr RectF Zero() { return {0.0f, 0.0f, 0.0f, 0.0f}; }
    static constexpr RectF New(float l, float r, float t, float b) {
        return {l, r, t, b};
    }

    constexpr float HorizontalAxisSum() const { return left + right; }
    constexpr float VerticalAxisSum() const { return top + bottom; }
    constexpr SizeF SumAxes() const { return {left + right, top + bottom}; }

    // Smallest rectangle containing both, with left/top as the minimum
    // edges and right/bottom as the maximum edges.
    constexpr RectF Union(RectF other) const {
        return {left < other.left ? left : other.left,
                right > other.right ? right : other.right,
                top < other.top ? top : other.top,
                bottom > other.bottom ? bottom : other.bottom};
    }
};

constexpr bool operator==(RectF a, RectF b) {
    return a.left == b.left && a.right == b.right && a.top == b.top &&
           a.bottom == b.bottom;
}

constexpr bool operator!=(RectF a, RectF b) {
    return !(a == b);
}

constexpr RectF operator+(RectF a, RectF b) {
    return {a.left + b.left, a.right + b.right, a.top + b.top,
            a.bottom + b.bottom};
}

struct LocalDate {
    int year = 0;
    int month = 0; // 1..12
    int day = 0;   // 1..31
};

LocalDate DateToday();
LocalDate DateAddDays(LocalDate base, int days);

// chrono's NaiveTime, the time of day a TimeField edits: whole seconds, since
// nothing here keeps a fraction.
struct LocalTime {
    int hour = 0;   // 0..23
    int minute = 0; // 0..59
    int second = 0; // 0..59
};

inline bool operator==(LocalTime a, LocalTime b) {
    return a.hour == b.hour && a.minute == b.minute && a.second == b.second;
}
inline bool operator!=(LocalTime a, LocalTime b) {
    return !(a == b);
}

// The local wall-clock time now: chrono::Local::now().time(). Midnight while
// GPUI_TODAY pins the date, so a pinned screenshot keeps a pinned clock.
LocalTime TimeOfDayNow();

void StrFree(Str s);
void StrFree(const char*) = delete;
// Free every string `v` owns, then its array. Null is fine.
void StrVecFree(Vec<Str>* v);

Str StrDup(Arena*, Str str);
Str StrDup(Str s);
// Two strings in one heap block. `s1Out.s` is the allocation; `s2Out.s` is
// interior. Free with StrFree(s1Out) only — not `s2Out`, which is interior.
void StrDup2(Str s1, Str s2, Str& s1Out, Str& s2Out);

GPUI_NOINLINE bool StrEqRest(Str s1, Str s2);
inline bool StrEq(Str s1, Str s2) {
    if (len(s1) != len(s2)) {
        return false;
    }
    return StrEqRest(s1, s2);
}
inline bool StrEq(Str s1, const char* s2) {
    return StrEq(s1, Str(s2));
}
int StrCmp(Str s1, Str s2);
GPUI_NOINLINE bool StrEqIRest(Str s1, Str s2);
inline bool StrEqI(Str s1, Str s2) {
    if (len(s1) != len(s2)) {
        return false;
    }
    return StrEqIRest(s1, s2);
}
inline bool StrEqI(Str s1, const char* s2) {
    return StrEqI(s1, Str(s2));
}
bool StrStartsWith(Str s, Str prefix);

// One step of a scan that skips '"' and '\'' quoted runs: true when `c`
// opens, sits inside or closes one, so the caller looks no further at it.
// `quote` is the open quote character, 0 outside.
inline bool ScanSkipQuoted(char c, char* quote) {
    if (*quote) {
        if (c == *quote) {
            *quote = 0;
        }
        return true;
    }
    if (c == '"' || c == '\'') {
        *quote = c;
        return true;
    }
    return false;
}
inline bool StrStartsWith(Str s, const char* prefix) {
    return StrStartsWith(s, Str(prefix));
}
bool StrStartsWithAny(Str s, const char* chars);
bool StrStartsWithI(Str s, Str prefix);
inline bool StrStartsWithI(Str s, const char* prefix) {
    return StrStartsWithI(s, Str(prefix));
}
bool StrEndsWith(Str s, Str suffix);
inline bool StrEndsWith(Str s, const char* suffix) {
    return StrEndsWith(s, Str(suffix));
}
bool StrEndsWithI(Str s, Str suffix);
inline bool StrEndsWithI(Str s, const char* suffix) {
    return StrEndsWithI(s, Str(suffix));
}
int StrFind(Str s, Str sub);
inline int StrFind(Str s, const char* sub) {
    return StrFind(s, Str(sub));
}
int StrFindI(Str s, Str sub);
inline int StrFindI(Str s, const char* sub) {
    return StrFindI(s, Str(sub));
}
inline bool StrContains(Str s, Str sub) {
    return StrFind(s, sub) >= 0;
}
inline bool StrContainsI(Str s, Str sub) {
    return StrFindI(s, sub) >= 0;
}
Str StrTrimAscii(Str s);
// str::trim: without the leading and trailing Unicode White_Space -- the
// ASCII kind, and NEL, NBSP, the ogham mark, the en through hair spaces,
// the line and paragraph separators, the narrow no-break, medium
// mathematical and ideographic spaces. `s` is UTF-8.
Str StrTrim(Str s);
Str StrReplaceAll(Str value, Str from, Str to);

// Concatenated C strings, ended by an empty one.
using SeqStrings = const char*;

Str SeqStrFirst(SeqStrings strs);
Str SeqStrNext(Str s);
int SeqStrIndex(SeqStrings strs, Str toFind);
int SeqStrIndexIS(SeqStrings strs, Str toFind);
bool SeqStrContainsI(SeqStrings strs, Str toFind);
Str SeqStrByIndex(SeqStrings strs, int idx);
int SeqStrCount(SeqStrings strs);
void StrLowerAscii(char* s);

// The value of the ASCII hex digit `c` (0-9, a-f, A-F), or -1 for any other
// byte.
constexpr int HexDigitValue(char c) {
    return c >= '0' && c <= '9'   ? c - '0'
           : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                  : -1;
}

// The `n` bytes at `bytes` as 2n lowercase hex digits into `out`, which is
// not NUL-terminated.
void HexEncode(const void* bytes, int n, char* out);

// The digits of a hex colour (what follows the `#`): 3, 4, 6 or 8 hex digits
// as 0xRRGGBBAA, the way `gpui::Rgba::try_from(&str)` reads them — a short
// form doubles each digit, and a form without alpha is opaque. False for any
// other length or a byte that is not a hex digit; a caller that accepts
// fewer forms checks the length first.
bool ParseHexRgba(Str digits, uint32_t* rgba);

// `s` with every `%XX` (two hex digits) replaced by the byte it names, into
// `out`, which has room for len(s) bytes — decoding never grows. A `%` not
// followed by two hex digits is kept as it is. Returns the decoded length;
// nothing is NUL-terminated and nothing is checked for being UTF-8. `out` may
// be `s.s` itself: a byte is never written ahead of the ones still to read.
int PercentDecode(Str s, char* out);

// ─── UTF-8 ───

// Rust's `char::is_whitespace`: the Unicode White_Space property — the ASCII
// kind (tab through carriage return, space), NEL, NBSP, the ogham mark, the
// en through hair spaces, the line and paragraph separators, the narrow
// no-break, medium mathematical and ideographic spaces.
constexpr bool IsUnicodeWhitespace(uint32_t cp) {
    return (cp >= 0x09 && cp <= 0x0D) || cp == 0x20 || cp == 0x85 ||
           cp == 0xA0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) ||
           cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x205F ||
           cp == 0x3000;
}

// `cp` as UTF-8 into `out`, which has room for 4 bytes; returns how many it
// took. Nothing is checked: a surrogate is encoded by the same bit pattern as
// any other code point, so a caller that must refuse one (or a value past
// U+10FFFF) does so first.
int Utf8Encode(char* out, uint32_t cp);
// How many bytes the UTF-8 sequence that `lead` starts says it takes: 1 for
// ASCII, 2-4 by the lead's high bits, and 1 for a byte that leads nothing
// (a continuation byte, 0xF8 and up). Only the lead is looked at.
constexpr int Utf8LeadLen(uint8_t lead) {
    return (lead & 0xE0) == 0xC0   ? 2
           : (lead & 0xF0) == 0xE0 ? 3
           : (lead & 0xF8) == 0xF0 ? 4
                                   : 1;
}
// The code point at byte `i` of `s` and how many bytes it took. A byte that
// is not valid UTF-8 there — a stray continuation byte, an invalid lead, a
// sequence cut short by the end or by a byte that does not continue it —
// counts as one character of its own value, so a scan always advances.
int Utf8At(Str s, int i, uint32_t* out);
// Where the character before `i` starts.
int Utf8Prev(Str s, int i);
// Strict UTF-8 (the WHATWG decoder's byte ranges, Rust's `str::from_utf8`):
// no overlong form, no surrogate, nothing past U+10FFFF. At `b[0..avail)`,
// returns the length of the well-formed sequence `b` starts and its code
// point in `*cp` (may be null); 0 when `b[0]` cannot lead a sequence or a
// later byte breaks it; -1 when every byte present is right but the sequence
// runs past `avail` — a tail the next chunk may complete.
int Utf8StrictAt(const uint8_t* b, int avail, uint32_t* cp);
// Rust's `str::is_char_boundary`: `i` is 0, the end, or a byte that is not a
// UTF-8 continuation byte. Out of range is false.
bool Utf8IsCharBoundary(Str s, int i);
// How many characters the UTF-8 in `s` holds: one per byte that is not a
// continuation byte, which is Rust's `chars().count()` on valid UTF-8.
int Utf8CharCount(Str s);

// The value of the HTML named character reference `name` (without the `&`
// and `;`, matched case-sensitively against WHATWG's 2125 names) as UTF-8,
// NUL-terminated, in a static table; an empty Str (null `s`) when there is
// no such name.
Str HtmlNamedCharRef(Str name);
// The table HtmlNamedCharRef searches, entry by entry in its (sorted) order,
// for a test to walk: how many entries, and the name and value of entry `i`.
int HtmlNamedCharRefCount();
void HtmlNamedCharRefAt(int i, Str* name, Str* value);

struct StrBuilder : Vec<char> {
    Arena* a = nullptr;

    explicit StrBuilder(Arena* arena = nullptr) : a(arena) {}

    void Reset(Str s = {});
    bool Reserve(int cap);
    bool AppendChar(char c);
    bool Append(Str src);
    // `cp` as UTF-8 (see Utf8Encode).
    bool AppendUtf8(uint32_t cp);
    char RemoveAt(int idx, int count = 1);
    char RemoveLast();
    Str TakeStr();
    char LastChar() const;
};

// `value` into `out` with `&` and `<` written as character references, and
// `>` and `"` too when asked: HTML text escapes `>`, an attribute value `"`,
// and XML both.
void AppendHtmlEscaped(StrBuilder& out, Str value, bool escapeGt,
                       bool escapeQuote);

// Lend b a buffer to start in. One byte is held back for the NUL; growing
// past it allocates and copies, leaving the caller's storage alone.
void StrBuilderUseExternalBuffer(StrBuilder& b, Str buf);

struct FmtArg {
    enum class Kind : uint8_t {
        Char,
        Int,
        Ptr,
        Float,
        Double,
        Str,
        RawStr,
        Any,
        None,
    };

    Kind t{Kind::None};
    union {
        Str str;
        char c;
        int64_t i;
        float f;
        double d;
        const void* ptr;
    };

    FmtArg() : i{0} {}
    explicit FmtArg(char c_) : t{Kind::Char}, c{c_} {}
    explicit FmtArg(int arg) : t{Kind::Int}, i{(int64_t)arg} {}
    explicit FmtArg(unsigned int arg) : t{Kind::Int}, i{(int64_t)arg} {}
    explicit FmtArg(long arg) : t{Kind::Int}, i{(int64_t)arg} {}
    explicit FmtArg(unsigned long arg) : t{Kind::Int}, i{(int64_t)arg} {}
    explicit FmtArg(long long arg) : t{Kind::Int}, i{(int64_t)arg} {}
    explicit FmtArg(unsigned long long arg) : t{Kind::Int}, i{(int64_t)arg} {}
    explicit FmtArg(float f_) : t{Kind::Float}, f{f_} {}
    explicit FmtArg(double d_) : t{Kind::Double}, d{d_} {}
    explicit FmtArg(Str arg) : t{Kind::Str}, str{arg} {}
    explicit FmtArg(const void* p) : t{Kind::Ptr}, ptr{p} {}
    FmtArg(char*) = delete;
    FmtArg(const char*) = delete;
    FmtArg(wchar_t*) = delete;
    FmtArg(const wchar_t*) = delete;
};

TempStr FormatTempArgs(const char* fmt, const FmtArg** args, int nArgs);

inline TempStr FormatTemp(const char* fmt) {
    return FormatTempArgs(fmt, nullptr, 0);
}

template <typename... TArgs>
TempStr FormatTemp(const char* fmt, const TArgs&... args) {
    const FmtArg argv[] = {FmtArg(args)...};
    const FmtArg* argp[sizeof...(TArgs)];
    int n = (int)sizeof...(TArgs);
    for (int i = 0; i < n; i++) {
        argp[i] = &argv[i];
    }
    return FormatTempArgs(fmt, argp, n);
}

template <typename... TArgs>
inline TempStr fmt(const char* format, const TArgs&... args) {
    return FormatTemp(format, args...);
}

template <typename... TArgs>
inline void logf(const char* format, const TArgs&... args) {
    log(FormatTemp(format, args...));
}
} // namespace base
#endif // BASE_H_
