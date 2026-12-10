#include "gpui/driver_recording.h"

#if GPUI_DRIVER_RECORDING

#include "base/json.h"
#include "gpui/driver_encoder.h"

#include <math.h>

namespace gpui {

// The UI captures into scratch. A single shared slot holds the newest frame
// so the encoder cannot build an unbounded queue if a write is slow.
struct DriverRecording {
    Mutex mutex;
    CondVar ready;
    DriverEncoder* encoder = nullptr;
    Str path;
    Str error;
    uint8_t* scratch = nullptr;
    uint8_t* pending = nullptr;
    int byteCount = 0;
    int width = 0;
    int height = 0;
    int fps = 30;
    double startedAt = 0;
    int64_t pendingSlot = -1;
    int64_t finalSlot = -1;
    int64_t frames = 0;
    int64_t captured = 0;
    int64_t repeated = 0;
    bool stopping = false;
    bool cancelled = false;
    bool finished = false;
    bool detached = false;
    EntityId timerOwner = {};
    int timer = 0;
    int windowId = 0;

    ~DriverRecording() {
        Free(nullptr, scratch);
        Free(nullptr, pending);
        StrFree(error);
        StrFree(path);
    }

    int64_t SlotAt(double time) const {
        return (int64_t)floor((time - startedAt) * fps);
    }

    void Capture(Window* win) {
        mutex.Lock();
        bool stopped = stopping || finished;
        mutex.Unlock();
        if (stopped) return;
        double now = TimeNow();
        if (!DriverCaptureFrame(win, width, height, scratch)) return;
        mutex.Lock();
        if (!finished) {
            std::swap(scratch, pending);
            pendingSlot = SlotAt(now);
            captured++;
            ready.WakeOne();
        }
        mutex.Unlock();
    }

