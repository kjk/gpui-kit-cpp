// crates/shell/src/launch.rs, the Android half. Same program names as Linux:
// this host is not macOS, and `_posix.cpp` would also compile on a Mac.

#include "shell/launch.h"

namespace gpui::shell {

static const char* const kPlatformPrograms[] = {"appimage", "desktop", "run"};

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

bool LaunchIsProgramByContent(Str, bool) {
    return false;
}

} // namespace gpui::shell
