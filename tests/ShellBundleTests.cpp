// Ports of crates/shell/src/host/bundle.rs's tests.

#include "Test.h"

#include <stdio.h>
#include <string.h>
#if GPUI_OS_WINDOWS
#include <winioctl.h>
#else
#include <unistd.h>
#endif

namespace gpui::shell {
extern const char kBundleLinuxLauncherSh[];
extern const char kBundleLinuxInstallSh[];
extern const char kBundleMacosLauncherSh[];
} // namespace gpui::shell

namespace {

bool EndsWith(Str value, Str suffix) {
    if (len(suffix) > len(value) || !value.s || !suffix.s) return false;
    return memcmp(value.s + len(value) - len(suffix), suffix.s,
                  (size_t)len(suffix)) == 0;
}

uint32_t Be32(const char* p) {
    const unsigned char* b = (const unsigned char*)p;
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) |
           ((uint32_t)b[2] << 8) | b[3];
}

bool PlaceholderLeft(Str script) {
    int at = 0;
    bool inside = false;
    for (int i = 0; i < len(script); i++) {
        if (script.s[i] != '@') continue;
        if (!inside) {
            inside = true;
            at = i + 1;
            continue;
        }
        int n = i - at;
        bool name = n > 0;
        for (int c = 0; name && c < n; c++) {
            unsigned char ch = (unsigned char)script.s[at + c];
            bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                      (ch >= '0' && ch <= '9') || ch == '_';
            if (!ok) name = false;
        }
        if (name) return true;
        inside = false;
    }
    return false;
}

shell::BundleScriptValues Values(Str name) {
    shell::BundleScriptValues values;
    values.id = StrL("com.example.its");
    values.name = name;
    values.command = StrL("its");
    values.appVersion = StrL("1.0.0");
    values.runtimeVersion = StrL("0.8.0");
    values.iconSize = StrL("256");
    values.archive = StrL("its-1.0.0-linux.tar.gz");
    values.archiveSha256 = StrL(
        "abababababababababababababababababababababababababababababababab");
    values.downloadUrl = StrL("");
    values.stem = StrL("its-1.0.0-linux");
    return values;
}

void FillManifest(shell::PluginManifest* manifest, Str name, Str id) {
    manifest->name = name;
    manifest->id = id;
    manifest->version = StrL("1.2.3-beta.1");
    manifest->entry = StrL("main.js");
}

void NamesComeFromTheManifest() {
    shell::PluginManifest manifest;
    FillManifest(&manifest, StrL("Folio Desk"), StrL("com.folio.desk"));
    shell::BundleNames names;
    utassert(
        shell::BundleNamesFrom(manifest, shell::BundlePlatform::Linux, &names));
    utassert(StrEq(names.display, StrL("Folio Desk")));
    utassert(StrEq(names.command, StrL("folio-desk")));
    utassert(StrEq(names.appBundle, StrL("Folio Desk.app")));
    utassert(StrEq(names.archiveStem, StrL("folio-desk-1.2.3-beta.1-linux")));
    names.Free();

    shell::PluginManifest clock;
    FillManifest(&clock, StrL("时钟"), StrL("com.example.clock"));
    utassert(
        shell::BundleNamesFrom(clock, shell::BundlePlatform::MacOS, &names));
    utassert(StrEq(names.command, StrL("clock")));
    utassert(StrEq(names.display, StrL("时钟")));
    names.Free();

    Str cleaned;
    utassert(shell::BundleFileName(StrL("A/B: C?"), &cleaned));
    utassert(StrEq(cleaned, StrL("A-B- C-")));
    StrFree(cleaned);
    utassert(!shell::BundleFileName(StrL(" .. "), &cleaned));
}

