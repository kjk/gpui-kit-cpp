// crates/shell/src/launch.rs, the Windows half.

#include "shell/launch.h"

#include "shell/common.h"

#include <stdlib.h>
#include <windows.h>

namespace gpui::shell {

// What AssocIsDangerous leaves out because it is only a program with its
// interpreter or installer present.
static const char* const kPlatformPrograms[] = {
    "appinstaller", "application", "appref-ms", "appx", "appxbundle",
    "msix",         "msixbundle",  "py",        "pyw",  "pyz",
    "pyzw",         "rb",          "rbw",
};

int LaunchPlatformProgramCount() {
    return (int)(sizeof(kPlatformPrograms) / sizeof(kPlatformPrograms[0]));
}

const char* LaunchPlatformProgram(int index) {
    if (index < 0 || index >= LaunchPlatformProgramCount()) return "";
    return kPlatformPrograms[index];
}

// Declared rather than reached through <shlwapi.h>, whose UNICODE macros
// rename StrDup and the other base string functions. shlwapi.lib is linked
// for it either way.
extern "C" __declspec(dllimport) BOOL __stdcall AssocIsDangerous(
    LPCWSTR pszAssoc);

static bool OnPathExt(Str dotted) {
    const char* list = getenv("PATHEXT");
    if (!list) return false;
    const char* at = list;
    while (*at) {
        const char* end = at;
        while (*end && *end != ';') end++;
        Str listed = TrimAscii(Str(at, (int)(end - at)));
        if (StrEqI(listed, dotted)) return true;
        at = *end ? end + 1 : end;
    }
    return false;
}

bool LaunchSystemRuns(Str extension) {
    TempStr dotted = StrDupTemp(fmt(".%s", extension));
    if (!dotted.s) return false;
    if (OnPathExt(dotted)) return true;
    return AssocIsDangerous(ToCWstrTemp(dotted)) != 0;
}

bool LaunchIsProgramByContent(Str, bool) {
    return false;
}

} // namespace gpui::shell
