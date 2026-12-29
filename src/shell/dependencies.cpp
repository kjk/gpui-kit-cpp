#include "shell/dependencies.h"

#include "base/json.h"
#include "shell/common.h"
#include "shell/error.h"
#include "shell/process.h"
#include "shell/standard.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace gpui::shell {

static bool IsSeparator(char c) {
    return c == '/' || c == '\\';
}

static bool PathEq(Str a, Str b) {
    if (len(a) != len(b)) return false;
    if (!base::PlatPathsCaseFold()) return StrEq(a, b);
    for (int i = 0; i < len(a); i++) {
        char ca = a.s[i];
        char cb = b.s[i];
        if (IsSeparator(ca) && IsSeparator(cb)) continue;
        if (tolower((unsigned char)ca) != tolower((unsigned char)cb))
            return false;
    }
    return true;
}

// A path prefix test that also refuses `<root>x`.
static bool WithinPath(Str root, Str path) {
    if (!root || !path || len(path) < len(root)) return false;
    if (!base::PlatPathsCaseFold()) {
        if (!StrEq(root, Str(path.s, len(root)))) return false;
    } else {
        for (int i = 0; i < len(root); i++) {
            char a = root.s[i];
            char b = path.s[i];
            if (IsSeparator(a) && IsSeparator(b)) continue;
            if (tolower((unsigned char)a) != tolower((unsigned char)b))
                return false;
        }
    }
    return len(path) == len(root) || IsSeparator(path.s[len(root)]);
}

static Str Canonical(Str path) {
    if (!path || len(path) >= kMaxPath) return {};
    TempStr input = StrDupTemp(path);
    TempStr output = AllocStrTemp(kMaxPath - 1);
    if (!PlatCanonicalPath(input.s, output.s, len(output) + 1)) return {};
    return StrDup(Str(output.s));
}

// --- the cache root ----------------------------------------------------

Str GitDependencyCacheRoot(Str home) {
    Str shell = PathJoin(home, StrL(".gpui-shell"));
    Str cache = PathJoin(shell, StrL("cache"));
    Str result = PathJoin(cache, StrL("dependencies"));
    StrFree(shell);
    StrFree(cache);
    return result;
}

bool GitDependencyUserCacheRoot(Str home, Str userProfile, Str* out,
                                Str* error) {
    if (out) *out = {};
    Str selected = {};
    Str variable = {};
    if (home && len(home) > 0) {
        selected = home;
        variable = StrL("HOME");
    } else if (userProfile && len(userProfile) > 0) {
        selected = userProfile;
        variable = StrL("USERPROFILE");
    } else {
        ErrorOutSet(error,
                    StrL("cannot locate the Git dependency cache: HOME or "
                         "USERPROFILE must name an absolute user directory"));
        return false;
    }
    if (!PathIsAbsolute(selected)) {
        ErrorOutSet(error,
                    fmt("cannot locate the Git dependency cache: %s must "
                        "be an absolute path, got `%s`",
                        variable, selected));
        return false;
    }
    if (out) *out = GitDependencyCacheRoot(selected);
    return true;
}

bool GitDependencyCacheFromEnvironment(Str shellHome, Str home, Str userProfile,
                                       Str* out, Str* error) {
    if (out) *out = {};
    if (shellHome && len(shellHome) > 0) {
        if (!PathIsAbsolute(shellHome)) {
            ErrorOutSet(
                error, fmt("cannot locate the Git dependency cache: "
                           "GPUI_SHELL_HOME must be an absolute path, got `%s`",
                           shellHome));
            return false;
        }
        Str cache = PathJoin(shellHome, StrL("cache"));
        if (out) *out = PathJoin(cache, StrL("dependencies"));
        StrFree(cache);
        return true;
    }
    return GitDependencyUserCacheRoot(home, userProfile, out, error);
}

