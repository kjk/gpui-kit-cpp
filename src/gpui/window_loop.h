#ifndef GPUI_GPUI_WINDOW_LOOP_H_
#define GPUI_GPUI_WINDOW_LOOP_H_
/* The steps of AppRun that the X11 and AppKit loops take the same way. Both
   own their event loop, read the Window's `dirty` flag and keep two
   deadlines (TimeNow seconds, 0 for none) on their PlatWindow, `nextTick` for
   the timer and `nextFrame` for a frame of the display, and go round:

     drain the OS's events -> RunLoopRedrawDirty -> RunLoopWaitFor -> block
     on the OS until the wait ends -> ExecDrain -> RunLoopTickDue

   PlatWindow is a different struct in each window_*.cpp, so these are
   templates over it, instantiated where it is complete:
   `RunLoopRedrawDirty<PlatWindow>(app, Redraw)`. */

#include <algorithm>

#include "gpui/platform.h"

namespace gpui {

// Draw every window that asked for a frame since the last pass.
template <typename Plat>
void RunLoopRedrawDirty(App* app, void (*redraw)(Window*)) {
    for (int i = 0; i < len(app->windows); i++) {
        Window* w = app->windows[i];
        if (w->plat && w->dirty) {
            redraw(w);
        }
    }
}

// How long the loop may sleep: until the nearest window tick, and never more
// than a second. `*anyDirty` is set when a window still wants a frame, which
// means it may not sleep at all.
template <typename Plat>
double RunLoopWaitFor(App* app, bool* anyDirty) {
    double now = TimeNow();
    double waitS = 1.0;
    *anyDirty = false;
    for (int i = 0; i < len(app->windows); i++) {
        Window* w = app->windows[i];
        Plat* plat = w->plat;
        if (!plat) {
            continue;
        }
        if (w->dirty) {
            *anyDirty = true;
        }
        if (plat->nextTick > 0) {
            waitS = std::min(waitS, plat->nextTick - now);
        }
        if (plat->nextFrame > 0) {
            waitS = std::min(waitS, plat->nextFrame - now);
        }
    }
    return waitS;
}

// Run the tick of every window whose deadline has passed.
template <typename Plat>
void RunLoopTickDue(App* app) {
    double now = TimeNow();
    for (int i = 0; i < len(app->windows); i++) {
        Window* w = app->windows[i];
        Plat* plat = w->plat;
        if (!plat) {
            continue;
        }
        // Both re-arm through PlatSetTimer.
        if (plat->nextFrame > 0 && now >= plat->nextFrame) {
            plat->nextFrame = 0;
            WindowFrameTick(w);
        } else if (plat->nextTick > 0 && now >= plat->nextTick) {
            WindowTimerTick(w);
        }
    }
}

} // namespace gpui
#endif // GPUI_GPUI_WINDOW_LOOP_H_
