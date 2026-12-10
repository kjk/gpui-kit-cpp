#include "gpui/assets.h"

#include "base.h"

#include <stdio.h>

namespace gpui {

static const int kMaxRoots = 12;
static char gRoots[kMaxRoots][kMaxPath];
static int gRootN = 0;

struct RegisteredAssetSource {
    int id = 0;
    void* user = nullptr;
    AssetLoadFn load = nullptr;
    AssetExistsFn exists = nullptr;
};

static RegisteredAssetSource gSources[kMaxRoots];
static int gSourceN = 0;
static int gNextSource = 1;

void AssetsClear() {
    gRootN = 0;
    gSourceN = 0;
}

static void AddRootRaw(const char* dir) {
    if (!dir || !dir[0] || gRootN >= kMaxRoots) {
        return;
    }
    for (int i = 0; i < gRootN; i++) {
        if (base::StrEqI(Str(gRoots[i]), dir)) {
            return;
        }
    }
    if (!PlatDirExists(dir)) {
        return;
    }
    StrCopyZ(gRoots[gRootN], kMaxPath, dir);
    gRootN++;
}

// How many roots are registered, which is what AppNew asks before it
// supplies a default.
int AssetsRootCount() {
    return gRootN + gSourceN;
}

int AssetsAddSource(void* user, AssetLoadFn load, AssetExistsFn exists) {
    if (!user || !load || gSourceN >= kMaxRoots) return 0;
    int id = gNextSource++;
    if (id <= 0) {
        gNextSource = 2;
        id = 1;
    }
    gSources[gSourceN++] = {id, user, load, exists};
    return id;
}

void AssetsRemoveSource(int id) {
    for (int i = 0; i < gSourceN; i++) {
        if (gSources[i].id != id) continue;
        for (int j = i + 1; j < gSourceN; j++) gSources[j - 1] = gSources[j];
        gSourceN--;
        return;
    }
}

void AssetsAddRoot(Str dir) {
    if (!dir.s || len(dir) <= 0) {
        return;
    }
    int n = len(dir) < kMaxPath - 1 ? len(dir) : kMaxPath - 1;
    TempStr path = StrDupTemp(Str(dir.s, n));
    AddRootRaw(path.s);
}

static TempStr JoinPathTemp(Str a, Str b) {
    if (!a) return StrDupTemp(b);
    if (!b) return StrDupTemp(a);
    return fmt("%s%c%s", a, base::PlatPathSep(), b);
}

static void ParentDir(Str* path) {
    while (len(path) > 0 &&
           (path->s[len(path) - 1] == '\\' || path->s[len(path) - 1] == '/')) {
        path->s[--path->len] = 0;
    }
    while (len(path) > 0 && path->s[len(path) - 1] != '\\' &&
           path->s[len(path) - 1] != '/') {
        path->s[--path->len] = 0;
    }
    while (len(path) > 0 &&
           (path->s[len(path) - 1] == '\\' || path->s[len(path) - 1] == '/')) {
        path->s[--path->len] = 0;
    }
}

// Asset paths are written with forward slashes; rewrite them to whatever the
// OS wants.
static void ToNativeSep(Str s) {
    for (int i = 0; i < len(s); i++) {
        if (s.s[i] == '/' || s.s[i] == '\\') {
            s.s[i] = base::PlatPathSep();
        }
    }
}

void AssetsAddDefaultRoots(Str exampleName) {
    TempStr cwd = AllocStrTemp(kMaxPath - 1);
    cwd.s[0] = 0;
    PlatGetCwd(cwd.s, len(cwd) + 1);
    cwd.len = (int)strlen(cwd.s);

    TempStr exe = AllocStrTemp(kMaxPath - 1);
    exe.s[0] = 0;
    PlatGetExeDir(exe.s, len(exe) + 1);
    exe.len = (int)strlen(exe.s);

    TempStr sub = exampleName
                      ? fmt("assets%c%s", base::PlatPathSep(), exampleName)
                      : StrDupTemp(StrL("assets"));

    TempStr path = JoinPathTemp(cwd, sub);
    AddRootRaw(path.s);
    path = JoinPathTemp(exe, sub);
    AddRootRaw(path.s);

    // Walk parents of cwd and exe looking for assets/<name>
    for (int src = 0; src < 2; src++) {
        TempStr walk = StrDupTemp(src == 0 ? cwd : exe);
        for (int up = 0; up < 6; up++) {
            path = JoinPathTemp(walk, sub);
            AddRootRaw(path.s);
            if (exampleName.s) {
                // rust layout: examples/app_assets/assets
                TempStr rust = fmt("examples%c%s%cassets", base::PlatPathSep(),
                                   exampleName, base::PlatPathSep());
                path = JoinPathTemp(walk, rust);
                AddRootRaw(path.s);
                rust =
                    fmt(".work%cgpui-component%cexamples%c%s%cassets",
                        base::PlatPathSep(), base::PlatPathSep(),
                        base::PlatPathSep(), exampleName, base::PlatPathSep());
                path = JoinPathTemp(walk, rust);
                AddRootRaw(path.s);
            }
            // The pinned Rust clone itself, which is where a folder that
            // belongs to no one example lives — `themes/`, the theme files
            // the registry reads.
            TempStr work = fmt(".work%cgpui-component", base::PlatPathSep());
            path = JoinPathTemp(walk, work);
            AddRootRaw(path.s);
            TempStr prev = StrDupTemp(walk);
            ParentDir(&walk);
            if (!walk || base::StrEqI(prev, walk)) {
                break;
            }
        }
    }
}

static bool ReadFileAll(Str path, Vec<uint8_t>* out, int maxBytes) {
    FILE* f = PlatFileOpenRegular(path);
    if (!f) {
        return false;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return false;
    }
    long size = ftell(f);
    if (size < 0 || size > maxBytes) {
        fclose(f);
        return false;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return false;
    }
    VecReset(*out);
    int initial = (int)size;
    bool ok = true;
    if (initial > 0) {
        uint8_t* buf = VecAppendBlanks(*out, initial);
        ok = buf && fread(buf, 1, (size_t)initial, f) == (size_t)initial;
    }
    // The file may grow during the read. Reject it as soon as the first byte
    // beyond the limit is observed.
    uint8_t tail[4096];
    while (ok && !feof(f)) {
        int room = maxBytes - len(*out);
        int got = (int)fread(tail, 1, (size_t)std::min(room + 1, 4096), f);
        if (got > room || ferror(f)) {
            ok = false;
        } else if (got > 0) {
            uint8_t* dst = VecAppendBlanks(*out, got);
            if (dst) memcpy(dst, tail, (size_t)got);
            ok = dst != nullptr;
        }
    }
    fclose(f);
    if (!ok) VecReset(*out);
    return ok;
}

bool AssetsFindDir(Str relDir, char* out, int cap) {
    if (!relDir.s || len(relDir) <= 0 || !out || cap <= 0) {
        return false;
    }
    int n = len(relDir) < kMaxPath - 1 ? len(relDir) : kMaxPath - 1;
    TempStr rel = StrDupTemp(Str(relDir.s, n));
    ToNativeSep(rel);

    for (int i = 0; i < gRootN; i++) {
        TempStr full = JoinPathTemp(Str(gRoots[i]), rel);
        if (PlatDirExists(full.s)) {
            StrCopyZ(out, cap, full.s);
            return true;
        }
    }
    return false;
}

// relPath as a root-relative path in the OS's own separators, cut to fit
// kMaxPath.
static TempStr AssetRelPathTemp(Str relPath) {
    int n = len(relPath) < kMaxPath - 1 ? len(relPath) : kMaxPath - 1;
    TempStr rel = StrDupTemp(Str(relPath.s, n));
    ToNativeSep(rel);
    return rel;
}

static bool LoadAsset(Str relPath, Vec<uint8_t>* out, int maxFileBytes) {
    if (!relPath.s || len(relPath) <= 0 || !out) {
        return false;
    }
    for (int i = gSourceN - 1; i >= 0; i--)
        if (gSources[i].load(gSources[i].user, relPath, out)) return true;

    TempStr rel = AssetRelPathTemp(relPath);

    for (int i = 0; i < gRootN; i++) {
        TempStr full = JoinPathTemp(Str(gRoots[i]), rel);
        if (ReadFileAll(full, out, maxFileBytes)) {
            return true;
        }
    }
    return false;
}

bool AssetsLoad(Str relPath, Vec<uint8_t>* out) {
    return LoadAsset(relPath, out, 8 * 1024 * 1024);
}

bool AssetsLoadImage(Str relPath, Vec<uint8_t>* out) {
    // Official GPUI 0.3.0 caps file-backed images, but embedded sources are
    // still supplied by the application's asset loader.
    return LoadAsset(relPath, out, 128 * 1024 * 1024);
}

TempStr AssetsLoadTextTemp(Str relPath) {
    Vec<uint8_t> buf;
    if (!AssetsLoad(relPath, &buf) || len(buf) <= 0) {
        return {};
    }
    Str s = AllocStrTemp(len(buf));
    if (!s.s) {
        return {};
    }
    memcpy(s.s, buf.els, (size_t)len(buf));
    s.s[len(buf)] = 0;
    return s;
}

// Whether a root has the file, asked without reading it. This used to be
// AssetsLoad into a throwaway buffer, which meant an fopen and a full read
// per candidate path; the image layout asks it several times per picture per
// measure pass, so it was the single biggest thing in the story's layout.
bool AssetsExists(Str relPath) {
    if (!relPath.s || len(relPath) <= 0) {
        return false;
    }
    for (int i = gSourceN - 1; i >= 0; i--)
        if (gSources[i].exists && gSources[i].exists(gSources[i].user, relPath))
            return true;

    TempStr rel = AssetRelPathTemp(relPath);

    for (int i = 0; i < gRootN; i++) {
        TempStr full = JoinPathTemp(Str(gRoots[i]), rel);
        if (PlatFileExists(full.s)) {
            return true;
        }
    }
    return false;
}
} // namespace gpui