// `digest(&[("git", url)])`.
static void AppendLengthLe(Vec<uint8_t>* out, int value) {
    uint64_t length = (uint64_t)value;
    for (int i = 0; i < 8; i++) {
        VecAppend(*out, (uint8_t)((length >> (i * 8)) & 0xff));
    }
}

Str GitDependencyRemoteKey(Str git) {
    Vec<uint8_t> input;
    Str kind = StrL("git");
    AppendLengthLe(&input, len(kind));
    memcpy(VecAppendBlanks(input, len(kind)), kind.s, (size_t)len(kind));
    AppendLengthLe(&input, len(git));
    if (len(git) > 0)
        memcpy(VecAppendBlanks(input, len(git)), git.s, (size_t)len(git));
    uint8_t digest[32];
    Sha256(Str((const char*)input.els, len(input)), digest);
    VecReset(input);
    TempStr hex = AllocStrTemp(64);
    HexEncode(digest, 32, hex.s);
    return StrDup(hex);
}

static Mutex gTemporaryMutex;
static uint64_t gTemporaryNext = 1;

// `temporary_path`: unique per process and per call, so two publishers never
// build in the same directory.
static Str TemporaryPath(Str parent, Str label) {
    gTemporaryMutex.Lock();
    uint64_t next = gTemporaryNext++;
    gTemporaryMutex.Unlock();
    Str name =
        StrDup(fmt(".%s.tmp-%u-%llu", label, (unsigned)DependencyProcessId(),
                   (unsigned long long)next));
    Str result = PathJoin(parent, name);
    StrFree(name);
    return result;
}

// --- running git -------------------------------------------------------

// `git_command` plus `run_command`. Non-interactive, bounded by the process
// runner's own 30 second ceiling, and reaching nothing but the executable the
// host already has.
static bool RunGit(Str name, Str operation, const Str* args, int count,
                   Str workingDirectory, ProcessOutput* output, Str* error) {
    Str environment[2] = {StrL("GIT_TERMINAL_PROMPT=0"),
                          StrL("GCM_INTERACTIVE=Never")};
    ProcessOptions options;
    options.workingDirectory = workingDirectory;
    options.environment = environment;
    options.environmentCount = 2;
    options.inheritEnvironment = true;
    // The Rust passes no config. A checkout is the cache root, a 64 character
    // key, a 40 character commit and then Git's own tree, which passes
    // Windows' 260 characters under a home directory of ordinary length. Git
    // for Windows goes beyond them only when told to, up to a root of about 85;
    // elsewhere the key is unknown and ignored.
    const int kMaxGitArgs = 16;
    Str full[kMaxGitArgs] = {StrL("-c"), StrL("core.longpaths=true")};
    if (count + 2 > kMaxGitArgs) {
        ErrorOutSet(error, StrL("too many Git arguments"));
        return false;
    }
    for (int i = 0; i < count; i++) full[i + 2] = args[i];
    Str failure = {};
    ProcessOutput result;
    bool ok = ProcessRunBounded(StrL("git"), full, count + 2, nullptr, &result,
                                &failure, &options);
    if (!ok) {
        ErrorOutSet(error, fmt("could not %s Git dependency `%s`: %s",
                               operation, name, failure));
        StrFree(failure);
        result.Free();
        return false;
    }
    StrFree(failure);
    if (result.code != 0) {
        ErrorOutSet(error, fmt("could not %s Git dependency `%s`: %s",
                               operation, name, TrimAscii(result.err)));
        result.Free();
        return false;
    }
    if (output)
        *output = result;
    else
        result.Free();
    return true;
}

