/* Windows half of the Base platform layer: virtual memory, UTF-16
   conversion and the case-insensitive CRT string calls. */

#include "base.h"

#include <io.h>
#include <psapi.h>

namespace base {

uint64_t PlatPageSize() {
    static uint64_t pageSize = 0;
    if (pageSize == 0) {
        SYSTEM_INFO info = {};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
    }
    return pageSize;
}

uint64_t PlatLargePageSize() {
    static uint64_t largePageSize = 0;
    if (largePageSize == 0) {
        SIZE_T size = GetLargePageMinimum();
        largePageSize = size ? (uint64_t)size : PlatPageSize();
    }
    return largePageSize;
}

bool PlatMemCommitPages(void* base, uint64_t size, bool largePages) {
    DWORD flags = MEM_COMMIT;
    if (largePages) {
        flags |= MEM_LARGE_PAGES;
    }
    return VirtualAlloc(base, (SIZE_T)size, flags, PAGE_READWRITE) != nullptr;
}

void* PlatMemReserve(uint64_t size) {
    return VirtualAlloc(nullptr, (SIZE_T)size, MEM_RESERVE, PAGE_READWRITE);
}

void* PlatMemReserveCommit(uint64_t size, bool largePages) {
    DWORD flags = MEM_RESERVE | MEM_COMMIT;
    if (largePages) {
        flags |= MEM_LARGE_PAGES;
    }
    return VirtualAlloc(nullptr, (SIZE_T)size, flags, PAGE_READWRITE);
}

void PlatMemRelease(void* base, uint64_t size) {
    (void)size;
    VirtualFree(base, 0, MEM_RELEASE);
}

int StrCmpI(const char* a, const char* b) {
    return _stricmp(a ? a : "", b ? b : "");
}

int StrCmpNI(const char* a, const char* b, int n) {
    if (n <= 0) {
        return 0;
    }
    return _strnicmp(a ? a : "", b ? b : "", (size_t)n);
}

WCHAR* ToCWstrTemp(Str s) {
    Arena* arena = GetTempArena();
    int n = 0;
    if (s.s && len(s) > 0) {
        n = MultiByteToWideChar(CP_UTF8, 0, s.s, len(s), nullptr, 0);
        if (n < 0) {
            n = 0;
        }
    }
    auto res = (WCHAR*)arena->Push((uint64_t)(n + 1) * sizeof(WCHAR),
                                   alignof(WCHAR), false);
    if (n > 0) {
        MultiByteToWideChar(CP_UTF8, 0, s.s, len(s), res, n);
    }
    res[n] = 0;
    return res;
}

// UTF-16 to UTF-8 into a caller's buffer, NUL-terminated. False (and an
// empty `out`) when it does not fit.
static bool WideToUtf8Buf(const WCHAR* text, int wlen, char* out, int cap) {
    out[0] = 0;
    int n = WideCharToMultiByte(CP_UTF8, 0, text, wlen, nullptr, 0, nullptr,
                                nullptr);
    if (n <= 0 || n >= cap) {
        return false;
    }
    WideCharToMultiByte(CP_UTF8, 0, text, wlen, out, cap - 1, nullptr, nullptr);
    out[n] = 0;
    return true;
}

FILE* PlatFileOpen(Str path, const char* mode) {
    if (!path.s || len(path) <= 0 || !mode) {
        return nullptr;
    }
    WCHAR wmode[8] = {};
    for (int i = 0; mode[i] && i < 7; i++) {
        wmode[i] = (WCHAR)(unsigned char)mode[i];
    }
    return _wfopen(ToCWstrTemp(path), wmode);
}

FILE* PlatFileOpenRegular(Str path) {
    if (len(path) <= 0 || !PlatFileIsRegular(StrDupTemp(path).s)) {
        return nullptr;
    }
    FILE* file = PlatFileOpen(path, "rb");
    if (file &&
        GetFileType((HANDLE)_get_osfhandle(_fileno(file))) != FILE_TYPE_DISK) {
        fclose(file);
        return nullptr;
    }
    return file;
}

bool PlatFileRemove(Str path) {
    return path.s && len(path) > 0 && _wremove(ToCWstrTemp(path)) == 0;
}

bool PlatFileRename(Str from, Str to) {
    if (!from.s || !to.s || len(from) <= 0 || len(to) <= 0) {
        return false;
    }
    return _wrename(ToCWstrTemp(from), ToCWstrTemp(to)) == 0;
}

bool PlatDirExists(const char* path) {
    if (!path || !path[0]) {
        return false;
    }
    DWORD attr = GetFileAttributesW(ToCWstrTemp(Str(path)));
    return attr != INVALID_FILE_ATTRIBUTES &&
           (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool PlatFileExists(const char* path) {
    if (!path || !path[0]) {
        return false;
    }
    DWORD attr = GetFileAttributesW(ToCWstrTemp(Str(path)));
    return attr != INVALID_FILE_ATTRIBUTES &&
           (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool PlatFileIsRegular(const char* path) {
    return PlatFileExists(path);
}

void PlatGetCwd(char* out, int cap) {
    if (!out || cap <= 0) {
        return;
    }
    out[0] = 0;
    WCHAR wide[kMaxPath] = {};
    DWORD n = GetCurrentDirectoryW(kMaxPath, wide);
    if (n > 0 && n < kMaxPath) {
        WideToUtf8Buf(wide, (int)n, out, cap);
    }
}

bool PlatCanonicalPath(const char* path, char* out, int cap) {
    if (!path || !path[0] || !out || cap <= 0) {
        return false;
    }
    out[0] = 0;
    HANDLE file = CreateFileW(
        ToCWstrTemp(Str(path)), 0,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    WCHAR wide[kMaxPath] = {};
    DWORD n = GetFinalPathNameByHandleW(file, wide, kMaxPath,
                                        FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    CloseHandle(file);
    if (n == 0 || n >= kMaxPath) {
        return false;
    }
    const WCHAR* start = wide;
    int prefixBytes = 0;
    if (n >= 8 && wide[0] == L'\\' && wide[1] == L'\\' && wide[2] == L'?' &&
        wide[3] == L'\\' && wide[4] == L'U' && wide[5] == L'N' &&
        wide[6] == L'C' && wide[7] == L'\\') {
        start += 8;
        n -= 8;
        prefixBytes = 2;
    } else if (n >= 4 && wide[0] == L'\\' && wide[1] == L'\\' &&
               wide[2] == L'?' && wide[3] == L'\\') {
        start += 4;
        n -= 4;
    }
    int bytes = WideCharToMultiByte(CP_UTF8, 0, start, (int)n, nullptr, 0,
                                    nullptr, nullptr);
    if (bytes <= 0 || bytes + prefixBytes >= cap) {
        return false;
    }
    if (prefixBytes) {
        out[0] = '/';
        out[1] = '/';
    }
    WideCharToMultiByte(CP_UTF8, 0, start, (int)n, out + prefixBytes,
                        cap - prefixBytes - 1, nullptr, nullptr);
    bytes += prefixBytes;
    out[bytes] = 0;
    for (int i = 0; i < bytes; i++) {
        if (out[i] == '\\') {
            out[i] = '/';
        }
    }
    return true;
}

// kPlatFacts.exePath.
static bool ExePath(char* out, int cap) {
    WCHAR wide[kMaxPath] = {};
    DWORD wn = GetModuleFileNameW(nullptr, wide, kMaxPath);
    if (wn == 0 || wn >= kMaxPath || !WideToUtf8Buf(wide, (int)wn, out, cap)) {
        out[0] = 0;
        return false;
    }
    // '/' separators, as PlatFileOpen and the rest of base expect. Rust keeps
    // the native separator; nothing compares the text of this path.
    for (int i = 0; out[i]; i++) {
        if (out[i] == '\\') out[i] = '/';
    }
    return true;
}

void PlatGetExeDir(char* out, int cap) {
    PlatExeDirFromExePath(out, cap);
}

bool PlatFileIsExecutable(const char* path) {
    (void)path;
    return false;
}

bool PlatMakeExecutable(const char* path) {
    (void)path;
    return true;
}

static char* WideToUtf8Alloc(const WCHAR* text, int wlen) {
    if (!text) return nullptr;
    if (wlen < 0) wlen = (int)wcslen(text);
    int bytes = wlen == 0
                    ? 0
                    : WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text,
                                          wlen, nullptr, 0, nullptr, nullptr);
    if (wlen != 0 && bytes <= 0) return nullptr;
    char* out = (char*)malloc((size_t)bytes + 1);
    if (!out) return nullptr;
    if (bytes > 0) {
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, wlen, out,
                            bytes, nullptr, nullptr);
    }
    out[bytes] = 0;
    return out;
}

bool PlatVisitEnv(void (*visit)(Str name, Str value, void* user), void* user) {
    if (!visit) return false;
    LPWCH block = GetEnvironmentStringsW();
    if (!block) return false;
    for (WCHAR* at = block; *at;) {
        int n = (int)wcslen(at);
        WCHAR* eq = wcschr(at, L'=');
        // `=C:=C:\` is a hidden drive mapping, not a variable.
        if (eq && eq != at && at[0] != L'=') {
            char* name = WideToUtf8Alloc(at, (int)(eq - at));
            char* value = WideToUtf8Alloc(eq + 1, -1);
            if (name && value && name[0]) visit(Str(name), Str(value), user);
            free(name);
            free(value);
        }
        at += n + 1;
    }
    FreeEnvironmentStringsW(block);
    return true;
}

int PlatListDir(const char* dir, DirEntry* out, int max, bool* failed) {
    if (failed) *failed = true;
    if (!dir || !out || max <= 0) {
        return 0;
    }
    TempStr pattern = fmt("%s\\*", Str(dir));
    WIN32_FIND_DATAW fd = {};
    HANDLE h = FindFirstFileW(ToCWstrTemp(pattern), &fd);
    if (h == INVALID_HANDLE_VALUE) {
        if (failed && GetLastError() == ERROR_FILE_NOT_FOUND &&
            PlatDirExists(dir)) {
            *failed = false;
        }
        return 0;
    }
    int n = 0;
    do {
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == 0 ||
             (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) {
            continue;
        }
        DirEntry& e = out[n];
        int got = WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, e.name,
                                      (int)sizeof(e.name), nullptr, nullptr);
        if (got <= 0) {
            continue;
        }
        e.isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        e.isFile = !e.isDir;
        e.isSymlink = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        e.size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        e.modified = ((uint64_t)fd.ftLastWriteTime.dwHighDateTime << 32) |
                     fd.ftLastWriteTime.dwLowDateTime;
        n++;
    } while (n < max && FindNextFileW(h, &fd));
    if (failed) *failed = n < max && GetLastError() != ERROR_NO_MORE_FILES;
    FindClose(h);
    return n;
}

int PlatCoreCount() {
    SYSTEM_INFO si = {};
    GetSystemInfo(&si);
    return si.dwNumberOfProcessors > 0 ? (int)si.dwNumberOfProcessors : 1;
}

bool PlatSelfUsage(uint64_t* cpu100ns, uint64_t* memBytes) {
    HANDLE self = GetCurrentProcess();
    FILETIME creation = {}, exit = {}, kernel = {}, user = {};
    if (!GetProcessTimes(self, &creation, &exit, &kernel, &user)) {
        return false;
    }
    ULARGE_INTEGER k = {}, u = {};
    k.LowPart = kernel.dwLowDateTime;
    k.HighPart = kernel.dwHighDateTime;
    u.LowPart = user.dwLowDateTime;
    u.HighPart = user.dwHighDateTime;
    if (cpu100ns) {
        *cpu100ns = k.QuadPart + u.QuadPart;
    }
    PROCESS_MEMORY_COUNTERS mem = {};
    mem.cb = sizeof(mem);
    if (!GetProcessMemoryInfo(self, &mem, sizeof(mem))) {
        return false;
    }
    if (memBytes) {
        *memBytes = (uint64_t)mem.WorkingSetSize;
    }
    return true;
}
// ─── threads ─────────────────────────────────────────────────────────────

// CreateThread rather than _beginthreadex: nothing a worker here runs touches
// the CRT state that _beginthreadex exists to set up, and the static CRT is
// happy either way.
static DWORD WINAPI ThreadMain(LPVOID arg) {
    auto* call = (Func0*)arg;
    call->Call();
    free(call);
    // The temp arena is thread_local; nothing else frees this thread's.
    DestroyTempArena();
    return 0;
}

bool PlatThreadRun(Func0 f) {
    auto* call = (Func0*)calloc(1, sizeof(Func0));
    if (!call) {
        return false;
    }
    *call = f;
    HANDLE h = CreateThread(nullptr, 0, ThreadMain, call, 0, nullptr);
    if (!h) {
        free(call);
        return false;
    }
    // Nothing joins a worker, so the handle is dropped here rather than kept.
    CloseHandle(h);
    return true;
}

uint64_t PlatThreadId() {
    return (uint64_t)GetCurrentThreadId();
}

uint64_t PlatProcessId() {
    return (uint64_t)GetCurrentProcessId();
}

void PlatSleepMs(int ms) {
    Sleep((DWORD)(ms < 0 ? 0 : ms));
}

const PlatFacts kPlatFacts = {
    .pathSep = '\\',
    .pathsCaseFold = true,
    .isWindows = true,
    .monoFontName = "Consolas",
    .monoFontAlternates = {"Cascadia Mono", "Courier New"},
    .shellDataDir = "\\AppData\\Roaming",
    .shellPlatformName = "windows",
    .exePath = ExePath,
};

} // namespace base
