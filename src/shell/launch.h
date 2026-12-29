#ifndef GPUI_SHELL_LAUNCH_H_
#define GPUI_SHELL_LAUNCH_H_

// crates/shell/src/launch.rs: what the system runs, rather than shows, when
// asked to open it.

#include "base.h"

namespace gpui::shell {

// Whether opening `path` with the system's opener may run it. Asked of the
// path as named and of what it resolves to: an opener chooses by the name it
// is given, and a link is free to name a program anything. A path that no
// longer resolves is not known to be harmless.
bool LaunchRunsWhenOpened(Str path);

} // namespace gpui::shell

#endif // GPUI_SHELL_LAUNCH_H_