// `configured_origin`: `--null` so exactly one URL has to come back.
static Str ConfiguredOrigin(Str name, Str mirror, Str* error) {
    Str args[4] = {StrL("config"), StrL("--null"), StrL("--get-all"),
                   StrL("remote.origin.url")};
    ProcessOutput output;
    if (!RunGit(name, StrL("inspect cached origin"), args, 4, mirror, &output,
                error))
        return {};
    Str text = output.out;
    if (len(text) == 0 || text.s[len(text) - 1] != 0) {
        ErrorOutSet(error, fmt("Git dependency `%s` cache origin config is "
                               "malformed; remove %s and retry",
                               name, mirror));
        output.Free();
        return {};
    }
    Str origin(text.s, len(text) - 1);
    bool embedded = false;
    for (int i = 0; i < len(origin); i++)
        if (origin.s[i] == 0) embedded = true;
    if (len(origin) == 0 || embedded) {
        ErrorOutSet(error,
                    fmt("Git dependency `%s` cache origin config must "
                        "contain exactly one non-empty URL; remove %s and "
                        "retry",
                        name, mirror));
        output.Free();
        return {};
    }
    Str result = StrDup(origin);
    output.Free();
    return result;
}

// --- the package entry -------------------------------------------------

// `dependency_entry_name`: the manifest names it, or `package.json`'s `main`
// does, or it is `index.js`.
static Str DependencyEntryName(Str name, const GitDependency& dependency,
                               Str root, Str* error) {
    if (!dependency.packageEntry) return StrDup(dependency.entry);
    Str manifestPath = PathJoin(root, StrL("package.json"));
    if (!PlatFileExists(manifestPath.s) && !PlatDirExists(manifestPath.s)) {
        StrFree(manifestPath);
        return StrDup(Str(kGitDependencyDefaultEntry));
    }
    Str canonical = Canonical(manifestPath);
    if (!canonical || !WithinPath(root, canonical) ||
        !PlatFileExists(canonical.s)) {
        ErrorOutSet(error, fmt("Git dependency `%s` package.json is not a file "
                               "inside its checkout",
                               name));
        StrFree(manifestPath);
        StrFree(canonical);
        return {};
    }
    StrFree(manifestPath);
    TempStr source = ReadBoundedFileTemp(canonical, kShellMaxManifestBytes);
    if (!source.s) {
        ErrorOutSet(
            error,
            fmt("reading package.json for Git dependency `%s` failed", name));
        StrFree(canonical);
        return {};
    }
    StrFree(canonical);
    Arena* arena = ArenaNew();
    JsonValue* value = JsonParse(arena, source);
    if (!value) {
        ErrorOutSet(error, fmt("Git dependency `%s` package.json must contain "
                               "valid JSON",
                               name));
        ArenaDelete(arena);
        return {};
    }
    if (value->kind != JsonKind::Object) {
        ErrorOutSet(error,
                    fmt("Git dependency `%s` package.json must contain a "
                        "JSON object",
                        name));
        ArenaDelete(arena);
        return {};
    }
    const JsonValue* main = JsonGet(value, "main");
    if (!main) {
        ArenaDelete(arena);
        return StrDup(Str(kGitDependencyDefaultEntry));
    }
    if (main->kind != JsonKind::String) {
        ErrorOutSet(error,
                    fmt("Git dependency `%s` package.json `main` must be a "
                        "string",
                        name));
        ArenaDelete(arena);
        return {};
    }
    Str entry = StrDup(main->str);
    ArenaDelete(arena);
    bool escapes = len(entry) == 0 || PathIsAbsolute(entry) ||
                   StrContains(entry, StrL("\\")) ||
                   StrContains(entry, StrL(":"));
    int start = 0;
    for (int i = 0; !escapes && i <= len(entry); i++) {
        if (i < len(entry) && entry.s[i] != '/') continue;
        if (i - start == 2 && entry.s[start] == '.' &&
            entry.s[start + 1] == '.')
            escapes = true;
        start = i + 1;
    }
    if (escapes) {
        ErrorOutSet(error,
                    fmt("Git dependency `%s` package.json `main` `%s` must "
                        "be a path inside its checkout",
                        name, entry));
        StrFree(entry);
        return {};
    }
    return entry;
}

