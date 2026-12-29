// crates/shell/src/launch.rs, the Linux half.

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