void TheInfoPlistNamesTheExecutableAndEscapesValues() {
    shell::PluginManifest manifest;
    FillManifest(&manifest, StrL("Tom & Jerry"), StrL("com.example.tom"));
    shell::BundleNames names;
    utassert(
        shell::BundleNamesFrom(manifest, shell::BundlePlatform::MacOS, &names));
    Str plist = shell::BundleInfoPlist(manifest, names, true);
    utassert(StrContains(
        plist, StrL("<key>CFBundleExecutable</key>\n  <string>Tom &amp; "
                    "Jerry</string>")));
    utassert(StrContains(plist, StrL("<key>CFBundleIdentifier</key>\n  "
                                     "<string>com.example.tom</string>")));
    utassert(StrContains(plist, StrL("<key>CFBundleVersion</key>\n  "
                                     "<string>1.2.3</string>")));
    utassert(StrContains(plist, StrL("<string>1.2.3-beta.1</string>")));
    utassert(StrContains(plist, StrL("<key>CFBundleIconFile</key>")));
    StrFree(plist);
    names.Free();
}

void ShellTemplatesQuoteEveryValueOnce() {
    shell::BundleScriptValues values = Values(StrL("It's @ID@"));
    Str script;
    Str error;
    utassert(shell::BundleShellScript(
        StrL("id=@ID@\nname=@NAME@\nsize=@ICON_SIZE@\nmail=me@example.com "
             "@UNKNOWN@\n"),
        values, &script, &error));
    utassert(
        StrEq(script, StrL("id='com.example.its'\nname='It'\\''s @ID@'\n"
                           "size='256'\nmail=me@example.com @UNKNOWN@\n")));
    StrFree(script);

    values = Values(StrL("A"));
    const char* templates[] = {shell::kBundleLinuxLauncherSh,
                               shell::kBundleLinuxInstallSh,
                               shell::kBundleMacosLauncherSh};
    for (const char* templ : templates) {
        utassert(shell::BundleShellScript(Str(templ), values, &script, &error));
        utassert(!PlaceholderLeft(script));
        StrFree(script);
    }
    utassert(shell::BundleShellScript(
        StrL("#!/bin/sh\n@RUNTIME_FUNCTIONS@\nexec x\n"), values, &script,
        &error));
    utassert(StrStartsWith(script, StrL("#!/bin/sh\n")));
    utassert(EndsWith(script, StrL("\nexec x\n")));
    utassert(!StrContains(script, StrL("@RUNTIME_FUNCTIONS@")));
    StrFree(script);
    StrFree(error);
}

void ANameThatBreaksALineIsRefused() {
    const char* names[] = {
        "A\ntouch /tmp/x",
        "A\rB",
        "A\xC2\x85"
        "B",
        "A\xE2\x80\xA8"
        "B",
        "A\xE2\x80\xA9"
        "B",
    };
    for (const char* name : names) {
        shell::BundleScriptValues values = Values(Str(name));
        Str script;
        Str error;
        utassert(!shell::BundleShellScript(Str(shell::kBundleLinuxInstallSh),
                                           values, &script, &error));
        utassert(StrStartsWith(error, StrL("`name` ")));
        StrFree(script);
        StrFree(error);
    }

    shell::BundleScriptValues published = Values(StrL("A"));
    published.downloadUrl = StrL("https://example.com/\nB");
    Str script;
    Str error;
    utassert(!shell::BundleShellScript(Str(shell::kBundleLinuxInstallSh),
                                       published, &script, &error));
    utassert(StrStartsWith(error, StrL("`--download-url` ")));
    StrFree(script);
    StrFree(error);
    script = {};
    error = {};

    shell::BundleScriptValues kept = Values(StrL("Folio 时钟 \"Q\" It's"));
    utassert(shell::BundleShellScript(StrL("# Starts @NAME@\nname=@NAME@\n"),
                                      kept, &script, &error));
    utassert(StrEq(script, StrL("# Starts 'Folio 时钟 \"Q\" It'\\''s'\n"
                                "name='Folio 时钟 \"Q\" It'\\''s'\n")));
    StrFree(script);
    StrFree(error);
}