// --- the store ---------------------------------------------------------

void MaterializedDependency::Free() {
    StrFree(name);
    StrFree(root);
    StrFree(entry);
    *this = {};
}

const MaterializedDependency* MaterializedDependencies::Find(Str name) const {
    for (int i = 0; i < len(items); i++) {
        if (StrEq(items[i].name, name)) return &items[i];
    }
    return nullptr;
}

bool MaterializedDependencies::CopyFrom(const MaterializedDependencies& other) {
    Free();
    for (int i = 0; i < len(other.items); i++) {
        MaterializedDependency copy;
        copy.name = StrDup(other.items[i].name);
        copy.root = StrDup(other.items[i].root);
        copy.entry = StrDup(other.items[i].entry);
        if (!copy.name.s || !copy.root.s || !copy.entry.s) {
            copy.Free();
            Free();
            return false;
        }
        if (!VecAppend(items, copy)) {
            copy.Free();
            Free();
            return false;
        }
    }
    return true;
}

void MaterializedDependencies::Free() {
    for (int i = 0; i < len(items); i++) items[i].Free();
    VecReset(items);
}

GitDependencyStore::GitDependencyStore() : GitDependencyStore(Str{}) {}

// An empty root is `for_user`: the private cache the environment names.
GitDependencyStore::GitDependencyStore(Str value) {
    if (value) {
        root = StrDup(value);
        return;
    }
    const char* shellHome = getenv("GPUI_SHELL_HOME");
    const char* home = getenv("HOME");
    const char* userProfile = getenv("USERPROFILE");
    GitDependencyCacheFromEnvironment(
        Str(shellHome ? shellHome : ""), Str(home ? home : ""),
        Str(userProfile ? userProfile : ""), &root, &initError);
}

GitDependencyStore::~GitDependencyStore() {
    StrFree(root);
    StrFree(initError);
}

