// crates/shell/src/launch.rs

#include "shell/launch.h"

namespace gpui::shell {

// Files that start code through the application that opens them, on any
// platform with that application installed.
static const char* const kPrograms[] = {"jar", "jnlp"};

int LaunchPlatformProgramCount();
const char* LaunchPlatformProgram(int index);
bool LaunchSystemRuns(Str extension);
bool LaunchIsProgramByContent(Str path, bool hasExtension);

static bool IsSeparator(char c) {
    return c == '/' || c == '\\';
}

// Path::extension, lowercased into `out`. False when the name has none.
static bool PathExtension(Str path, Str* out) {
    int start = 0;
    for (int i = 0; i < len(path); i++) {
        if (IsSeparator(path.s[i])) start = i + 1;
    }
    int dot = -1;
    for (int i = start; i < len(path); i++) {
        if (path.s[i] == '.') dot = i;
    }
    // A leading dot is the whole name, not an extension: `.bashrc`.
    if (dot <= start || dot + 1 >= len(path)) return false;
    *out = Str(path.s + dot + 1, len(path) - dot - 1);
    return true;
}

static bool Listed(Str extension, const char* const* names, int count) {
    for (int i = 0; i < count; i++) {
        if (StrEqI(extension, names[i])) return true;
    }
    return false;
}

static bool IsProgram(Str path) {
    Str extension = {};
    bool hasExtension = PathExtension(path, &extension);
    if (hasExtension) {
        if (Listed(extension, kPrograms, 2)) return true;
        int n = LaunchPlatformProgramCount();
        for (int i = 0; i < n; i++) {
            if (StrEqI(extension, LaunchPlatformProgram(i))) return true;
        }
        if (LaunchSystemRuns(extension)) return true;
    }
    return LaunchIsProgramByContent(path, hasExtension);
}

bool LaunchRunsWhenOpened(Str path) {
    if (!path || len(path) == 0 || len(path) >= kMaxPath) return true;
    TempStr input = StrDupTemp(path);
    TempStr resolved = AllocStrTemp(kMaxPath - 1);
    if (!input.s || !resolved.s ||
        !PlatCanonicalPath(input.s, resolved.s, len(resolved) + 1)) {
        return true;
    }
    return IsProgram(path) || IsProgram(Str(resolved.s));
}

} // namespace gpui::shell