void AnIcnsFileHoldsEverySizeUpToTheSource() {
    uint8_t pixels[64 * 64 * 4];
    memset(pixels, 0, sizeof(pixels));
    Str icns;
    Str error = {};
    utassert(shell::BundleWriteIcns(pixels, 64, &icns, &error));
    utassert(len(icns) >= 8 && memcmp(icns.s, "icns", 4) == 0);
    utassert(Be32(icns.s + 4) == (uint32_t)len(icns));
    char kinds[32];
    int kindCount = 0;
    int at = 8;
    while (at + 8 <= len(icns)) {
        if (kindCount < 3) memcpy(kinds + kindCount * 4, icns.s + at, 4);
        kindCount++;
        at += (int)Be32(icns.s + at + 4);
    }
    utassert(kindCount == 3);
    utassert(memcmp(kinds, "icp4icp5icp6", 12) == 0);
    utassert(!error);
    StrFree(icns);
    StrFree(error);
}

#if !GPUI_OS_WASM
static bool Touch(const char* path) {
    FILE* file = fopen(path, "wb");
    if (!file) return false;
    fclose(file);
    return true;
}

// crates/shell/src/host/bundle.rs, mod tests.
void BundlesTheManifestEntry() {
    Str root = StrL("shell_bundle_entry");
    Str app = StrL("shell_bundle_entry/app");
    Str manifestPath = StrL("shell_bundle_entry/app/gpui-shell.json");
    Str mainPath = StrL("shell_bundle_entry/app/main.js");
    Str body = StrL("export {};");
    Str error = {};
    shell::DependencyRemoveTree(root);
    utassert(shell::DependencyMakeDirectories(
        StrL("shell_bundle_entry/app/src"), &error));
    shell::Invocation invocation;
    invocation.platformSet = true;
    invocation.platform = shell::BundlePlatform::MacOS;
    invocation.out = StrL("shell_bundle_entry/out");
    for (Str entry : {StrL("src/main.js"), StrL("main.js")}) {
        Str path = StrDup(fmt("%s/%s", app, entry));
        Str manifest = StrDup(
            fmt("{\"id\":\"com.example.bundle\",\"name\":\"Bundle Test\","
                "\"version\":\"1.0.0\",\"entry\":\"%s\"}",
                entry));
        utassert(shell::WriteWholeFile(path, body, &error));
        utassert(shell::WriteWholeFile(manifestPath, manifest, &error));
        utassert(shell::ShellBundle(app, invocation, nullptr, &error));

        Str packaged = StrL(
            "shell_bundle_entry/out/Bundle Test.app/Contents/Resources/app");
        Str bundledPath = StrDup(fmt("%s/%s", packaged, entry));
        Str bytes = {};
        utassert(shell::ReadWholeFile(bundledPath, 1024, &bytes, &error));
        utassert(StrEq(bytes, body));
        StrFree(bytes);
        StrFree(bundledPath);
        bundledPath = StrDup(fmt("%s/gpui-shell.json", packaged));
        utassert(shell::ReadWholeFile(bundledPath, 1024, &bytes, &error));
        utassert(StrEq(bytes, manifest));
        StrFree(bytes);
        StrFree(bundledPath);

        utassert(remove(path.s) == 0);
        if (!StrEq(entry, StrL("main.js"))) {
            utassert(shell::WriteWholeFile(mainPath, body, &error));
        }
        utassert(!shell::ShellBundle(app, invocation, nullptr, &error));
        utassert(StrContains(error, fmt("no `%s`", entry)));
        StrFree(manifest);
        StrFree(path);
    }
    utassert(shell::WriteWholeFile(mainPath, body, &error));
    utassert(remove(manifestPath.s) == 0);
    invocation.out = StrL("shell_bundle_entry/invalid");
    utassert(!shell::ShellBundle(app, invocation, nullptr, &error));
    utassert(StrContains(error, StrL("has no gpui-shell.json")));
    utassert(shell::WriteWholeFile(manifestPath, StrL("{}"), &error));
    utassert(!shell::ShellBundle(app, invocation, nullptr, &error));
    utassert(StrContains(error, StrL("id")));
    utassert(!PlatDirExists(invocation.out.s));
    StrFree(error);
    shell::DependencyRemoveTree(root);
}