bool GitDependencyStore::Materialize(Str name, const GitDependency& dependency,
                                     MaterializedDependency* out, Str* error) {
    if (out) *out = {};
    if (!IsValid()) {
        ErrorOutSet(error, initError ? initError
                                     : StrL("the Git dependency cache is "
                                            "unavailable"));
        return false;
    }
    if (!DependencyMakeDirectories(root, error)) return false;
    Str remoteKey = GitDependencyRemoteKey(dependency.git);
    Str locks = PathJoin(root, StrL("locks"));
    Str mirrors = PathJoin(root, StrL("mirrors"));
    Str checkoutRoot = PathJoin(root, StrL("checkouts"));
    Str checkouts = PathJoin(checkoutRoot, remoteKey);
    Str lockPath = {};
    Str mirror = {};
    Str configured = {};
    Str reference = {};
    Str commit = {};
    Str checkout = {};
    Str checkoutCanonical = {};
    Str entryName = {};
    Str entryPath = {};
    Str entryCanonical = {};
    DependencyLock lock;
    bool ok = DependencyMakeDirectories(locks, error) &&
              DependencyMakeDirectories(mirrors, error) &&
              DependencyMakeDirectories(checkouts, error);
    if (ok) {
        lockPath = PathJoin(locks, fmt("%s.lock", remoteKey));
        ok = DependencyLockAcquire(lockPath, name, &lock, error);
    }
    if (ok) {
        mirror = PathJoin(mirrors, fmt("%s.git", remoteKey));
        if (!PlatDirExists(mirror.s)) {
            Str temporary = TemporaryPath(mirrors, remoteKey);
            Str args[5] = {StrL("clone"), StrL("--mirror"), StrL("--"),
                           dependency.git, temporary};
            ok = RunGit(name, StrL("clone"), args, 5, {}, nullptr, error);
            if (!ok) {
                DependencyRemoveTree(temporary);
            } else if (!DependencyRenameDirectory(temporary, mirror)) {
                if (PlatDirExists(mirror.s)) {
                    // Another process published it first.
                    DependencyRemoveTree(temporary);
                } else {
                    DependencyRemoveTree(temporary);
                    ErrorOutSet(error, StrL("publishing Git dependency mirror "
                                            "failed"));
                    ok = false;
                }
            }
            StrFree(temporary);
        }
    }
    if (ok) {
        configured = ConfiguredOrigin(name, mirror, error);
        ok = configured.s != nullptr;
    }
    if (ok && !StrEq(configured, dependency.git)) {
        ErrorOutSet(error, fmt("Git dependency `%s` cache origin is `%s`, "
                               "expected `%s`; remove %s and retry",
                               name, configured, dependency.git, mirror));
        ok = false;
    }
    if (ok) {
        if (dependency.packageEntry) {
            reference = StrDup(dependency.reference ? dependency.reference
                                                    : StrL("HEAD"));
        } else if (dependency.branch) {
            reference = StrDup(fmt("refs/heads/%s", dependency.branch));
        } else {
            reference = StrDup(fmt("refs/tags/%s", dependency.tag));
        }
        Str args[7] = {StrL("fetch"), StrL("--force"), StrL("--depth"),
                       StrL("1"),     StrL("--"),      StrL("origin"),
                       reference};
        ok = RunGit(name, StrL("fetch"), args, 7, mirror, nullptr, error);
    }
    if (ok) {
        Str args[2] = {StrL("rev-parse"), StrL("FETCH_HEAD")};
        ProcessOutput output;
        ok = RunGit(name, StrL("resolve fetched commit"), args, 2, mirror,
                    &output, error);
        if (ok) {
            Str trimmed = TrimAscii(output.out);
            bool valid = len(trimmed) == 40 || len(trimmed) == 64;
            for (int i = 0; valid && i < len(trimmed); i++) {
                char c = trimmed.s[i];
                valid = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                        (c >= 'A' && c <= 'F');
            }
            if (!valid) {
                ErrorOutSet(error,
                            fmt("Git dependency `%s` resolved an invalid "
                                "commit id `%s`",
                                name, trimmed));
                ok = false;
            } else {
                commit = StrDup(trimmed);
            }
            output.Free();
        }
    }
    if (ok) {
        checkout = PathJoin(checkouts, commit);
        Str marker = PathJoin(checkout, StrL(".git"));
        bool present = PlatDirExists(marker.s);
        StrFree(marker);
        if (!present) {
            Str temporary = TemporaryPath(checkouts, commit);
            Str clone[5] = {StrL("clone"), StrL("--no-checkout"), StrL("--"),
                            mirror, temporary};
            ok = RunGit(name, StrL("create immutable checkout"), clone, 5, {},
                        nullptr, error);
            if (ok) {
                Str detach[4] = {StrL("checkout"), StrL("--force"),
                                 StrL("--detach"), commit};
                ok = RunGit(name, StrL("checkout fetched commit"), detach, 4,
                            temporary, nullptr, error);
            }
            if (!ok) {
                DependencyRemoveTree(temporary);
            } else if (!DependencyRenameDirectory(temporary, checkout)) {
                Str published = PathJoin(checkout, StrL(".git"));
                bool other = PlatDirExists(published.s);
                StrFree(published);
                DependencyRemoveTree(temporary);
                if (!other) {
                    ErrorOutSet(error,
                                StrL("publishing Git dependency checkout "
                                     "failed"));
                    ok = false;
                }
            }
            StrFree(temporary);
        }
    }
    if (ok) {
        checkoutCanonical = Canonical(checkout);
        if (!checkoutCanonical) {
            ErrorOutSet(error, fmt("resolving dependency checkout %s failed",
                                   checkout));
            ok = false;
        }
    }
    if (ok) {
        entryName =
            DependencyEntryName(name, dependency, checkoutCanonical, error);
        ok = entryName.s != nullptr;
    }
    if (ok) {
        entryPath = PathJoin(checkoutCanonical, entryName);
        entryCanonical = Canonical(entryPath);
        if (!entryCanonical) {
            ErrorOutSet(error, fmt("Git dependency `%s` has no entry `%s`",
                                   name, entryName));
            ok = false;
        } else if (!WithinPath(checkoutCanonical, entryCanonical) ||
                   !PlatFileExists(entryCanonical.s)) {
            ErrorOutSet(error,
                        fmt("Git dependency `%s` entry `%s` is not a file "
                            "inside its checkout",
                            name, entryName));
            ok = false;
        }
    }
    if (ok && out) {
        out->name = StrDup(name);
        out->root = checkoutCanonical;
        out->entry = entryCanonical;
        checkoutCanonical = {};
        entryCanonical = {};
    }
    DependencyLockRelease(&lock);
    StrFree(remoteKey);
    StrFree(locks);
    StrFree(mirrors);
    StrFree(checkoutRoot);
    StrFree(checkouts);
    StrFree(lockPath);
    StrFree(mirror);
    StrFree(configured);
    StrFree(reference);
    StrFree(commit);
    StrFree(checkout);
    StrFree(checkoutCanonical);
    StrFree(entryName);
    StrFree(entryPath);
    StrFree(entryCanonical);
    return ok;
}

