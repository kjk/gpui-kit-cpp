#include "base/motion.h"
#include "gpui/platform.h"

#include <math.h>

namespace gpui {

// A float that is neither NaN nor an infinity. `f32::is_finite` in Rust,
// written out rather than reaching for <cmath>'s isfinite, which a fast-math
// build is allowed to fold away.
static bool FiniteF(float v) {
    return v - v == 0.f;
}

uint32_t MotionId(Str id) {
    return (uint32_t)HashClickId(id);
}

uint32_t MotionName(Ctx* cx, Str name) {
    return KeyedName(cx, name);
}

uint32_t MotionId(Str id, Str channel) {
    // ElementId::NamedChild(id, channel): the channel is part of the key, so
    // one element can transition its fill and its offset separately.
    return (uint32_t)HashClickId(id) * 31u + (uint32_t)HashClickId(channel);
}

motion::TransitionId::TransitionId(Str id) : key(MotionId(id)) {}

motion::TransitionId::TransitionId(Str id, Str channel)
    : key(MotionId(id, channel)) {}

// ─── motion/easing.rs ─────────────────────────────────────────────────────

const char* EasingErrorMessage(EasingError e) {
    switch (e) {
        case EasingError::InvalidBezierX:
        case EasingError::InvalidBezierControlPoint:
            return "cubic Bézier control points must be finite and x must be "
                   "within 0..=1";
        case EasingError::InvalidStepCount:
            return "step easing requires a valid step count";
        case EasingError::InvalidLinearStops:
            return "linear easing stops are invalid";
    }
    return "";
}

EasingResult Easing::CubicBezier(float x1, float y1, float x2, float y2) {
    EasingResult r;
    if (!FiniteF(x1) || !FiniteF(x2) || x1 < 0.f || x1 > 1.f || x2 < 0.f ||
        x2 > 1.f || !FiniteF(y1) || !FiniteF(y2)) {
        r.error = EasingError::InvalidBezierControlPoint;
        return r;
    }
    Easing e = Of(EasingKind::CubicBezier);
    e.x1 = x1;
    e.y1 = y1;
    e.x2 = x2;
    e.y2 = y2;
    r.ok = true;
    r.value = e;
    return r;
}

EasingResult Easing::Steps(uint32_t count, StepPosition position) {
    EasingResult r;
    if (count == 0 || (position == StepPosition::JumpNone && count == 1)) {
        r.error = EasingError::InvalidStepCount;
        return r;
    }
    Easing e = Of(EasingKind::Steps);
    e.count = count;
    e.position = position;
    r.ok = true;
    r.value = e;
    return r;
}

EasingResult Easing::LinearStops(Arena* a, const LinearStop* stops,
                                 int32_t len) {
    EasingResult r;
    if (len < 2 || !a) {
        r.error = EasingError::InvalidLinearStops;
        return r;
    }
    for (int32_t i = 0; i < len; i++) {
        if (!FiniteF(stops[i].output) ||
            (stops[i].hasInput && !FiniteF(stops[i].input))) {
            r.error = EasingError::InvalidLinearStops;
            return r;
        }
    }
    // The resolved pairs, and the inputs while they are still being filled
    // in. Rust mutates the caller's Vec; the input here is borrowed, so the
    // working copy is the arena array the result keeps.
    float* pairs = (float*)Alloc(a, (int)sizeof(float) * len * 2);
    if (!pairs) {
        r.error = EasingError::InvalidLinearStops;
        return r;
    }
    bool* has = (bool*)Alloc(a, (int)sizeof(bool) * len);
    if (!has) {
        r.error = EasingError::InvalidLinearStops;
        return r;
    }
    for (int32_t i = 0; i < len; i++) {
        pairs[i * 2] = stops[i].input;
        pairs[i * 2 + 1] = stops[i].output;
        has[i] = stops[i].hasInput;
    }
    // An omitted first position is 0 and an omitted last one is 1, so the
    // curve always spans the whole progress.
    int32_t last = len - 1;
    if (!has[0]) {
        pairs[0] = 0.f;
        has[0] = true;
    }
    if (!has[last]) {
        pairs[last * 2] = 1.f;
        has[last] = true;
    }
    // Every run of omitted positions is spread evenly between the two given
    // ones around it.
    int32_t anchor = 0;
    while (anchor < last) {
        int32_t next = -1;
        for (int32_t ix = anchor + 1; ix <= last; ix++) {
            if (has[ix]) {
                next = ix;
                break;
            }
        }
        if (next < 0) {
            r.error = EasingError::InvalidLinearStops;
            return r;
        }
        float from = pairs[anchor * 2];
        float to = pairs[next * 2];
        if (from < 0.f || from > 1.f || to < 0.f || to > 1.f || to < from) {
            r.error = EasingError::InvalidLinearStops;
            return r;
        }
        float span = (float)(next - anchor);
        for (int32_t ix = anchor + 1; ix < next; ix++) {
            float offset = (float)(ix - anchor);
            pairs[ix * 2] = from + (to - from) * offset / span;
            has[ix] = true;
        }
        anchor = next;
    }
    Easing e = Of(EasingKind::LinearStops);
    e.stops = pairs;
    e.stopsLen = len;
    r.ok = true;
    r.value = e;
    return r;
}

float Easing::Sample(float progress) const {
    progress = ClampF01(progress);
    switch (kind) {
        case EasingKind::Linear:
            return progress;
        case EasingKind::Ease:
            return gpui::CubicBezier(0.25f, 0.1f, 0.25f, 1.f, progress);
        case EasingKind::EaseIn:
            return gpui::CubicBezier(0.42f, 0.f, 1.f, 1.f, progress);
        case EasingKind::EaseOut:
            return gpui::CubicBezier(0.f, 0.f, 0.58f, 1.f, progress);
        case EasingKind::EaseInOut:
            return gpui::CubicBezier(0.42f, 0.f, 0.58f, 1.f, progress);
        case EasingKind::CubicBezier:
            return gpui::UnclampedCubicBezier(x1, y1, x2, y2, progress);
        case EasingKind::Steps: {
            float steps = (float)count;
            float jumps = steps;
            float offset = 0.f;
            switch (position) {
                case StepPosition::JumpStart:
                    jumps = steps;
                    offset = 1.f;
                    break;
                case StepPosition::JumpEnd:
                    jumps = steps;
                    offset = 0.f;
                    break;
                case StepPosition::JumpNone:
                    jumps = steps - 1.f;
                    offset = 0.f;
                    break;
                case StepPosition::JumpBoth:
                    jumps = steps + 1.f;
                    offset = 1.f;
                    break;
            }
            // One JumpNone step has no jump. Built directly, past the
            // constructor, it samples as linear (easing.rs).
            if (jumps == 0.f) {
                return progress;
            }
            float step = floorf(progress * steps) + offset;
            step = ClampF(step, 0.f, jumps);
            return step / jumps;
        }
        case EasingKind::LinearStops: {
            // No stops, built directly rather than through LinearStops(),
            // samples as linear.
            if (!stops || stopsLen <= 0) {
                return progress;
            }
            // partition_point(|(input, _)| *input <= progress).
            int32_t upper = 0;
            while (upper < stopsLen && stops[upper * 2] <= progress) {
                upper++;
            }
            if (upper == 0) {
                return stops[1];
            }
            if (upper == stopsLen) {
                return stops[(stopsLen - 1) * 2 + 1];
            }
            float ax = stops[(upper - 1) * 2];
            float ay = stops[(upper - 1) * 2 + 1];
            float bx = stops[upper * 2];
            float by = stops[upper * 2 + 1];
            if (ax == bx) {
                return by;
            }
            return ay + (by - ay) * ((progress - ax) / (bx - ax));
        }
        case EasingKind::Custom:
            return custom ? custom(progress) : progress;
    }
    return progress;
}

// ─── motion/timing.rs ─────────────────────────────────────────────────────

bool SignedDuration::ActiveElapsed(float elapsedMs, float* out) const {
    if (negative) {
        // A negative delay starts the motion inside its active interval.
        *out = elapsedMs + ms;
        return true;
    }
    // checked_sub: nothing yet while the delay is still running.
    if (elapsedMs < ms) {
        return false;
    }
    *out = elapsedMs - ms;
    return true;
}

float Timing::Directed(uint64_t iteration, float progress) const {
    bool reverse = false;
    switch (direction) {
        case PlaybackDirection::Normal:
            reverse = false;
            break;
        case PlaybackDirection::Reverse:
            reverse = true;
            break;
        case PlaybackDirection::Alternate:
            reverse = iteration % 2 == 1;
            break;
        case PlaybackDirection::AlternateReverse:
            reverse = iteration % 2 == 0;
            break;
    }
    return reverse ? 1.f - progress : progress;
}

TimingSample Timing::AfterSample(uint64_t count) const {
    uint64_t iteration = count > 0 ? count - 1 : 0;
    float progress = count > 0 ? 1.f : 0.f;
    TimingSample s;
    s.phase = MotionPhase::After;
    s.directedProgress = easing.Sample(Directed(iteration, progress));
    s.iteration = iteration;
    s.active = false;
    s.finished = true;
    return s;
}

TimingSample Timing::Sample(float elapsedMs) const {
    float active = 0;
    if (!delay.ActiveElapsed(elapsedMs, &active)) {
        TimingSample s;
        s.phase = MotionPhase::Before;
        s.directedProgress = easing.Sample(Directed(0, 0.f));
        return s;
    }
    bool finite = !iterations.infinite;
    uint64_t count = iterations.count;
    if (durationMs <= 0 || (finite && count == 0)) {
        return AfterSample(finite ? count : 1);
    }
    if (active < 0) {
        active = 0;
    }
    // Rust works in whole nanoseconds; this is the same arithmetic in
    // milliseconds, in double so a long-running infinite playback keeps its
    // precision across the modulo.
    double elapsed = (double)active;
    double duration = (double)durationMs;
    if (finite && elapsed >= duration * (double)count) {
        return AfterSample(count);
    }
    double whole = floor(elapsed / duration);
    uint64_t iteration = whole > 0 ? (uint64_t)whole : 0;
    double within = elapsed - whole * duration;
    float progress = (float)(within / duration);
    TimingSample s;
    s.phase = MotionPhase::Active;
    s.directedProgress = easing.Sample(Directed(iteration, progress));
    s.iteration = iteration;
    s.active = true;
    s.finished = false;
    return s;
}

// ─── motion/stagger.rs ────────────────────────────────────────────────────

float Stagger::Delay(int32_t index, int32_t count) const {
    if (count <= 0) {
        return 0.f;
    }
    if (index > count - 1) {
        index = count - 1;
    }
    if (index < 0) {
        index = 0;
    }
    int32_t from = 0;
    switch (origin.kind) {
        case StaggerOrigin::First:
            from = 0;
            break;
        case StaggerOrigin::Last:
            from = count - 1;
            break;
        case StaggerOrigin::Center:
            from = (count - 1) / 2;
            break;
        case StaggerOrigin::Index:
            from = origin.index < count - 1 ? origin.index : count - 1;
            if (from < 0) {
                from = 0;
            }
            break;
    }
    int32_t distance = index - from;
    if (distance < 0) {
        distance = -distance;
    }
    return intervalMs * (float)distance;
}

// ─── motion.rs ────────────────────────────────────────────────────────────

float MotionProgress(const Motion& m, float elapsedMs, float durationMs,
                     MotionStatus* status) {
    float active = 0;
    if (!m.Delay().ActiveElapsed(elapsedMs, &active)) {
        *status = MotionStatus::Delayed;
        return 0.f;
    }
    if (durationMs <= 0 || active >= durationMs) {
        *status = MotionStatus::Finished;
        return 1.f;
    }
    *status = MotionStatus::Running;
    return active / durationMs;
}

float MotionSample(const Motion& m, float progress) {
    return m.easing.Sample(progress);
}

static bool gReduced = false;
static bool gHasSystemMotionPreference = false;
static bool gSystemMotionPreference = false;
static bool gOverride = false;
static bool gFollowing = false;

struct AppReduceMotion {
    bool overridden = false;
    bool reduced = false;
};

bool MotionReduced(const App* app) {
    if (const auto* motion = AppGlobalGet<AppReduceMotion>(app)) {
        if (motion->overridden || !gHasSystemMotionPreference) {
            return motion->reduced;
        }
        return gSystemMotionPreference;
    }
    return gReduced;
}

void MotionSetReduced(bool on, App* app) {
    bool changed = app && MotionReduced(app) != on;
    if (auto* motion = AppGlobalEnsure<AppReduceMotion>(app)) {
        motion->reduced = on;
        motion->overridden = true;
        if (changed) {
            AppRefreshWindows(app);
        }
        return;
    }
    gReduced = on;
    // An explicit choice, including the same value the flag already holds.
    // The system reading must not put it back.
    gOverride = true;
}

void MotionResetReduceForTest() {
    gReduced = false;
    gHasSystemMotionPreference = false;
    gSystemMotionPreference = false;
    gOverride = false;
}

void ApplyReduceMotionPreference(bool reduce) {
    gHasSystemMotionPreference = true;
    gSystemMotionPreference = reduce;
    if (!gOverride) {
        gReduced = reduce;
    }
}

void ApplySystemReduceMotion() {
    if (TestPlatformNow(nullptr)) {
        return;
    }
    bool reduce = false;
    if (PlatReduceMotionKnown(&reduce)) {
        ApplyReduceMotionPreference(reduce);
    }
    if (!gFollowing) {
        gFollowing = true;
        PlatReduceMotionFollow(&ApplyReduceMotionPreference);
    }
}

void SetReduceMotionPreference(ReduceMotionPreference preference, App* app) {
    if (preference != ReduceMotionPreference::System) {
        MotionSetReduced(preference == ReduceMotionPreference::Reduce, app);
        return;
    }
    bool current = MotionReduced(app);
    if (auto* motion = AppGlobalEnsure<AppReduceMotion>(app)) {
        motion->overridden = false;
        motion->reduced = current;
    } else {
        gOverride = false;
        if (gHasSystemMotionPreference) {
            gReduced = gSystemMotionPreference;
        }
    }
    ApplySystemReduceMotion();
    if (app && MotionReduced(app) != current) {
        AppRefreshWindows(app);
    }
}

// The clock a loop or a one-shot runs on: when it started, and nothing else —
// neither has a target to leave from.
struct MotionLoopState {
    double startedAt = 0;
    double wakeAt = 0;
    bool init = false;
};

static double SampleAnimation(Ctx* cx, MotionLoopState* state, double period,
                              double now, MotionCadence cadence) {
    double progress = fmax(0.0, now - state->startedAt) / period;
    if (cadence.steps) {
        double step = floor(progress * cadence.steps);
        double interval = period / cadence.steps;
        double next = state->startedAt + (step + 1.0) * interval;
        // The inverse calculation can round just below the exact boundary.
        if (next <= now) {
            step += 1.0;
            next = state->startedAt + (step + 1.0) * interval;
        }
        state->wakeAt = next;
        if (next <= now) {
            MotionWantsFrame(cx);
        } else {
            WindowRequestAnimationFrameAt(cx->win, next);
        }
        return step / cadence.steps;
    }

    if (isfinite(cadence.maxFps) && cadence.maxFps > 0) {
        double proposed = now + 1.0 / cadence.maxFps;
        if (state->wakeAt <= now || proposed < state->wakeAt) {
            state->wakeAt = proposed;
        }
        WindowRequestAnimationFrameAt(cx->win, state->wakeAt);
    } else {
        state->wakeAt = 0;
        MotionWantsFrame(cx);
    }
    return progress;
}

// Existing callers such as Dialog and Sheet choose their reduced-motion
// policy before sampling this timeline. GPUI's AnimationElement applies
// its own policy when it samples the timeline.
float MotionAppear(Ctx* cx, uint32_t key, float durationMs, EaseFn ease,
                   MotionCadence cadence) {
    if (!(durationMs > 0) || !isfinite(durationMs)) {
        return 1.f;
    }
    auto* st =
        (MotionLoopState*)MotionSlot(cx, key, (int)sizeof(MotionLoopState));
    if (!st) {
        return 1.f;
    }
    double now = MotionNow(cx);
    if (!st->init) {
        st->init = true;
        st->startedAt = now;
    }
    double period = (double)durationMs * 0.001;
    if (now >= st->startedAt + period) {
        return 1.f;
    }
    float t = (float)SampleAnimation(cx, st, period, now, cadence);
    return ease ? ease(t) : t;
}

float MotionRepeat(Ctx* cx, uint32_t key, float periodMs, EaseFn ease,
                   MotionCadence cadence) {
    if (!(periodMs > 0) || !isfinite(periodMs)) {
        return 0.f;
    }
    auto* st =
        (MotionLoopState*)MotionSlot(cx, key, (int)sizeof(MotionLoopState));
    if (!st) {
        return 0.f;
    }
    double now = MotionNow(cx);
    if (!st->init) {
        st->init = true;
        st->startedAt = now;
    }
    double progress =
        SampleAnimation(cx, st, (double)periodMs * 0.001, now, cadence);
    // Drop whole turns before converting the phase to float.
    float phase = (float)fmod(progress, 1.0);
    return ease ? ease(phase) : phase;
}

double MotionNow(Ctx* cx) {
    // The frame's own instant, which WindowDrawFrame stamps before it renders.
    if (cx && cx->win && cx->win->frameNow > 0) {
        return cx->win->frameNow;
    }
    return TimeNow();
}

void* MotionSlot(Ctx* cx, uint32_t key, int size) {
    return cx ? WindowMotionState(cx->win, key, size) : nullptr;
}

void MotionWantsFrame(Ctx* cx) {
    if (cx) {
        WindowRequestAnimationFrame(cx->win);
    }
}

// ─── animate_keyframes ────────────────────────────────────────────────────

TimingSample AnimateKeyframesSample(Ctx* cx, uint32_t key, const Timing& timing,
                                    MotionStatus* status, bool* reduced) {
    TimingSample sample;
    auto* st =
        (KeyframePlayback*)MotionSlot(cx, key, (int)sizeof(KeyframePlayback));
    double now = MotionNow(cx);
    if (st && !st->init) {
        st->init = true;
        st->startedAt = now;
    }
    if (MotionReduced(cx ? cx->app : nullptr)) {
        // A keyframe playback under reduced motion shows its end state and
        // asks for nothing.
        *reduced = true;
        *status = MotionStatus::Finished;
        return sample;
    }
    *reduced = false;
    float elapsedMs = st ? (float)((now - st->startedAt) * 1000.0) : 0.f;
    if (elapsedMs < 0) {
        elapsedMs = 0;
    }
    sample = timing.Sample(elapsedMs);
    switch (sample.phase) {
        case MotionPhase::Before:
            *status = MotionStatus::Delayed;
            break;
        case MotionPhase::Active:
            *status = MotionStatus::Running;
            break;
        case MotionPhase::After:
            *status = MotionStatus::Finished;
            break;
    }
    if (*status == MotionStatus::Delayed || *status == MotionStatus::Running) {
        MotionWantsFrame(cx);
    }
    return sample;
}

// ─── motion/presence.rs ───────────────────────────────────────────────────

static PresenceSample PresenceStable(bool present) {
    PresenceSample s;
    s.phase = present ? PresencePhase::Present : PresencePhase::Absent;
    s.progress = present ? 1.f : 0.f;
    s.status = MotionStatus::Finished;
    return s;
}

PresenceSample PresenceAdvance(PresenceState* st, bool present,
                               const motion::Transition& transition, double now,
                               bool reduced) {
    float target = present ? 1.f : 0.f;
    if (!st->init) {
        // Unlike a value transition, presence always starts from absent: a
        // surface that is present on its first frame still enters.
        st->init = true;
        st->from = 0.f;
        st->target = target;
        st->startedAt = now;
        st->reversingFactor = 1.f;
        st->durationMs = transition.durationMs;
    }
    if (reduced || transition.durationMs <= 0) {
        if (st->from != target || st->target != target) {
            st->from = target;
            st->target = target;
            st->startedAt = now;
            st->reversingFactor = 1.f;
            st->durationMs = transition.durationMs;
        }
        return PresenceStable(present);
    }
    double elapsedS = now - st->startedAt;
    float elapsedMs = elapsedS > 0 ? (float)(elapsedS * 1000.0) : 0.f;
    MotionStatus status;
    float progress =
        MotionProgress(transition, elapsedMs, st->durationMs, &status);
    float eased = MotionSample(transition, progress);
    float sampled = st->from + (st->target - st->from) * eased;
    float value = sampled;
    if (st->target != target) {
        bool reversing = target == st->from;
        float factor = 1.f;
        if (reversing) {
            factor = ClampF01(fabsf(eased * st->reversingFactor +
                                    (1.f - st->reversingFactor)));
        }
        float duration = transition.durationMs * factor;
        st->from = sampled;
        st->target = target;
        st->startedAt = now;
        st->reversingFactor = factor;
        st->durationMs = duration;
        MotionStatus initialStatus;
        float initial =
            MotionProgress(transition, 0.f, duration, &initialStatus);
        value =
            sampled + (target - sampled) * MotionSample(transition, initial);
        status = initialStatus;
    } else if (st->from == st->target) {
        // Nothing in flight: a presence first sampled absent recorded 0 -> 0
        // and is settled, not Exiting until the duration runs out.
        return PresenceStable(present);
    }
    if (status == MotionStatus::Finished) {
        return PresenceStable(present);
    }
    PresenceSample out;
    out.phase = present ? PresencePhase::Entering : PresencePhase::Exiting;
    out.progress = value;
    out.status = status;
    return out;
}

PresenceSample Presence::Sample(Ctx* cx) const {
    auto* st = (PresenceState*)MotionSlot(cx, key, (int)sizeof(PresenceState));
    if (!st) {
        return PresenceStable(present);
    }
    PresenceSample s = PresenceAdvance(st, present, transition, MotionNow(cx),
                                       MotionReduced(cx ? cx->app : nullptr));
    if (s.status == MotionStatus::Delayed ||
        s.status == MotionStatus::Running) {
        MotionWantsFrame(cx);
    }
    return s;
}

// ─── motion/reveal.rs ─────────────────────────────────────────────────────

// The measured natural height of one reveal, kept where GPUI keeps the
// element state Rust's `with_element_state` reaches for.
MotionRevealState* MotionRevealStateOf(Ctx* cx, Str id) {
    return (MotionRevealState*)MotionSlot(cx, MotionName(cx, id),
                                          (int)sizeof(MotionRevealState));
}

El* MotionReveal::New(Ctx* cx, Str id, float progress, El* child) {
    Arena* a = cx->a;
    progress = ClampF01(progress);
    MotionRevealState* st = MotionRevealStateOf(cx, id);
    // reveal.rs lays the child out as a root in the box's width
    // (`layout_as_root` against a definite width): a child with no width of
    // its own takes the width of its content, not the box's, so it is not
    // stretched across it.
    El* box = Div(a)->W(kFill)->ClipY()->FlexCol()->ItemsStart();
    if (!st) {
        return box->Child(child);
    }
    // The measured height is only used by the next layout, so ask for that
    // frame, or the new height never gets painted.
    if (st->measured.h > 0 && st->measured.h != st->height) {
        st->height = st->measured.h;
        st->hasHeight = true;
        MotionWantsFrame(cx);
    }
    // No stored height yet: stay closed. The child is measured beside the
    // box (shrink 0, so a zero box does not crush it) and the next frame
    // uses that height. Growing to the content on this frame is the jump
    // reopening_an_unmounted_panel_starts_collapsed rejects.
    box->H(st->hasHeight ? st->height * progress : 0.f);
    if (child) {
        child->Shrink0()->BoundsOut(&st->measured);
        box->Child(child);
    }
    // Progress 0 still measures and does not paint, so the content leaves
    // Tab order, hit testing and the accessibility tree.
    if (progress == 0.f) {
        box->style.revealCollapsed = true;
    }
    return box;
}

// ─── springs ──────────────────────────────────────────────────────────────

const char* SpringErrorMessage(SpringError e) {
    switch (e) {
        case SpringError::InvalidDamping:
            return "spring damping must be finite and non-negative";
        case SpringError::InvalidEpsilon:
            return "spring epsilon must be finite and greater than zero";
    }
    return "";
}

SpringResult Spring::TryWithDamping(float ratio) const {
    SpringResult r;
    if (!FiniteF(ratio) || ratio < 0.f) {
        r.error = SpringError::InvalidDamping;
        return r;
    }
    r.ok = true;
    r.value = *this;
    r.value.damping = ratio;
    return r;
}

Spring Spring::WithDamping(float ratio) const {
    // Rust panics here; there are no exceptions in this tree, so an invalid
    // ratio leaves the spring as it was rather than taking the process down.
    // TryWithDamping is the checked form for a value that is not a constant.
    SpringResult r = TryWithDamping(ratio);
    return r.ok ? r.value : *this;
}

SpringResult Spring::TryWithEpsilon(float eps) const {
    SpringResult r;
    if (!FiniteF(eps) || eps <= 0.f) {
        r.error = SpringError::InvalidEpsilon;
        return r;
    }
    r.ok = true;
    r.value = *this;
    r.value.epsilon = eps;
    return r;
}

Spring Spring::WithEpsilon(float eps) const {
    SpringResult r = TryWithEpsilon(eps);
    return r.ok ? r.value : *this;
}

// The damped harmonic oscillator, stepped exactly rather than integrated: at
// these frame times an Euler step visibly changes the motion with the frame
// rate, and the closed form does not. Mass is 1, so the stiffness is w0 * w0
// and the damping coefficient 2 * zeta * w0.
//
// x is the displacement from the target, v the velocity. Each case is the
// standard solution of x'' + 2*zeta*w0*x' + w0^2*x = 0 for the initial
// conditions (x, v).
static void SpringStepExact(float w0, float zeta, float dt, float* x,
                            float* v) {
    float x0 = *x;
    float v0 = *v;
    if (dt <= 0 || w0 <= 0) {
        return;
    }
    if (zeta < 1.f - 1e-4f) {
        // Underdamped: it passes the target and comes back.
        float wd = w0 * sqrtf(1.f - zeta * zeta);
        float e = expf(-zeta * w0 * dt);
        float c1 = x0;
        float c2 = (v0 + zeta * w0 * x0) / wd;
        float cosd = cosf(wd * dt);
        float sind = sinf(wd * dt);
        *x = e * (c1 * cosd + c2 * sind);
        *v = e * ((c2 * wd - zeta * w0 * c1) * cosd -
                  (c1 * wd + zeta * w0 * c2) * sind);
        return;
    }
    if (zeta > 1.f + 1e-4f) {
        // Overdamped: two real rates, and it crawls in on the slower one.
        float r = w0 * sqrtf(zeta * zeta - 1.f);
        float r1 = -zeta * w0 + r;
        float r2 = -zeta * w0 - r;
        float c2 = (v0 - r1 * x0) / (r2 - r1);
        float c1 = x0 - c2;
        float e1 = expf(r1 * dt);
        float e2 = expf(r2 * dt);
        *x = c1 * e1 + c2 * e2;
        *v = c1 * r1 * e1 + c2 * r2 * e2;
        return;
    }
    // Critically damped, which is the default: the fastest approach that
    // never passes the target.
    float e = expf(-w0 * dt);
    float c = v0 + w0 * x0;
    *x = (x0 + c * dt) * e;
    *v = (v0 - c * w0 * dt) * e;
}

SpringStep SpringAdvance(SpringState* st, float target, const Spring& s,
                         double now, bool reduced) {
    SpringStep out;
    out.value = target;
    if (!st->init) {
        st->init = true;
        st->position = target;
        st->velocity = 0;
        st->target = target;
        st->updatedAt = now;
        return out;
    }
    // The common case by far: a spring nothing is moving. It has no state to
    // advance and no frame to ask for.
    if (st->position == target && st->velocity == 0) {
        st->target = target;
        st->updatedAt = now;
        return out;
    }
    if (reduced || !s.travel || s.responseMs <= 0) {
        st->position = target;
        st->velocity = 0;
        st->target = target;
        st->updatedAt = now;
        return out;
    }
    // Over the frame that just elapsed, which the *previous* target governed,
    // before adopting the new one for the frame to come. That is what carries
    // the velocity through a reversal.
    float dt = (float)(now - st->updatedAt);
    if (dt < 0) {
        dt = 0;
    }
    // A tab out and back is not a frame's worth of motion to catch up on.
    if (dt > 0.1f) {
        dt = 0.1f;
    }
    float w0 = 6.2831853f / (s.responseMs / 1000.f);
    float x = st->position - st->target;
    float v = st->velocity;
    SpringStepExact(w0, s.damping, dt, &x, &v);
    float position = st->target + x;
    st->target = target;
    st->updatedAt = now;
    // Settled: within epsilon of the target, and slow enough that what is
    // left to travel is inside it too — a velocity in units per second is
    // read as the distance one response period of it would cover.
    float rest = position - target;
    float restAbs = rest < 0 ? -rest : rest;
    float speed = v < 0 ? -v : v;
    if (restAbs <= s.epsilon && speed * (s.responseMs / 1000.f) <= s.epsilon) {
        st->position = target;
        st->velocity = 0;
        out.value = target;
        return out;
    }
    st->position = position;
    st->velocity = v;
    out.value = position;
    out.running = true;
    return out;
}

float SpringValue(Ctx* cx, uint32_t key, float target, const Spring& s) {
    auto* st = (SpringState*)MotionSlot(cx, key, (int)sizeof(SpringState));
    if (!st) {
        return target;
    }
    SpringStep step = SpringAdvance(st, target, s, MotionNow(cx),
                                    MotionReduced(cx ? cx->app : nullptr));
    if (step.running) {
        MotionWantsFrame(cx);
    }
    return step.value;
}

} // namespace gpui