void TheApplicationLeavesOutDevelopmentFilesAndTheOutput() {
    Str root = StrL("shell_bundle_tree");
    shell::DependencyRemoveTree(root);
    Str error = {};
    const char* dirs[] = {"shell_bundle_tree/lib",
                          "shell_bundle_tree/node_modules/x",
                          "shell_bundle_tree/.git", "shell_bundle_tree/dist"};
    for (const char* dir : dirs)
        utassert(shell::DependencyMakeDirectories(Str(dir), &error));
    const char* files[] = {"shell_bundle_tree/main.js",
                           "shell_bundle_tree/gpui-shell.json",
                           "shell_bundle_tree/gpui-kit.d.ts",
                           "shell_bundle_tree/jsconfig.json",
                           "shell_bundle_tree/AGENTS.md",
                           "shell_bundle_tree/lib/util.js",
                           "shell_bundle_tree/lib/gpui-kit.d.ts",
                           "shell_bundle_tree/lib/AGENTS.md",
                           "shell_bundle_tree/node_modules/x/index.js",
                           "shell_bundle_tree/.git/HEAD",
                           "shell_bundle_tree/dist/old.tar.gz"};
    for (const char* file : files) utassert(Touch(file));
    char canonical[kMaxPath];
    utassert(PlatCanonicalPath("shell_bundle_tree/dist", canonical, kMaxPath));
    Str paths;
    utassert(shell::BundleApplicationPaths(root, StrL("top/app"),
                                           Str(canonical), &paths, &error));
    utassert(StrEq(paths, StrL("top\n"
                               "top/app\n"
                               "top/app/gpui-shell.json\n"
                               "top/app/lib\n"
                               "top/app/lib/AGENTS.md\n"
                               "top/app/lib/util.js\n"
                               "top/app/main.js")));
    StrFree(paths);
    StrFree(error);
    shell::DependencyRemoveTree(root);
}

#if GPUI_OS_WINDOWS
// Junctions do not need the symlink privilege. Their target is absolute.
static bool MakeJunction(Str target, Str link) {
    WCHAR absolute[kMaxPath];
    const WCHAR* raw = ToCWstrTemp(target);
    if (!raw) return false;
    if (!(raw[0] && raw[1] == L':') && raw[0] != L'\\' && raw[0] != L'/') {
        int slash = -1;
        for (int i = 0; i < len(link); i++)
            if (link.s[i] == '/' || link.s[i] == '\\') slash = i;
        TempStr parent = slash > 0 ? StrDupTemp(Str(link.s, slash)) : StrL(".");
        TempStr path = fmt("%s/%s", parent, target);
        raw = ToCWstrTemp(path);
    }
    DWORD n = GetFullPathNameW(raw, kMaxPath, absolute, nullptr);
    if (n == 0 || n >= kMaxPath) return false;
    if (!CreateDirectoryW(ToCWstrTemp(link), nullptr) &&
        GetLastError() != ERROR_ALREADY_EXISTS)
        return false;
    HANDLE handle = CreateFileW(
        ToCWstrTemp(link), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        RemoveDirectoryW(ToCWstrTemp(link));
        return false;
    }
    int absLen = (int)n;
    int subLen = absLen + 4;
    int printLen = absLen;
    int pathBytes = (subLen + 1 + printLen + 1) * (int)sizeof(WCHAR);
    uint8_t buffer[16 * 1024];
    memset(buffer, 0, sizeof(buffer));
    ULONG* tag = (ULONG*)buffer;
    USHORT* dataLen = (USHORT*)(buffer + 4);
    USHORT* subOff = (USHORT*)(buffer + 8);
    USHORT* subBytes = (USHORT*)(buffer + 10);
    USHORT* printOff = (USHORT*)(buffer + 12);
    USHORT* printBytes = (USHORT*)(buffer + 14);
    WCHAR* path = (WCHAR*)(buffer + 16);
    *tag = IO_REPARSE_TAG_MOUNT_POINT;
    *subOff = 0;
    *subBytes = (USHORT)(subLen * sizeof(WCHAR));
    *printOff = (USHORT)((subLen + 1) * sizeof(WCHAR));
    *printBytes = (USHORT)(printLen * sizeof(WCHAR));
    *dataLen = (USHORT)(8 + pathBytes);
    path[0] = L'\\';
    path[1] = L'?';
    path[2] = L'?';
    path[3] = L'\\';
    memcpy(path + 4, absolute, (size_t)absLen * sizeof(WCHAR));
    memcpy(path + subLen + 1, absolute, (size_t)printLen * sizeof(WCHAR));
    DWORD returned = 0;
    BOOL ok = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, buffer,
                              16 + pathBytes, nullptr, 0, &returned, nullptr);
    CloseHandle(handle);
    if (!ok) RemoveDirectoryW(ToCWstrTemp(link));
    return ok != 0;
}
#endif