bool GitDependencyStore::MaterializeAll(const PluginManifest& manifest,
                                        MaterializedDependencies* out,
                                        Str* error) {
    if (!out) return false;
    out->Free();
    for (int i = 0; i < len(manifest.dependencies); i++) {
        const GitDependency& dependency = manifest.dependencies[i];
        MaterializedDependency materialized;
        if (!Materialize(dependency.name, dependency, &materialized, error)) {
            out->Free();
            return false;
        }
        VecAppend(out->items, materialized);
    }
    return true;
}

// --- editor links ------------------------------------------------------

static bool IsEditorLinkStub(Str link) {
    Str marker = PathJoin(link, Str(kEditorLinkMarker));
    bool result = PlatFileExists(marker.s);
    StrFree(marker);
    return result;
}

// `write_editor_link_stub`: the package that stands in for a symlink the
// platform refused. A bare import types the same way; only a package-subpath
// import is left unresolved.
static bool WriteEditorLinkStub(Str link, Str name,
                                const MaterializedDependency& dependency,
                                Str* error) {
    if (!DependencyMakeDirectories(link, error)) return false;
    Str markerPath = PathJoin(link, Str(kEditorLinkMarker));
    Str manifestPath = PathJoin(link, StrL("package.json"));
    Str indexPath = PathJoin(link, StrL("index.js"));
    // A path as TypeScript wants to read it: rooted, with forward slashes.
    Str specifier = StrDup(dependency.entry);
    for (int i = 0; i < len(specifier); i++)
        if (specifier.s[i] == '\\') specifier.s[i] = '/';
    StrBuilder manifest;
    manifest.Append(StrL("{\n  \"main\": \"index.js\",\n  \"name\": "));
    AppendJsonString(&manifest, name);
    manifest
        .Append(StrL(",\n  \"private\": true,\n  \"type\": \"module\"\n}\n"));
    StrBuilder index;
    index.Append(
        fmt("// Written by gpui-shell so an editor can resolve `%s`.\n", name));
    index
        .Append(StrL("// The runtime resolves the manifest entry directly and "
                     "never reads this file.\nexport * from "));
    AppendJsonString(&index, specifier);
    index.Append(StrL(";\n"));
    Str manifestText = manifest.TakeStr();
    Str indexText = index.TakeStr();
    bool ok =
        WriteWholeFile(markerPath, fmt("%s\n", dependency.root), nullptr) &&
        WriteWholeFile(manifestPath, manifestText, nullptr) &&
        WriteWholeFile(indexPath, indexText, nullptr);
    if (!ok) ErrorOutSet(error, fmt("writing %s failed", link));
    StrFree(manifestText);
    StrFree(indexText);
    StrFree(specifier);
    StrFree(markerPath);
    StrFree(manifestPath);
    StrFree(indexPath);
    return ok;
}

