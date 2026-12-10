#include "gpui/driver.h"

#if GPUI_DRIVER_RUNTIME

#include "gpui/driver_recording.h"
#include "gpui/driver_transport.h"
#include "sys/executor.h"

#include <stdio.h>
#include <stdlib.h>

namespace gpui {

// The UI owns the session. The worker's mutex protects the single request
// and reply in flight, plus the time when the next UI step can run.
struct DriverRuntime {
    Mutex mutex;
    CondVar changed;
    DriverSession session;
    Str mode;
    Str request;
    Str reply;
    double nextAt = 0;
    bool waitingForFrame = false;
    bool waitingForStep = false;
    bool replyReady = false;
    bool quit = false;
    bool stopping = false;
    bool workerDone = false;
    bool detached = false;

    ~DriverRuntime() {
        StrFree(mode);
        StrFree(request);
        StrFree(reply);
    }
};

// The executor and the platform event loop already share one main thread.
// Posted wakes consult the active runtime there, with no captured lifetime.
static DriverRuntime* gActiveDriver = nullptr;

static Str DriverMode() {
    Str mode(getenv("GPUI_KIT_DRIVER"));
    if (StrEq(mode, StrL("stdin"))) return mode;
    if (StrStartsWith(mode, StrL("socket:")) && len(mode) > 7) return mode;
    return {};
}

bool DriverBackgroundRequested() {
    return DriverMode().s &&
           !StrEq(Str(getenv("GPUI_KIT_DRIVER_FOREGROUND")), StrL("1"));
}

void DriverPrepareWindow(int* w, int* h, WinOpts* options) {
    if (!DriverMode().s) return;
    if (DriverBackgroundRequested() && DriverSetBackground(true)) {
        options->focus = false;
    }
    const char* size = getenv("GPUI_KIT_DRIVER_SIZE");
    int width = 0;
    int height = 0;
    char extra = 0;
    if (size && sscanf(size, "%dx%d%c", &width, &height, &extra) == 2 &&
        width > 0 && height > 0) {
        *w = width;
        *h = height;
    }
}

static bool DriverStopped(void* user) {
    auto* runtime = (DriverRuntime*)user;
    runtime->mutex.Lock();
    bool stopping = runtime->stopping;
    runtime->mutex.Unlock();
    return stopping;
}

static void DriverPump(void*) {
    DriverRuntime* runtime = gActiveDriver;
    if (!runtime) return;
    runtime->mutex.Lock();
    Str request = runtime->request;
    runtime->request = {};
    bool completingWait = runtime->waitingForFrame;
    bool continuingPace = runtime->waitingForStep;
    runtime->waitingForFrame = false;
    runtime->waitingForStep = false;
    runtime->mutex.Unlock();
    if (!request.s && !completingWait && !continuingPace) return;

    StrBuilder reply;
    auto& session = runtime->session;
    if (!continuingPace) {
        Str command = request;
        if (completingWait) {
            command = session.waitingForRecording ? StrL("record stop")
                                                  : StrL("frame");
        }
        session.Execute(command, &reply);
    }
    StrFree(request);
    int pacingDelay = -1;
    if (len(session.pacedSteps)) {
        pacingDelay = continuingPace ? 0 : session.pacedSteps[0].delayMs;
        while (pacingDelay == 0) pacingDelay = session.RunPacedStep();
    }

    runtime->mutex.Lock();
    if (!continuingPace) {
        StrFree(runtime->reply);
        runtime->reply = reply.TakeStr();
    }
    if (pacingDelay > 0) {
        runtime->waitingForStep = true;
        runtime->nextAt = TimeNow() + (double)pacingDelay / 1000.0;
    } else if (session.waitMs > 0) {
        runtime->waitingForFrame = true;
        runtime->nextAt = TimeNow() + (double)session.waitMs / 1000.0;
    } else {
        if (pacingDelay == -2) {
            StrFree(runtime->reply);
            runtime->reply = StrDup(
                StrL("{\"ok\":false,\"error\":\"the target window closed\"}"));
        }
        runtime->replyReady = true;
        runtime->quit = session.quit;
    }
    runtime->changed.WakeAll();
    runtime->mutex.Unlock();
}

static void DriverWake() {
    ExecPost(MkFunc0(DriverPump, (void*)nullptr));
}

static void DriverQuitAfterReply(void*) {
    DriverRuntime* runtime = gActiveDriver;
    if (!runtime || !runtime->session.quit) return;
    App* app = runtime->session.app;
    if (StrEq(runtime->mode, StrL("stdin")) && runtime->session.failed) {
        app->exitCode = 1;
    }
    AppQuitAll(app);
}

static void DriverQuitAfterTransportFailure(void*) {
    DriverRuntime* runtime = gActiveDriver;
    if (!runtime) return;
    runtime->session.app->exitCode = 1;
    AppQuitAll(runtime->session.app);
}

static bool DriverExchange(DriverRuntime* runtime, Str line, Str* reply) {
    runtime->mutex.Lock();
    if (runtime->stopping) {
        runtime->mutex.Unlock();
        return false;
    }
    runtime->request = StrDup(line);
    runtime->replyReady = false;
    DriverWake();
    while (!runtime->replyReady && !runtime->stopping) {
        int timeout = -1;
        if (runtime->nextAt > 0) {
            double remaining = (runtime->nextAt - TimeNow()) * 1000.0;
            if (remaining <= 0) {
                runtime->nextAt = 0;
                DriverWake();
            } else {
                timeout = remaining < 1000 ? (int)remaining + 1 : 1000;
            }
        }
        runtime->changed.Wait(&runtime->mutex, timeout);
    }
    *reply = runtime->reply;
    runtime->reply = {};
    bool keepGoing = !runtime->quit && !runtime->stopping;
    runtime->mutex.Unlock();
    return keepGoing;
}

static void DriverReadCommands(void* user) {
    auto* runtime = (DriverRuntime*)user;
    StrBuilder error;
    DriverTransport* transport = DriverTransportOpen(runtime->mode, &error);
    if (transport) {
        StrBuilder line;
        for (;;) {
            if (!DriverTransportReadLine(transport, &line, DriverStopped,
                                         runtime)) {
                if (!DriverStopped(runtime) &&
                    StrEq(runtime->mode, StrL("stdin"))) {
                    Str reply;
                    DriverExchange(runtime, StrL("quit"), &reply);
                    StrFree(reply);
                }
                break;
            }
            Str reply;
            bool keepGoing =
                DriverExchange(runtime, Str(line.els, len(line)), &reply);
            if (len(reply)) DriverTransportWriteLine(transport, reply);
            StrFree(reply);
            if (!keepGoing) break;
        }
        DriverTransportClose(transport);
    } else {
        logf("GPUI driver transport: %s\n", Str(error.els, len(error)));
        ExecPost(MkFunc0(DriverQuitAfterTransportFailure, (void*)nullptr));
    }
    runtime->mutex.Lock();
    runtime->workerDone = true;
    bool detached = runtime->detached;
    bool quit = runtime->quit && !runtime->stopping;
    if (quit) ExecPost(MkFunc0(DriverQuitAfterReply, (void*)nullptr));
    runtime->changed.WakeAll();
    runtime->mutex.Unlock();
    if (detached) delete runtime;
}

void DriverWindowReady(Window* win, Str title, int width, int height) {
    Str mode = DriverMode();
    if (!mode.s || !win) return;
    win->driverTitle = StrDup(title);
    win->driverObserved = true;
    if (win->paint.viewW <= 0) win->paint.viewW = (float)width;
    if (win->paint.viewH <= 0) win->paint.viewH = (float)height;
    if (gActiveDriver) return;
    auto* runtime = new DriverRuntime();
    runtime->mode = StrDup(mode);
    runtime->session.app = win->app;
    runtime->session.pace = true;
    gActiveDriver = runtime;
    if (!PlatThreadRun(MkFunc0(DriverReadCommands, (void*)runtime))) {
        gActiveDriver = nullptr;
        delete runtime;
    }
}

void DriverStop(App* app) {
    DriverRuntime* runtime = gActiveDriver;
    if (!runtime || runtime->session.app != app) return;
    gActiveDriver = nullptr;
    DriverRecordingCancel(&runtime->session);
    DriverSetBackground(false);
    runtime->mutex.Lock();
    runtime->stopping = true;
    runtime->changed.WakeAll();
    double deadline = TimeNow() + 0.25;
    while (!runtime->workerDone && TimeNow() < deadline) {
        runtime->changed.Wait(&runtime->mutex, 25);
    }
    bool done = runtime->workerDone;
    runtime->detached = !done;
    runtime->mutex.Unlock();
    if (done) delete runtime;
}

} // namespace gpui

#endif // GPUI_DRIVER_RUNTIME