static bool MakeSymlink(Str target, Str link, bool directory) {
#if GPUI_OS_WINDOWS
    // CreateSymbolicLinkW stores a relative target as written. The kernel
    // follows that target only when separators are backslashes, so a '/'
    // in "lib/util.js" creates a link that cannot be opened.
    char native[kMaxPath];
    int n = len(target);
    if (!target || n <= 0 || n >= kMaxPath) return false;
    memcpy(native, target.s, (size_t)n);
    native[n] = 0;
    for (int i = 0; i < n; i++) {
        if (native[i] == '/') native[i] = '\\';
    }
    Str winTarget = Str(native);
    DWORD flags = directory ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0;
    flags |= SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    if (CreateSymbolicLinkW(ToCWstrTemp(link), ToCWstrTemp(winTarget), flags))
        return true;
    flags = directory ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0;
    if (CreateSymbolicLinkW(ToCWstrTemp(link), ToCWstrTemp(winTarget), flags))
        return true;
    return directory && MakeJunction(target, link);
#else
    (void)directory;
    return target && link && symlink(target.s, link.s) == 0;
#endif
}

static bool RemoveSymlink(Str link, bool directory) {
    if (directory) return shell::DependencyRemoveDirectoryLink(link);
    return PlatFileRemove(link);
}