// `relink`: makes `link` point at `dependency`, and reports whether it had to.
bool GitDependencyStore::LinkForEditor(
    Str applicationRoot, const MaterializedDependencies& dependencies,
    int* linked, Str* error) {
    if (linked) *linked = 0;
    Str modules = PathJoin(applicationRoot, Str(kEditorModuleDirectory));
    if (len(dependencies.items) == 0 && !PlatDirExists(modules.s)) {
        StrFree(modules);
        return true;
    }
    // A node_modules that is itself a symlink may lead outside the
    // application, so nothing is created or removed through it.
    Str modulesTarget = {};
    if (DependencyReadDirectoryLink(modules, &modulesTarget)) {
        StrFree(modulesTarget);
        StrFree(modules);
        return true;
    }
    StrFree(modulesTarget);
    bool ok = DependencyMakeDirectories(modules, error);
    Vec<Str> declared;
    for (int i = 0; ok && i < len(dependencies.items); i++) {
        const MaterializedDependency& dependency = dependencies.items[i];
        Str link = PathJoin(modules, dependency.name);
        VecAppend(declared, link);
        // A scoped name is a directory and a package.
        int lastSeparator = -1;
        for (int c = 0; c < len(link); c++)
            if (IsSeparator(link.s[c])) lastSeparator = c;
        if (lastSeparator > 0) {
            Str parent(link.s, lastSeparator);
            bool linkedParent = false;
            Str walk = StrDup(parent);
            while (walk.s && len(walk) > len(modules)) {
                Str ancestorTarget = {};
                if (DependencyReadDirectoryLink(walk, &ancestorTarget)) {
                    StrFree(ancestorTarget);
                    linkedParent = true;
                    break;
                }
                StrFree(ancestorTarget);
                int cut = -1;
                for (int c = 0; c < len(walk); c++)
                    if (IsSeparator(walk.s[c])) cut = c;
                if (cut < 0) break;
                walk.s[cut] = 0;
                walk.len = cut;
            }
            StrFree(walk);
            if (linkedParent) continue;
            ok = DependencyMakeDirectories(parent, error);
        }
        if (!ok) break;
        bool replaced = false;
        Str target = {};
        if (DependencyReadDirectoryLink(link, &target)) {
            if (PathEq(target, dependency.root)) {
                StrFree(target);
                continue;
            }
            if (!WithinPath(root, target)) {
                // It already points outside the dependency cache.
                StrFree(target);
                continue;
            }
            StrFree(target);
            DependencyRemoveDirectoryLink(link);
        } else if (IsEditorLinkStub(link)) {
            DependencyRemoveTree(link);
        } else if (PlatDirExists(link.s) || PlatFileExists(link.s)) {
            // An installed package already claims that name.
            continue;
        }
        if (DependencySymlinkDirectory(dependency.root, link)) {
            replaced = true;
        } else {
            ok = WriteEditorLinkStub(link, dependency.name, dependency, error);
            replaced = ok;
        }
        if (replaced && linked) (*linked)++;
    }
    if (ok) Prune(modules, declared);
    StrVecFree(&declared);
    StrFree(modules);
    return ok;
}