    void StopTimer(App* app) {
        if (!timerOwner.IsValid()) return;
        for (Window* win : app->windows) {
            if (win && win->driverId == windowId) WindowCancelTimer(win, timer);
        }
        EntityDrop(app, timerOwner);
        timerOwner = {};
        timer = 0;
    }
};

struct DriverRecordingTick {
    DriverRecording* recording = nullptr;
    static void OnTimer(DriverRecordingTick* self, Ctx* cx, const void*) {
        self->recording->Capture(cx->win);
    }
};

static void DriverEncodeRecording(void* data) {
    auto* recording = (DriverRecording*)data;
    int bytes = recording->byteCount;
    auto* prior = (uint8_t*)Alloc(nullptr, bytes);
    auto* newest = (uint8_t*)Alloc(nullptr, bytes);
    bool ok = prior && newest;
    bool hasPrior = false;
    bool stopped = false;
    bool cancelled = false;
    int64_t written = 0;
    int64_t repeats = 0;

    while (ok && !stopped) {
        recording->mutex.Lock();
        while (recording->pendingSlot < 0 && !recording->stopping) {
            recording->ready.Wait(&recording->mutex, -1);
        }
        int64_t slot = recording->pendingSlot;
        if (slot >= 0) {
            std::swap(newest, recording->pending);
            recording->pendingSlot = -1;
        }
        stopped = recording->stopping;
        cancelled = recording->cancelled;
        int64_t end = stopped ? recording->finalSlot : slot;
        recording->mutex.Unlock();
        if (cancelled) break;

        const uint8_t* older = hasPrior ? prior : newest;
        while (written < slot && ok) {
            ok = DriverEncoderWrite(recording->encoder, older, bytes);
            if (ok) {
                written++;
                repeats++;
            }
        }
        if (slot >= 0) {
            if (slot == written && ok) {
                ok = DriverEncoderWrite(recording->encoder, newest, bytes);
                if (ok) written++;
            }
            std::swap(prior, newest);
            hasPrior = true;
        }
        while (stopped && hasPrior && written <= end && ok) {
            ok = DriverEncoderWrite(recording->encoder, prior, bytes);
            if (ok) {
                written++;
                repeats++;
            }
        }
    }
    StrBuilder error;
    if (cancelled || !ok) {
        DriverEncoderCancel(recording->encoder);
        if (!cancelled)
            error.Append(StrL("the encoder could not write a frame"));
    } else if (!DriverEncoderFinish(recording->encoder, &error) &&
               !len(error)) {
        error.Append(StrL("the encoder could not finish"));
    }
    Free(nullptr, newest);
    Free(nullptr, prior);
    recording->mutex.Lock();
    recording->encoder = nullptr;
    recording->error = error.TakeStr();
    recording->frames = written;
    recording->repeated = repeats;
    recording->finished = true;
    bool detached = recording->detached;
    recording->ready.WakeAll();
    recording->mutex.Unlock();
    if (detached) delete recording;
}

const char* DriverRecordingStart(DriverSession* session, Window* win, Str path,
                                 int fps, JsonWriter* reply) {
    if (session->recording) return "a recording is already active";
    float scale = win->paint.dpi > 0 ? win->paint.dpi / 96.f : 1.f;
    int width = (int)roundf(win->paint.viewW * scale);
    int height = (int)roundf(win->paint.viewH * scale);
    int64_t bytes = (int64_t)width * height * 4;
    if (width <= 0 || height <= 0 || bytes > INT32_MAX) {
        return "the window is too large to record";
    }
    auto* recording = new DriverRecording();
    recording->width = width;
    recording->height = height;
    recording->fps = fps;
    recording->byteCount = (int)bytes;
    recording->path = StrDup(path);
    recording->windowId = win->driverId;
    recording->scratch = (uint8_t*)Alloc(nullptr, (int)bytes);
    recording->pending = (uint8_t*)Alloc(nullptr, (int)bytes);
    if (!recording->scratch || !recording->pending) {
        delete recording;
        return "could not allocate recording frames";
    }
    StrBuilder error;
    recording->encoder = DriverEncoderOpen(path, width, height, fps, &error);
    if (!recording->encoder) {
        delete recording;
        return len(error) ? StrDupTemp(Str(error.els, len(error))).s
                          : "could not start the encoder";
    }
    recording->startedAt = TimeNow();
    recording->Capture(win);
    if (recording->pendingSlot < 0) {
        DriverEncoderCancel(recording->encoder);
        delete recording;
        return "could not capture the first frame";
    }
    if (!PlatThreadRun(MkFunc0(DriverEncodeRecording, (void*)recording))) {
        DriverEncoderCancel(recording->encoder);
        delete recording;
        return "could not start the encoder thread";
    }
    auto tick = EntityNewState<DriverRecordingTick>(win->app);
    tick.Get(win->app)->recording = recording;
    recording->timerOwner = tick.id;
    recording->timer =
        WindowSetInterval(win, std::max(1000 / fps, 1),
                          ListenTo(tick, &DriverRecordingTick::OnTimer));
    session->recording = recording;
    reply->String("path", path);
    reply->Number("fps", fps);
    reply->Number("width", width);
    reply->Number("height", height);
    return nullptr;
}

const char* DriverRecordingStop(DriverSession* session, JsonWriter* reply) {
    DriverRecording* recording = session->recording;
    if (!recording) return "no recording is active";
    recording->StopTimer(session->app);
    recording->mutex.Lock();
    if (!recording->stopping) {
        recording->stopping = true;
        recording->finalSlot = recording->SlotAt(TimeNow());
        recording->ready.WakeOne();
    }
    bool finished = recording->finished;
    recording->mutex.Unlock();
    if (!finished) {
        session->waitMs = 16;
        session->waitingForRecording = true;
        return nullptr;
    }
    session->waitingForRecording = false;
    session->recording = nullptr;
    const char* error =
        len(recording->error) ? StrDupTemp(recording->error).s : nullptr;
    if (!error) {
        reply->String("path", recording->path);
        reply->Number("frames", (double)recording->frames);
        reply->Number("captured_frames", (double)recording->captured);
        reply->Number("repeated_frames", (double)recording->repeated);
    }
    delete recording;
    return error;
}

void DriverRecordingCancel(DriverSession* session) {
    DriverRecording* recording = session->recording;
    if (!recording) return;
    session->recording = nullptr;
    recording->StopTimer(session->app);
    recording->mutex.Lock();
    recording->cancelled = true;
    recording->stopping = true;
    bool finished = recording->finished;
    recording->detached = !finished;
    recording->ready.WakeOne();
    recording->mutex.Unlock();
    if (finished) delete recording;
}

} // namespace gpui

#endif // GPUI_DRIVER_RECORDING