void LinksInsideTheApplicationAreFollowedAndLinksOutOfItRefused() {
    Str directory = StrL("shell_bundle_links");
    Str root = StrL("shell_bundle_links/app");
    shell::DependencyRemoveTree(directory);
    Str error = {};
    const char* dirs[] = {"shell_bundle_links/app/lib",
                          "shell_bundle_links/app/dist",
                          "shell_bundle_links/shared"};
    for (const char* dir : dirs)
        utassert(shell::DependencyMakeDirectories(Str(dir), &error));
    const char* files[] = {"shell_bundle_links/app/lib/util.js",
                           "shell_bundle_links/app/dist/old.tar.gz",
                           "shell_bundle_links/shared/key.pem"};
    for (const char* file : files)
        utassert(shell::WriteWholeFile(Str(file), Str(file), &error));
    char canonical[kMaxPath];
    utassert(
        PlatCanonicalPath("shell_bundle_links/app/dist", canonical, kMaxPath));
    Str exclude = Str(canonical);

    utassert(
        MakeSymlink(StrL("lib"), StrL("shell_bundle_links/app/alias"), true));
    // File links need a privilege Windows does not give every process. The
    // directory links still cover following, loops and the refusal.
    bool fileLink = MakeSymlink(StrL("lib/util.js"),
                                StrL("shell_bundle_links/app/main.js"), false);
#if !GPUI_OS_WINDOWS
    utassert(fileLink);
#endif
    utassert(
        MakeSymlink(StrL("lib"), StrL("shell_bundle_links/app/vendor"), true));
    utassert(
        MakeSymlink(StrL("dist"), StrL("shell_bundle_links/app/output"), true));
    utassert(
        MakeSymlink(StrL(".."), StrL("shell_bundle_links/app/lib/loop"), true));
    utassert(MakeSymlink(StrL("."), StrL("shell_bundle_links/app/self"), true));

    Str paths;
    utassert(shell::BundleApplicationPaths(root, StrL("app"), exclude, &paths,
                                           &error));
    if (fileLink) {
        utassert(StrEq(paths, StrL("app\n"
                                   "app/alias\n"
                                   "app/alias/util.js\n"
                                   "app/lib\n"
                                   "app/lib/util.js\n"
                                   "app/main.js\n"
                                   "app/vendor\n"
                                   "app/vendor/util.js")));
    } else {
        utassert(StrEq(paths, StrL("app\n"
                                   "app/alias\n"
                                   "app/alias/util.js\n"
                                   "app/lib\n"
                                   "app/lib/util.js\n"
                                   "app/vendor\n"
                                   "app/vendor/util.js")));
    }
    const char* bundled[] = {"app/alias/util.js", "app/lib/util.js",
                             "app/vendor/util.js"};
    for (const char* path : bundled) {
        Str bytes;
        utassert(shell::BundleApplicationFileBytes(root, StrL("app"), exclude,
                                                   Str(path), &bytes, &error));
        utassert(StrEq(bytes, StrL("shell_bundle_links/app/lib/util.js")));
        StrFree(bytes);
    }
    if (fileLink) {
        Str bytes;
        utassert(shell::BundleApplicationFileBytes(
            root, StrL("app"), exclude, StrL("app/main.js"), &bytes, &error));
        utassert(StrEq(bytes, StrL("shell_bundle_links/app/lib/util.js")));
        StrFree(bytes);
    }
    StrFree(paths);

    struct Outside {
        const char* target;
        const char* link;
        const char* name;
        bool directory;
    };
    const Outside leaks[] = {
        {"../shared/key.pem", "shell_bundle_links/app/leak.pem", "leak.pem",
         false},
        {"../shared", "shell_bundle_links/app/leak", "leak", true},
        {"../../shared", "shell_bundle_links/app/lib/leak", "leak", true},
    };
    for (const Outside& leak : leaks) {
        if (!leak.directory && !fileLink) continue;
        utassert(MakeSymlink(Str(leak.target), Str(leak.link), leak.directory));
        Str failed;
        utassert(!shell::BundleApplicationPaths(root, StrL("app"), exclude,
                                                &failed, &error));
        utassert(StrContains(error, Str(leak.name)) &&
                 StrContains(error, StrL("outside the application")));
        StrFree(failed);
        utassert(RemoveSymlink(Str(leak.link), leak.directory));
    }
    StrFree(error);
    shell::DependencyRemoveTree(directory);
}

void ArchivesRoundTripWithTheirModes() {
    Str directory = StrL("shell_bundle_archive");
    shell::DependencyRemoveTree(directory);
    Str error = {};
    utassert(shell::DependencyMakeDirectories(directory, &error));
    utassert(shell::BundleWriteSampleArchives(directory, &error));
    uint32_t mode = 0;
    utassert(shell::BundleTarMode(StrL("shell_bundle_archive/bundle.tar.gz"),
                                  StrL("top/run"), &mode, &error));
    utassert(mode == 0755u);
    utassert(shell::BundleTarMode(StrL("shell_bundle_archive/bundle.tar.gz"),
                                  StrL("top/app/main.js"), &mode, &error));
    utassert(mode == 0644u);
    int count = 0;
    utassert(shell::BundleZipEntryCount(StrL("shell_bundle_archive/bundle.zip"),
                                        &count, &error));
    utassert(count == 4);
    utassert(!PlatFileExists("shell_bundle_archive/bundle.zip.partial"));
    StrFree(error);
    shell::DependencyRemoveTree(directory);
}