// `prune`: removes the links of dependencies the manifest no longer declares,
// bounded at the depth a scoped name needs and confined to entries this store
// wrote.
void GitDependencyStore::Prune(Str modules, const Vec<Str>& declared) {
    struct Pending {
        Str path;
        int depth;
    };
    Vec<Pending> pending;
    VecAppend(pending, Pending{StrDup(modules), 0});
    DirEntry* entries = AllocArray<DirEntry>(kEditorPruneMaxEntries);
    while (len(pending) > 0) {
        Pending directory = pending[len(pending) - 1];
        pending.len--;
        int count = entries ? PlatListDir(directory.path.s, entries,
                                          kEditorPruneMaxEntries)
                            : 0;
        for (int i = 0; i < count && i < kEditorPruneMaxEntries; i++) {
            const DirEntry& item = entries[i];
            Str name = Str(item.name);
            if (StrEq(name, StrL(".")) || StrEq(name, StrL(".."))) continue;
            Str path = PathJoin(directory.path, name);
            bool isDeclared = false;
            for (int d = 0; d < len(declared); d++)
                if (PathEq(declared[d], path)) isDeclared = true;
            if (isDeclared) {
                StrFree(path);
                continue;
            }
            if (item.isSymlink) {
                Str target = {};
                if (DependencyReadDirectoryLink(path, &target) &&
                    WithinPath(root, target)) {
                    DependencyRemoveDirectoryLink(path);
                }
                StrFree(target);
                StrFree(path);
                continue;
            }
            if (item.isDir) {
                if (IsEditorLinkStub(path)) {
                    DependencyRemoveTree(path);
                } else if (directory.depth < 1) {
                    VecAppend(pending, Pending{path, directory.depth + 1});
                    continue;
                }
            }
            StrFree(path);
        }
        StrFree(directory.path);
    }
    Free(nullptr, entries);
    VecReset(pending);
}

bool ShellWriteDependencyLinks(Str applicationRoot, int* linked, Str* error) {
    if (linked) *linked = 0;
    Str manifestPath = PathJoin(applicationRoot, Str(kShellManifestFile));
    bool present = PlatFileExists(manifestPath.s);
    StrFree(manifestPath);
    if (!present) return true;
    PluginManifest manifest;
    ShellError manifestError = {};
    if (!PluginManifestRead(applicationRoot, &manifest, &manifestError)) {
        ErrorOutSet(error, manifestError.message);
        ShellErrorClear(&manifestError);
        return false;
    }
    ShellErrorClear(&manifestError);
    if (len(manifest.dependencies) == 0) return true;
    GitDependencyStore store;
    MaterializedDependencies materialized;
    bool ok = store.MaterializeAll(manifest, &materialized, error) &&
              store.LinkForEditor(applicationRoot, materialized, linked, error);
    materialized.Free();
    return ok;
}

bool DependencyMakeDirectories(Str path, Str* error) {
    if (!path || len(path) >= kMaxPath) {
        ErrorOutSet(error, StrL("dependency cache path is empty or too long"));
        return false;
    }
    for (int i = 1; i <= len(path); i++) {
        if (i < len(path) && path.s[i] != '/' && path.s[i] != PlatPathSep())
            continue;
        if (!DependencyMakeDirectory(Str(path.s, i))) {
            ErrorOutSet(error, fmt("creating %s failed", path));
            return false;
        }
    }
    return true;
}

bool DependencyLockAcquire(Str path, Str name, DependencyLock* out,
                           Str* error) {
    if (out) *out = {};
    DependencyLock lock;
    if (!DependencyLockOpen(path, &lock)) {
        ErrorOutSet(error,
                    fmt("opening Git dependency cache lock %s failed", path));
        return false;
    }
    double started = TimeNow();
    for (;;) {
        int taken = DependencyLockTry(&lock);
        if (taken > 0) {
            if (out)
                *out = lock;
            else
                DependencyLockRelease(&lock);
            return true;
        }
        if (taken < 0) {
            DependencyLockClose(&lock);
            ErrorOutSet(error, StrL("locking Git dependency cache failed"));
            return false;
        }
        if (TimeNow() - started >= kGitDependencyLockTimeout) {
            DependencyLockClose(&lock);
            ErrorOutSet(error,
                        fmt("timed out waiting for another process to finish "
                            "Git dependency `%s`",
                            name));
            return false;
        }
        PlatSleepMs(25);
    }
}

} // namespace gpui::shell
