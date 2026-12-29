// crates/shell/src/launch.rs, the macOS half.

#include "shell/launch.h"

#include "shell/common.h"

namespace gpui::shell {

static const char* const kPlatformPrograms[] = {
    "action", "app",      "command",  "fileloc", "inetloc",  "mpkg",
    "pkg",    "prefpane", "terminal", "tool",    "workflow",
};

int LaunchPlatformProgramCount() {
    return (int)(sizeof(kPlatformPrograms) / sizeof(kPlatformPrograms[0]));
}

const char* LaunchPlatformProgram(int index) {
    if (index < 0 || index >= LaunchPlatformProgramCount()) return "";
    return kPlatformPrograms[index];
}

bool LaunchSystemRuns(Str) {
    return false;
}

// macOS runs a bundle by what is in it, and an executable file without an
// extension in Terminal. An executable bit on `notes.txt`, which volumes
// without permissions set on everything, runs nothing.
bool LaunchIsProgramByContent(Str path, bool hasExtension) {
    if (!path || len(path) == 0 || len(path) >= kMaxPath) return false;
    TempStr named = StrDupTemp(path);
    if (!named.s) return false;
    if (PlatDirExists(named.s)) {
        Str macos = PathJoin(path, StrL("Contents/MacOS"));
        bool bundle = macos.s && PlatDirExists(macos.s);
        StrFree(macos);
        return bundle;
    }
    return !hasExtension && PlatFileIsExecutable(named.s);
}

} // namespace gpui::shell