struct ReleaseDownload {
    Str zip;
    int calls = 0;
    Str url;
};

bool ServeRelease(Str url, void* data, Str* bytes, Str*) {
    ReleaseDownload* state = (ReleaseDownload*)data;
    state->calls++;
    StrFree(state->url);
    state->url = StrDup(url);
    if (bytes) *bytes = StrDup(state->zip);
    return true;
}

bool RefuseDownload(Str, void*, Str*, Str* error) {
    if (error && !*error)
        *error = StrDup(StrL("the cache should have answered"));
    return false;
}
#endif

void TheWindowsExecutableComesFromTheCacheOrTheReleaseZip() {
    unsigned char executable[0x200];
    memset(executable, 0, sizeof(executable));
    executable[0] = 'M';
    executable[1] = 'Z';
    executable[0x3c] = 0x80;
    memcpy(executable + 0x80, "PE\0\0", 4);
    executable[0x98] = 0x0b;
    executable[0x99] = 0x02;
    executable[0x98 + 68] = 3;
    Str image = Str((char*)executable, 0x200);
    Str zip;
    Str error = {};
    utassert(shell::BundleReleaseZip(image, &zip, &error));
    Str missing;
    utassert(
        !shell::BundleZipEntry(zip, StrL("missing.exe"), &missing, &error));
    Str script = StrDup(StrL("#!/bin/sh\n"));
    utassert(!shell::BundleMarkAsGuiProgram(script, &error));
    StrFree(script);

#if !GPUI_OS_WASM
    Str root = StrL("shell_bundle_runtime");
    shell::DependencyRemoveTree(root);
    ReleaseDownload state;
    state.zip = zip;
    Str cache = StrL("shell_bundle_runtime/cache/gpui-shell.exe");
    Str got;
    utassert(shell::BundleWindowsRuntimeFrom(cache, StrL("0.8.0"), ServeRelease,
                                             &state, &got, &error));
    utassert(state.calls == 1);
    utassert(EndsWith(state.url,
                      StrL("/v0.8.0/gpui-shell-x86_64-pc-windows-msvc.zip")));
    utassert(len(got) == 0x200 && memcmp(got.s, executable, 0x200) == 0);
    Str cached;
    utassert(shell::BundleWindowsRuntimeFrom(
        cache, StrL("0.8.0"), RefuseDownload, nullptr, &cached, &error));
    utassert(len(cached) == 0x200 && memcmp(cached.s, executable, 0x200) == 0);
    Str marked = StrDup(cached);
    utassert(shell::BundleMarkAsGuiProgram(marked, &error));
    utassert((unsigned char)marked.s[0x98 + 68] == 2);
    StrFree(marked);
    StrFree(cached);
    StrFree(got);
    StrFree(state.url);
    shell::DependencyRemoveTree(root);
#else
    Str marked = StrDup(image);
    utassert(shell::BundleMarkAsGuiProgram(marked, &error));
    utassert((unsigned char)marked.s[0x98 + 68] == 2);
    StrFree(marked);
#endif
    StrFree(zip);
    StrFree(error);
}

} // namespace

void TestShellBundle() {
    TestSuite("bundle");
    NamesComeFromTheManifest();
    TheInfoPlistNamesTheExecutableAndEscapesValues();
    ShellTemplatesQuoteEveryValueOnce();
    ANameThatBreaksALineIsRefused();
    AnIcnsFileHoldsEverySizeUpToTheSource();
#if !GPUI_OS_WASM
    BundlesTheManifestEntry();
    TheApplicationLeavesOutDevelopmentFilesAndTheOutput();
    LinksInsideTheApplicationAreFollowedAndLinksOutOfItRefused();
    ArchivesRoundTripWithTheirModes();
#endif
    TheWindowsExecutableComesFromTheCacheOrTheReleaseZip();
}
