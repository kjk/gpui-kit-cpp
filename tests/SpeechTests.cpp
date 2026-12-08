/* Ported from the tests in crates/ui/src/speech/: level.rs, waveform.rs,
 * state.rs, button.rs and indicator.rs.
 *
 * The state tests run on the test platform. Rust defers a sink's call with
 * cx.defer and times a stop out on the executor; here both ride a window —
 * the call is posted to it and the timeout is its timer — so the fixture
 * opens one, and run_until_parked / advance_clock are the test platform's.
 *
 * system/macos.rs's three tests are of the helpers its recognition joins
 * phrases with, which live in sys/speech_recognizer.h so every platform's
 * test run covers them. */

#include "Test.h"
#include <math.h>
#include <stdlib.h>

using namespace gpui::component;

// ─── level.rs ─────────────────────────────────────────────────────────────

static Vec<int16_t> Tone(int16_t amplitude, int n) {
    Vec<int16_t> out;
    for (int ix = 0; ix < n; ix++) {
        VecAppend(out, (int16_t)(ix % 2 == 0 ? amplitude : -amplitude));
    }
    return out;
}

static bool PushTone(LevelMeter* meter, int16_t amplitude, int n) {
    Vec<int16_t> tone = Tone(amplitude, n);
    return meter->Push(tone.els, len(tone));
}

static void OneLevelPerIntervalAcrossPushes() {
    LevelMeter meter;
    meter.Reset(16000, 1);
    // Two and a half levels' worth of audio in uneven pushes.
    int window = SpeechLevelWindowFor(16000, 1);
    utassert(!PushTone(&meter, 1000, window / 3));
    utassert(PushTone(&meter, 1000, window));
    utassert(PushTone(&meter, 1000, window + window / 6));
    utassert(meter.LevelsLen() == 2);
    float lead = 0;
    utassert(meter.LeadAt(TimeNow(), &lead));
}

static void TheWindowFollowsTheStreamFormat() {
    // 80 ms of 16 kHz mono, and of 48 kHz stereo.
    utassert(SpeechLevelWindowFor(16000, 1) == 1280);
    utassert(SpeechLevelWindowFor(48000, 2) == 7680);
}

static void PeaksRiseFastAndFallSlowly() {
    float up = SpeechLevelSmooth(0.f, 1.f);
    utassert(up >= 0.85f);
    float down = SpeechLevelSmooth(1.f, 0.f);
    utassert(down >= 0.65f);
    utassert(SpeechLevelSmooth(down, 0.f) < down);
}

static void BackgroundNoiseReadsAsSilence() {
    LevelMeter meter;
    meter.Reset(16000, 1);
    // -60 dBFS: below the -50 dB floor of the scale.
    PushTone(&meter, 32, SpeechLevelWindowFor(16000, 1));
    utassert(meter.LevelsLen() == 1 && meter.LevelAt(0) == 0.f);
}

static void LevelMapsDecibelsToTheUnitRange() {
    utassert(SpeechLevelOfRms(0.) == 0.f);
    utassert(SpeechLevelOfRms(1.) == 1.f);
    // -20 dBFS sits at 0.6 on the -50..0 dB scale.
    utassert(fabsf(SpeechLevelOfRms(0.1) - 0.6f) < 0.01f);
}

static void HistoryIsBounded() {
    LevelMeter meter;
    meter.Reset(16000, 1);
    PushTone(&meter, 8000,
             SpeechLevelWindowFor(16000, 1) * (kSpeechLevelHistory + 10));
    utassert(meter.LevelsLen() == kSpeechLevelHistory);
}

static void LevelAtTime(LevelMeter* meter, double at) {
    int window = SpeechLevelWindowFor(16000, 1);
    utassert(meter->PushAt(Tone(1000, window).els, window, at));
}

static bool LeadNear(LevelMeter* meter, double at, float want, float tol) {
    float lead = 0;
    if (!meter->LeadAt(at, &lead)) {
        return false;
    }
    return fabsf(lead - want) < tol;
}

static void ThePlayheadMovesAtAnEvenPaceBetweenLevels() {
    LevelMeter meter;
    meter.Reset(16000, 1);
    double start = TimeNow();
    LevelAtTime(&meter, start);
    utassert(LeadNear(&meter, start, 1.75f, 1e-3f));
    utassert(LeadNear(&meter, start + 0.040, 1.25f, 1e-3f));
    utassert(LeadNear(&meter, start + 0.080, 0.75f, 1e-3f));
    float lead = -1;
    utassert(meter.LeadAt(start + 1.0, &lead));
    utassert(lead == 0.f);
}

static void UnevenArrivalsDoNotJerkThePlayhead() {
    LevelMeter meter;
    meter.Reset(16000, 1);
    double start = TimeNow();
    LevelAtTime(&meter, start);
    float before = 0;
    utassert(meter.LeadAt(start + 0.060, &before));
    LevelAtTime(&meter, start + 0.060);
    float after = 0;
    utassert(meter.LeadAt(start + 0.060, &after));
    utassert(fabsf(after - before - 1.f) < 0.05f);
}

static void ThePlayheadSettlesOnThePaceLevelsArriveAt() {
    const int intervals[] = {72, 92};
    for (int intervalMs : intervals) {
        LevelMeter meter;
        meter.Reset(16000, 1);
        double start = TimeNow();
        for (int ix = 0; ix < 300; ix++) {
            LevelAtTime(&meter, start + ix * (intervalMs / 1000.0));
        }
        double last = start + 299 * (intervalMs / 1000.0);
        utassert(LeadNear(&meter, last, 1.75f, 0.1f));
        utassert(
            LeadNear(&meter, last + (intervalMs / 2) / 1000.0, 1.25f, 0.1f));
    }
}

static void NothingLeadsBeforeTheFirstLevel() {
    LevelMeter meter;
    meter.Reset(16000, 1);
    float lead = 0;
    utassert(!meter.LeadAt(TimeNow(), &lead));
}

// ─── microphone.rs ────────────────────────────────────────────────────────

static void ConverterKeepsRateAndDuplicatesChannels() {
    SpeechAudioConverter converter =
        SpeechAudioConverter::New(16000, AudioFormat::New(16000, 2));
    const float input[] = {0.f, 0.5f, -0.5f};
    Vec<int16_t> output;
    converter.Convert(input, 3, output);
    const int16_t want[] = {0, 0, 16383, 16383, -16383, -16383};
    utassert(len(output) == 6);
    for (int i = 0; i < 6 && i < len(output); i++) {
        utassert(output[i] == want[i]);
    }
}

static void ConverterDownsamplesAcrossChunks() {
    SpeechAudioConverter converter =
        SpeechAudioConverter::New(48000, AudioFormat{});
    float silence[480] = {};
    Vec<int16_t> output;
    for (int i = 0; i < 10; i++) {
        converter.Convert(silence, 480, output);
    }
    // 100 ms at 48 kHz is 100 ms at 16 kHz, whatever the chunking.
    utassert(len(output) == 1600);
}

static void ConverterUpsamples() {
    SpeechAudioConverter converter =
        SpeechAudioConverter::New(8000, AudioFormat{});
    float silence[80] = {};
    Vec<int16_t> output;
    for (int i = 0; i < 10; i++) {
        converter.Convert(silence, 80, output);
    }
    // The first output lands on the first input sample, so the half step
    // before it is never produced.
    utassert(len(output) == 1599);
}

// ─── system/macos.rs ──────────────────────────────────────────────────────

// a_revised_utterance_carries_on
static void ARevisedUtteranceCarriesOn() {
    utassert(!SpeechStartsOver(StrL("Hello word"), StrL("Hello world, how")));
    utassert(!SpeechStartsOver(StrL("Hello world"),
                               StrL("Hello world. How are you")));
    // U+4ECA U+5929 U+5929 U+6C14, then with U+5F88 U+597D after it.
    utassert(!SpeechStartsOver(
        StrL("\xE4\xBB\x8A\xE5\xA4\xA9\xE5\xA4\xA9\xE6\xB0\x94"),
        StrL("\xE4\xBB\x8A\xE5\xA4\xA9\xE5\xA4\xA9\xE6\xB0\x94\xE5\xBE\x88"
             "\xE5\xA5\xBD")));
}

// a_reset_result_starts_over
static void AResetResultStartsOver() {
    utassert(SpeechStartsOver(StrL("Hello world."), StrL("How")));
    // "今天天气很好。" against "明天".
    utassert(SpeechStartsOver(
        StrL("\xE4\xBB\x8A\xE5\xA4\xA9\xE5\xA4\xA9\xE6\xB0\x94\xE5\xBE\x88"
             "\xE5\xA5\xBD\xE3\x80\x82"),
        StrL("\xE6\x98\x8E\xE5\xA4\xA9")));
}

// phrases_are_spaced_by_script
static void PhrasesAreSpacedByScript() {
    utassert(SpeechNeedsSpace('.', 'H'));
    utassert(!SpeechNeedsSpace('d', ','));
    // U+3002 before U+660E, and U+597D before `O`.
    utassert(!SpeechNeedsSpace(0x3002, 0x660E));
    utassert(!SpeechNeedsSpace(0x597D, 'O'));
}

// system/winrt.rs phrase_separator, which upstream has no test for: a space,
// except in languages written without spaces between words.
static void PhraseSeparatorFollowsTheLanguage() {
    utassert(StrEq(SpeechPhraseSeparator(StrL("en-US")), StrL(" ")));
    utassert(StrEq(SpeechPhraseSeparator(StrL("zh-CN")), StrL("")));
    utassert(StrEq(SpeechPhraseSeparator(StrL("JA")), StrL("")));
    utassert(StrEq(SpeechPhraseSeparator(StrL("yue-Hant-HK")), StrL("")));
    utassert(StrEq(SpeechPhraseSeparator(StrL("th")), StrL("")));
    utassert(StrEq(SpeechPhraseSeparator(StrL("zhx")), StrL(" ")));
}

// ─── system/mod.rs ────────────────────────────────────────────────────────

// A SystemRecognizer is a recognizer like any other: one that has no
// platform behind it fails its start as Unsupported and leaves the state
// idle. Which platforms have one is the machine's to say, so this pins only
// what holds everywhere.
static void ASystemRecognizerWithoutAPlatformIsUnsupported() {
    SystemRecognizer system;
    // Not a language any speech pack carries.
    system.Locale(StrL("tlh-Klingon-Nowhere"));
    SpeechRecognizer recognizer = system.AsRecognizer();
    utassert(recognizer.IsSet());
    App* app = TestAppNew();
    utassert(!recognizer.isAvailable(recognizer.data, app));
    RecognitionSession session = {};
    SpeechError error = {};
    utassert(!recognizer
                  .start(recognizer.data, SpeechSink{}, app, &session, &error));
    utassert(error.kind == SpeechErrorKind::Unsupported);
    TestAppFree(app);
}

static void SystemRecognizerListsLocalesInNameOrder() {
    Arena* a = ArenaNew();
    auto locales = SystemRecognizer::SupportedLocales(a);
    for (int i = 0; i < len(locales); i++) {
        utassert(len(locales[i].tag) && len(locales[i].name));
        utassert(i == 0 || StrCmp(locales[i - 1].name, locales[i].name) <= 0);
    }
#if !GPUI_OS_WINDOWS && !GPUI_OS_MAC
    utassert(len(locales) == 0);
#endif
    ArenaDelete(a);
}

// ─── waveform.rs ──────────────────────────────────────────────────────────

static Bounds WaveBounds(float width, float height) {
    return Bounds{10.f, 20.f, width, height};
}

static void AShortHistoryGrowsFromTheTrailingEdge() {
    Bounds bounds = WaveBounds(98.f, 20.f);
    const float levels[] = {0.2f, 0.9f};
    Bounds rects[64];
    int n = SpeechWaveformBarRects(bounds, levels, 2, 0.f, 2.f, 5.f, rects, 64);
    utassert(n == 2);
    utassert(rects[0].x + rects[0].w == bounds.x + bounds.w);
    utassert(rects[0].h == 18.f);
    utassert(rects[1].x + rects[1].w == bounds.x + bounds.w - 7.f);
    utassert(rects[1].h == 4.f);
}

static void ALongHistoryFillsTheWidth() {
    Bounds bounds = WaveBounds(96.f, 20.f);
    float levels[64] = {};
    Bounds rects[64];
    int n =
        SpeechWaveformBarRects(bounds, levels, 64, 0.f, 2.f, 5.f, rects, 64);
    // 96 px at a 7 px pitch fits 14 bars.
    utassert(n == 14);
    for (int i = 0; i < n; i++) {
        utassert(rects[i].x >= bounds.x - 0.5f);
    }
}

static void NothingIsDrawnBeforeAnyAudio() {
    Bounds bounds = WaveBounds(96.f, 20.f);
    Bounds rects[8];
    utassert(SpeechWaveformBarRects(bounds, nullptr, 0, 0.f, 2.f, 5.f, rects,
                                    8) == 0);
}

static void BarsGrowFromTheMidlineAndSilenceIsADot() {
    Bounds bounds = WaveBounds(40.f, 20.f);
    const float levels[] = {0.5f, 0.f};
    Bounds rects[64];
    int n = SpeechWaveformBarRects(bounds, levels, 2, 0.f, 2.f, 5.f, rects, 64);
    utassert(n > 0);
    for (int i = 0; i < n; i++) {
        float middle = rects[i].y + rects[i].h / 2.f;
        utassert(middle == 30.f);
        utassert(rects[i].h >= 2.f);
    }
}

static void ScrollingMovesBarsTowardTheLeadingEdge() {
    Bounds bounds = WaveBounds(40.f, 20.f);
    const float levels[] = {1, 1, 1, 1, 1, 1, 1, 1};
    Bounds still[64];
    Bounds moving[64];
    int nStill =
        SpeechWaveformBarRects(bounds, levels, 8, 0.f, 2.f, 5.f, still, 64);
    int nMoving =
        SpeechWaveformBarRects(bounds, levels, 8, 0.5f, 2.f, 5.f, moving, 64);
    utassert(nStill > 0 && nMoving > 0);
    utassert(still[0].x - moving[0].x == 3.5f);
    for (int i = 0; i < nMoving; i++) {
        utassert(moving[i].x >= bounds.x - 0.5f);
    }
}

static void ABarPastTheTrailingEdgeIsLeftOutUntilItSlidesIn() {
    Bounds bounds = WaveBounds(40.f, 20.f);
    const float levels[] = {1.f, 0.5f};
    Bounds out[8];
    int nOut =
        SpeechWaveformBarRects(bounds, levels, 2, -1.f, 2.f, 5.f, out, 8);
    utassert(nOut == 1);
    utassert(out[0].x + out[0].w == bounds.x + bounds.w);
    Bounds entering[8];
    int nIn =
        SpeechWaveformBarRects(bounds, levels, 2, -0.2f, 2.f, 5.f, entering, 8);
    utassert(nIn == 2);
    utassert(entering[0].x < bounds.x + bounds.w);
}

// ─── state.rs ─────────────────────────────────────────────────────────────

namespace {

struct Recorded {
    SpeechSink sink = {};
    bool hasSink = false;
    int samples = 0;
    bool finished = false;
    bool dropped = false;
};

struct FakeRecognizer {
    Recorded recorded;
    bool failToStart = false;

    static bool Start(void* data, SpeechSink sink, App*,
                      RecognitionSession* out, SpeechError* error) {
        FakeRecognizer* self = (FakeRecognizer*)data;
        if (self->failToStart) {
            *error = SpeechError::Recognizer(StrL("offline"));
            return false;
        }
        self->recorded = Recorded{};
        self->recorded.sink = sink;
        self->recorded.hasSink = true;
        out->data = &self->recorded;
        out->pushAudio = &FakeRecognizer::PushAudio;
        out->finish = &FakeRecognizer::Finish;
        out->drop = &FakeRecognizer::Drop;
        return true;
    }
    static void PushAudio(void* data, const int16_t*, int count, App*) {
        ((Recorded*)data)->samples += count;
    }
    static void Finish(void* data, App*) { ((Recorded*)data)->finished = true; }
    static void Drop(void* data) { ((Recorded*)data)->dropped = true; }

    SpeechRecognizer AsRecognizer() {
        SpeechRecognizer r;
        r.data = this;
        r.start = &FakeRecognizer::Start;
        return r;
    }
};

struct FakeInput {
    AudioSink sink = {};
    bool hasSink = false;
    bool capturing = false;

    static bool Start(void* data, AudioFormat, AudioSink sink, App*,
                      AudioCapture* out, SpeechError*) {
        FakeInput* self = (FakeInput*)data;
        self->sink = sink;
        self->hasSink = true;
        self->capturing = true;
        out->data = self;
        out->stop = &FakeInput::Stop;
        return true;
    }
    static void Stop(void* data) { ((FakeInput*)data)->capturing = false; }

    AudioInput AsInput() {
        AudioInput input;
        input.data = this;
        input.start = &FakeInput::Start;
        return input;
    }
};

struct SpeechBlank {
    static El* Render(SpeechBlank*, Ctx* cx) { return Div(cx->a); }
};

// Events so far, as short labels.
struct SpeechLog {
    struct Entry {
        char label[96] = {};
    };
    Vec<Entry> entries;

    static void OnEvent(SpeechLog* self, Ctx*, const SpeechEvent* ev) {
        Arena* tmp = GetTempArena();
        Str label;
        switch (ev->kind) {
            case SpeechEventKind::Started:
                label = StrL("started");
                break;
            case SpeechEventKind::Partial:
                label = fmt("partial:%s", ev->text);
                break;
            case SpeechEventKind::Final:
                label = fmt("final:%s", ev->text);
                break;
            case SpeechEventKind::Cancelled:
                label = StrL("cancelled");
                break;
            case SpeechEventKind::Error:
                label = fmt("error:%s", ev->error.Display(tmp));
                break;
        }
        Entry entry;
        int n = len(label) < 95 ? len(label) : 95;
        memcpy(entry.label, label.s, (size_t)n);
        VecAppend(self->entries, entry);
    }
};

struct SpeechFixture {
    App* app = nullptr;
    Window* win = nullptr;
    Arena* a = nullptr;
    Ctx cx = {};
    FakeRecognizer recognizer;
    FakeInput input;
    Entity<SpeechState> state = {};
    Entity<SpeechLog> log = {};

    explicit SpeechFixture(bool failToStart = false) {
        recognizer.failToStart = failToStart;
        app = TestAppNew();
        win = TestWindowOpen(app, EntityNew<SpeechBlank>(app));
        a = ArenaNew();
        cx = {app, win, a, {}};
        state = SpeechStateNew(app);
        state.Get(app)
            ->Recognizer(recognizer.AsRecognizer())
            ->Input(input.AsInput())
            ->StopTimeout(1000);
        log = EntityNewState<SpeechLog>(app);
        SubscribeTo(app, state, log, &SpeechLog::OnEvent);
    }

    ~SpeechFixture() {
        TestAppFree(app);
        ArenaDelete(a);
    }

    SpeechState* S() { return state.Get(app); }
    SpeechSink Sink() { return recognizer.recorded.sink; }
    AudioSink Audio() { return input.sink; }
    SpeechStatus Status() { return S()->Status(); }

    // take_events, against `want`.
    bool TakeEventsAre(std::initializer_list<const char*> want) {
        SpeechLog* l = log.Get(app);
        bool same = len(l->entries) == (int)want.size();
        int i = 0;
        for (const char* w : want) {
            if (same && !StrEq(Str(l->entries[i].label), w)) {
                same = false;
            }
            i++;
        }
        l->entries.len = 0;
        return same;
    }

    bool LastEventIs(const char* want) {
        SpeechLog* l = log.Get(app);
        int n = len(l->entries);
        return n > 0 && StrEq(Str(l->entries[n - 1].label), want);
    }
};

} // namespace

static void SessionRunsFromStartToFinal() {
    SpeechFixture f;

    f.S()->Start(&f.cx);
    utassert(f.Status() == SpeechStatus::Connecting);
    utassert(f.input.capturing);

    f.Sink().Ready(f.app);
    {
        // Two levels' worth: 80 ms is 1 280 samples at 16 kHz.
        Vec<int16_t> half;
        for (int i = 0; i < 2560; i++) {
            VecAppend(half, (int16_t)(32767 / 2));
        }
        f.Audio().Push(half.els, len(half), f.app);
    }
    f.Sink().Hypothesis(StrL("hello"), f.app);
    TestRunUntilParked(f.app);
    utassert(f.Status() == SpeechStatus::Recording);
    utassert(f.recognizer.recorded.samples == 2560);
    utassert(f.S()->LevelsLen() == 2);
    utassert(f.S()->LevelAt(0) > 0.5f);

    f.Sink().Phrase(StrL("Hello."), f.app);
    f.Sink().Hypothesis(StrL(" How"), f.app);
    TestRunUntilParked(f.app);
    utassert(StrEq(f.S()->TranscriptTemp(), "Hello. How"));

    f.S()->Stop(&f.cx);
    utassert(f.Status() == SpeechStatus::Stopping);
    // "stop releases the microphone"
    utassert(!f.input.capturing);
    utassert(f.recognizer.recorded.finished);

    f.Sink().Phrase(StrL(" How are you?"), f.app);
    f.Sink().Finish(f.app);
    TestRunUntilParked(f.app);
    utassert(f.Status() == SpeechStatus::Idle);
    utassert(f.recognizer.recorded.dropped);
    utassert(f.TakeEventsAre({
        "started",
        "partial:hello",
        "partial:Hello.",
        "partial:Hello. How",
        "partial:Hello. How are you?",
        "final:Hello. How are you?",
    }));
}

static void StopEndsWithTheTranscriptSoFarAfterTheTimeout() {
    SpeechFixture f;
    f.S()->Start(&f.cx);
    f.Sink().Hypothesis(StrL("half a sentence"), f.app);
    TestRunUntilParked(f.app);

    f.S()->Stop(&f.cx);
    TestAdvanceClock(f.app, 900);
    utassert(f.Status() == SpeechStatus::Stopping);
    TestAdvanceClock(f.app, 200);
    TestRunUntilParked(f.app);

    utassert(f.Status() == SpeechStatus::Idle);
    utassert(f.LastEventIs("final:half a sentence"));
}

static void CancelDiscardsTheSessionAndIgnoresLateResults() {
    SpeechFixture f;
    f.S()->Start(&f.cx);
    SpeechSink stale = f.Sink();
    stale.Phrase(StrL("draft"), f.app);
    TestRunUntilParked(f.app);

    f.S()->Cancel(&f.cx);
    utassert(f.Status() == SpeechStatus::Idle);
    utassert(!f.input.capturing);
    utassert(f.recognizer.recorded.dropped);

    // A new session must not pick up the old session's results.
    f.S()->Start(&f.cx);
    stale.Phrase(StrL("late"), f.app);
    stale.Finish(f.app);
    TestRunUntilParked(f.app);

    utassert(f.Status() == SpeechStatus::Connecting);
    utassert(len(f.S()->TranscriptTemp()) == 0);
    utassert(
        f.TakeEventsAre({"started", "partial:draft", "cancelled", "started"}));
}

static void InputErrorEndsTheSession() {
    SpeechFixture f;
    f.S()->Start(&f.cx);
    f.Audio().Error(SpeechError::NoInputDevice(), f.app);
    TestRunUntilParked(f.app);

    utassert(f.Status() == SpeechStatus::Idle);
    utassert(f.recognizer.recorded.dropped);
    utassert(f.TakeEventsAre(
        {"started", "error:no audio input device is available"}));
}

static void RecognizerThatFailsToStartLeavesTheStateIdle() {
    SpeechFixture f(true);
    f.S()->Start(&f.cx);

    utassert(f.Status() == SpeechStatus::Idle);
    // "the input never starts"
    utassert(!f.input.capturing);
    utassert(f.TakeEventsAre({"error:speech recognition failed: offline"}));
}

static void StateWithoutARecognizerIsUnsupported() {
    App* app = TestAppNew();
    FakeInput input;
    Entity<SpeechState> state = SpeechStateNew(app);
    state.Get(app)->Input(input.AsInput())->SystemFallback(false);
    utassert(!state.Get(app)->HasRecognizer());
    utassert(!state.Get(app)->IsAvailable(app));
    TestAppFree(app);
}

// ─── button.rs ────────────────────────────────────────────────────────────

static void TestSpeechButtonBuilder() {
    App* app = TestAppNew();
    Arena* a = ArenaNew();
    Ctx cx = {app, nullptr, a, {}};
    Entity<SpeechState> state = SpeechStateNew(app);
    state.Get(app)->SystemFallback(false);
    SpeechButton* button = SpeechButton::New(&cx, state)
                               ->WithSize(UiSize::Small)
                               ->Disabled(true)
                               ->ShowWhenUnsupported(true);

    utassert(button->size == UiSize::Small);
    utassert(button->disabled);
    utassert(button->showWhenUnsupported);
    utassert(StrEq(button->id,
                   fmt("speech-button-%d-%u", state.id.index, state.id.gen)));
    ArenaDelete(a);
    TestAppFree(app);
}

// ─── indicator.rs ─────────────────────────────────────────────────────────

static bool HeightsEqual(const float* a, const float* b) {
    for (int i = 0; i < kSpeechIndicatorBars; i++) {
        if (a[i] != b[i]) {
            return false;
        }
    }
    return true;
}

static void TheBarsAreDotsBeforeAnyAudio() {
    float heights[kSpeechIndicatorBars];
    SpeechIndicatorBarHeights(nullptr, 0, 0, false, 0, heights);
    for (int i = 0; i < kSpeechIndicatorBars; i++) {
        utassert(heights[i] == 0.f);
    }
    float one[] = {0.5f};
    SpeechIndicatorBarHeights(one, 1, 1, false, 0, heights);
    for (int i = 0; i < kSpeechIndicatorBars; i++) {
        utassert(heights[i] == 0.f);
    }
}

static void TheBarsFollowALoudVoiceFullestInTheMiddle() {
    float levels[8];
    for (int i = 0; i < 8; i++) {
        levels[i] = 1.f;
    }
    float heights[kSpeechIndicatorBars];
    SpeechIndicatorBarHeights(levels, 8, 8, true, 0.f, heights);
    const float weights[kSpeechIndicatorBars] = {0.65f, 1.f, 0.85f, 0.55f};
    utassert(HeightsEqual(heights, weights));
}

static void TheBarsRiseOneAfterAnother() {
    // A voice that has only just started reaches the bar without lag first
    // and the most lagging bar last.
    float levels[] = {0.f, 0.f, 0.f, 1.f};
    float heights[kSpeechIndicatorBars];
    SpeechIndicatorBarHeights(levels, 4, 4, true, 0.f, heights);
    utassert(heights[1] > 0.9f);
    utassert(heights[0] < heights[1]);
    utassert(heights[3] < heights[2]);
}

static void TheBarsGlideBetweenLevels() {
    float levels[] = {0.f, 1.f};
    float atEdge[kSpeechIndicatorBars];
    float between[kSpeechIndicatorBars];
    float behind[kSpeechIndicatorBars];
    SpeechIndicatorBarHeights(levels, 2, 2, true, 0.f, atEdge);
    SpeechIndicatorBarHeights(levels, 2, 2, true, 0.5f, between);
    SpeechIndicatorBarHeights(levels, 2, 2, true, 1.f, behind);
    utassert(behind[1] < between[1] && between[1] < atEdge[1]);
}

static void TheBarsBreatheInSilenceButStayLow() {
    float silence[8] = {};
    float early[kSpeechIndicatorBars];
    float later[kSpeechIndicatorBars];
    SpeechIndicatorBarHeights(silence, 8, 8, true, 0.f, early);
    SpeechIndicatorBarHeights(silence, 8, 12, true, 0.f, later);
    utassert(!HeightsEqual(early, later));
    for (int i = 0; i < kSpeechIndicatorBars; i++) {
        utassert(early[i] <= 0.12f);
        utassert(later[i] <= 0.12f);
    }
}

static void BarsSitSideBySideAroundTheCenterAndGrowFromTheMidline() {
    float heights[] = {0.f, 1.f, 0.5f, 0.f};
    Bounds rects[kSpeechIndicatorBars];
    SpeechIndicatorBarRects(Bounds{0, 0, 24, 24}, heights, rects);
    float span = rects[0].x + (rects[3].x + rects[3].w);
    utassert(span > 24.f - 0.01f && span < 24.f + 0.01f);
    for (int i = 0; i < kSpeechIndicatorBars; i++) {
        float centerY = rects[i].y + rects[i].h / 2.f;
        utassert(centerY > 12.f - 0.01f && centerY < 12.f + 0.01f);
        utassert(rects[i].h >= rects[i].w);
    }
    utassert(rects[1].h > rects[2].h);
    utassert(rects[2].h > rects[0].h);
}

// ─── surface.rs ───────────────────────────────────────────────────────────

static LevelMeter LoudMeter(int count) {
    LevelMeter meter;
    meter.Reset(16000, 1);
    int n = 1280 * count;
    int16_t* tone = new int16_t[n];
    for (int ix = 0; ix < n; ix++) {
        tone[ix] = (int16_t)(ix % 2 == 0 ? 8000 : -8000);
    }
    meter.Push(tone, n);
    delete[] tone;
    return meter;
}

static double RunSurface(LiquidSurface* surface, const LevelMeter* meter,
                         double start, float secs) {
    double now = start;
    int frames = (int)(secs * 60.f);
    for (int i = 0; i < frames; i++) {
        now += 1.0 / 60.0;
        surface->Advance(now, 300.f, meter);
    }
    return now;
}

static float MaxAbs(const float* heights, int n) {
    float m = 0.f;
    for (int i = 0; i < n; i++) {
        float a = heights[i] < 0.f ? -heights[i] : heights[i];
        if (a > m) {
            m = a;
        }
    }
    return m;
}

static bool AllZero(const float* heights, int n) {
    for (int i = 0; i < n; i++) {
        if (heights[i] != 0.f) {
            return false;
        }
    }
    return true;
}

static void SilenceStaysFlat() {
    LevelMeter meter;
    meter.Reset(16000, 1);
    LiquidSurface surface;
    RunSurface(&surface, &meter, 0, 1.f);
    utassert(surface.n == 100);
    utassert(AllZero(surface.heights, surface.n));
    surface.Free();
}

static void SoundSendsWavesFromTheMiddleTowardTheEdges() {
    LevelMeter meter = LoudMeter(4);
    LiquidSurface surface;
    double start = 0;
    surface.Advance(start, 300.f, &meter);
    double now = RunSurface(&surface, &meter, start, 0.1f);
    float middle = 0.f;
    for (int i = 40; i < 60; i++) {
        float a =
            surface.heights[i] < 0 ? -surface.heights[i] : surface.heights[i];
        if (a > middle) {
            middle = a;
        }
    }
    utassert(middle > 0.05f);
    float early =
        surface.heights[5] < 0 ? -surface.heights[5] : surface.heights[5];
    float reached = 0.f;
    for (int i = 0; i < 60; i++) {
        now += 1.0 / 60.0;
        surface.Advance(now, 300.f, &meter);
        float a =
            surface.heights[5] < 0 ? -surface.heights[5] : surface.heights[5];
        if (a > reached) {
            reached = a;
        }
    }
    float bar = early > 0.01f ? early : 0.01f;
    utassert(reached > bar);
    surface.Free();
}

static void TheEdgesStayAtRestAndTheSurfaceStaysBounded() {
    LevelMeter meter = LoudMeter(8);
    LiquidSurface surface;
    RunSurface(&surface, &meter, 0, 5.f);
    utassert(surface.heights[0] == 0.f);
    utassert(surface.heights[surface.n - 1] == 0.f);
    utassert(MaxAbs(surface.heights, surface.n) < 2.f);
    surface.Free();
}

static void TheSurfaceSettlesAfterTheSoundStops() {
    LiquidSurface surface;
    LevelMeter loud = LoudMeter(4);
    double now = RunSurface(&surface, &loud, 0, 1.f);
    LevelMeter quiet;
    quiet.Reset(16000, 1);
    RunSurface(&surface, &quiet, now, 4.f);
    utassert(MaxAbs(surface.heights, surface.n) < 0.02f);
    surface.Free();
}

static void AChangeOfWidthStartsFromRest() {
    LevelMeter meter = LoudMeter(4);
    LiquidSurface surface;
    double now = RunSurface(&surface, &meter, 0, 0.5f);
    surface.Advance(now, 600.f, &meter);
    utassert(surface.n == 200);
    utassert(AllZero(surface.heights, surface.n));
    surface.Free();
}

static bool HeightsMatch(const float* a, int na, const float* b, int nb) {
    if (na != nb) {
        return false;
    }
    for (int i = 0; i < na; i++) {
        if (a[i] != b[i]) {
            return false;
        }
    }
    return true;
}

static void WaveformsOfDifferentWidthsKeepTheirOwnSurfaces() {
    LevelMeter meter = LoudMeter(4);
    LiquidSurfaces surfaces;
    LiquidSurface narrow;
    LiquidSurface wide;
    double now = 0;
    for (int i = 0; i < 60; i++) {
        now += 1.0 / 60.0;
        surfaces.Advance(now, 300.f, &meter);
        surfaces.Advance(now, 600.f, &meter);
        narrow.Advance(now, 300.f, &meter);
        wide.Advance(now, 600.f, &meter);
    }
    int nNarrow = 0;
    int nWide = 0;
    const float* gotNarrow = surfaces.Heights(300.f, &nNarrow);
    const float* gotWide = surfaces.Heights(600.f, &nWide);
    utassert(HeightsMatch(gotNarrow, nNarrow, narrow.heights, narrow.n));
    utassert(HeightsMatch(gotWide, nWide, wide.heights, wide.n));
    float at = wide.heights[80] < 0 ? -wide.heights[80] : wide.heights[80];
    utassert(at > 0.01f);
    surfaces.Free();
    narrow.Free();
    wide.Free();
}

static void AWidthNoLongerDrawnIsDropped() {
    LevelMeter meter = LoudMeter(4);
    LiquidSurfaces surfaces;
    double now = 10;
    surfaces.Advance(now, 300.f, &meter);
    surfaces.Advance(now + 0.1, 600.f, &meter);
    int n = 0;
    utassert(surfaces.Heights(300.f, &n) != nullptr);
    utassert(n > 0);
    surfaces.Advance(now + 1.0, 600.f, &meter);
    utassert(surfaces.Heights(300.f, &n) == nullptr);
    const float* wide = surfaces.Heights(600.f, &n);
    utassert(wide != nullptr);
    utassert(n == 200);
    surfaces.Free();
}

static void ReducedMotionRipplesInPlaceWithTheLevel() {
    float quiet[kSpeechStillPoints];
    SpeechStillHeights(0.f, quiet);
    utassert(AllZero(quiet, kSpeechStillPoints));
    float loud[kSpeechStillPoints];
    SpeechStillHeights(1.f, loud);
    float mid = loud[kSpeechStillPoints / 2];
    if (mid < 0.f) {
        mid = -mid;
    }
    utassert(mid > 0.5f);
    float edge = loud[0] < 0.f ? -loud[0] : loud[0];
    utassert(edge < 0.05f);
}

static void TheTaperHoldsTheEdges() {
    utassert(SpeechEdgeTaper(0.f) == 0.f);
    float atEnd = SpeechEdgeTaper(1.f);
    utassert(atEnd >= 0.f && atEnd < 0.01f);
    float mid = SpeechEdgeTaper(0.5f);
    utassert(mid > 1.f - 1e-6f && mid < 1.f + 1e-6f);
    utassert(SpeechEdgeTaper(0.1f) > 0.6f);
}

static void ASurfaceAtRestIsAFlatLineAcrossTheMidline() {
    Bounds bounds = WaveBounds(96.f, 20.f);
    Point points[64];
    int n = SpeechSurfacePoints(bounds, nullptr, 0, points, 64);
    utassert(n == 32);
    utassert(points[0].x == bounds.x && points[0].y == 30.f);
    utassert(points[31].x == bounds.x + bounds.w && points[31].y == 30.f);
    for (int i = 0; i < n; i++) {
        utassert(points[i].y == 30.f);
    }
}

static void ASurfaceLineSwellsInTheMiddleAndThinsAtTheEnds() {
    Bounds bounds = WaveBounds(96.f, 20.f);
    Point points[64];
    int n = SpeechSurfacePoints(bounds, nullptr, 0, points, 64);
    Point top[64];
    Point bottom[64];
    SpeechSurfaceRibbon(points, n, 4.f, top, bottom);
    auto width = [&](int ix) { return bottom[ix].y - top[ix].y; };
    int middle = n / 2;
    float end = width(0);
    utassert(end > 1.f - 0.01f && end < 1.f + 0.01f);
    float other = width(n - 1);
    utassert(other > 1.f - 0.01f && other < 1.f + 0.01f);
    utassert(width(middle) > 3.9f);
    utassert(width(4) > width(0) && width(middle) > width(4));
}

static void ASurfaceLineKeepsItsWidthAcrossASteepWave() {
    Point points[3] = {Point{0, 0}, Point{1, 1}, Point{2, 2}};
    Point top[3];
    Point bottom[3];
    SpeechSurfaceRibbon(points, 3, 4.f, top, bottom);
    float dx = bottom[1].x - top[1].x;
    float dy = bottom[1].y - top[1].y;
    float length = sqrtf(dx * dx + dy * dy);
    utassert(length > 4.f - 0.01f && length < 4.f + 0.01f);
}

static void ASurfaceMeetsTheEdgesAtRestAndKeepsItsCrestsInside() {
    float heights[] = {5.f, -5.f, 5.f, -5.f, 5.f};
    Bounds bounds = WaveBounds(96.f, 20.f);
    Point points[8];
    int n = SpeechSurfacePoints(bounds, heights, 5, points, 8);
    utassert(n == 5);
    utassert(points[0].y == 30.f);
    float edge = points[4].y - 30.f;
    if (edge < 0.f) {
        edge = -edge;
    }
    utassert(edge < 0.1f);
    for (int i = 0; i < n; i++) {
        float d = points[i].y - 30.f;
        if (d < 0.f) {
            d = -d;
        }
        utassert(d <= 20.f * 0.42f);
    }
    utassert(points[1].y < 30.f && points[2].y > 30.f);
}

// responsibility.rs: a process that already carries
// SPEECH_RESPONSIBILITY_DISCLAIMED does not relaunch. Setting the variable
// is the only path safe to drive from the suite; the spawn itself is macOS.
static void AlreadyDisclaimedKeepsRunning() {
#if GPUI_OS_WINDOWS
    _putenv("SPEECH_RESPONSIBILITY_DISCLAIMED=1");
#else
    setenv("SPEECH_RESPONSIBILITY_DISCLAIMED", "1", 1);
#endif
    int status = 7;
    utassert(PlatDisclaimSpeechResponsibility(0, nullptr, &status));
    utassert(status == 7);
#if GPUI_OS_WINDOWS
    _putenv("SPEECH_RESPONSIBILITY_DISCLAIMED=");
#else
    unsetenv("SPEECH_RESPONSIBILITY_DISCLAIMED");
#endif
}

static void SystemRecognizerOwnsAndReplacesExpectedPhrases() {
    component::SystemRecognizer system;
    char mutablePhrase[] = "Product name";
    Str phrases[] = {Str(mutablePhrase), StrL("caf\xc3\xa9")};
    system.platformMade = true;
    utassert(system.ExpectedPhrases(phrases, dimofi(phrases)) == &system);
    mutablePhrase[0] = 'p';
    utassert(!system.platformMade);
    utassert(len(system.expectedPhrases) == 2);
    if (len(system.expectedPhrases) == 2) {
        utassert(StrEq(system.expectedPhrases[0], StrL("Product name")));
        system.ExpectedPhrases(system.expectedPhrases.els + 1, 1);
    }
    utassert(len(system.expectedPhrases) == 1 &&
             StrEq(system.expectedPhrases[0], StrL("caf\xc3\xa9")));
    system.ExpectedPhrases(nullptr, 0);
    utassert(len(system.expectedPhrases) == 0);
}

void TestSpeech() {
    TestSuite("speech");
    AlreadyDisclaimedKeepsRunning();
    OneLevelPerIntervalAcrossPushes();
    TheWindowFollowsTheStreamFormat();
    PeaksRiseFastAndFallSlowly();
    BackgroundNoiseReadsAsSilence();
    LevelMapsDecibelsToTheUnitRange();
    HistoryIsBounded();
    ThePlayheadMovesAtAnEvenPaceBetweenLevels();
    UnevenArrivalsDoNotJerkThePlayhead();
    ThePlayheadSettlesOnThePaceLevelsArriveAt();
    NothingLeadsBeforeTheFirstLevel();
    ConverterKeepsRateAndDuplicatesChannels();
    ConverterDownsamplesAcrossChunks();
    ConverterUpsamples();
    ARevisedUtteranceCarriesOn();
    AResetResultStartsOver();
    PhrasesAreSpacedByScript();
    PhraseSeparatorFollowsTheLanguage();
    ASystemRecognizerWithoutAPlatformIsUnsupported();
    SystemRecognizerListsLocalesInNameOrder();
    SystemRecognizerOwnsAndReplacesExpectedPhrases();
    AShortHistoryGrowsFromTheTrailingEdge();
    ALongHistoryFillsTheWidth();
    NothingIsDrawnBeforeAnyAudio();
    BarsGrowFromTheMidlineAndSilenceIsADot();
    ScrollingMovesBarsTowardTheLeadingEdge();
    ABarPastTheTrailingEdgeIsLeftOutUntilItSlidesIn();
    SessionRunsFromStartToFinal();
    StopEndsWithTheTranscriptSoFarAfterTheTimeout();
    CancelDiscardsTheSessionAndIgnoresLateResults();
    InputErrorEndsTheSession();
    RecognizerThatFailsToStartLeavesTheStateIdle();
    StateWithoutARecognizerIsUnsupported();
    TestSpeechButtonBuilder();
    TheBarsAreDotsBeforeAnyAudio();
    TheBarsFollowALoudVoiceFullestInTheMiddle();
    TheBarsRiseOneAfterAnother();
    TheBarsGlideBetweenLevels();
    TheBarsBreatheInSilenceButStayLow();
    BarsSitSideBySideAroundTheCenterAndGrowFromTheMidline();
    SilenceStaysFlat();
    SoundSendsWavesFromTheMiddleTowardTheEdges();
    TheEdgesStayAtRestAndTheSurfaceStaysBounded();
    TheSurfaceSettlesAfterTheSoundStops();
    AChangeOfWidthStartsFromRest();
    WaveformsOfDifferentWidthsKeepTheirOwnSurfaces();
    AWidthNoLongerDrawnIsDropped();
    ReducedMotionRipplesInPlaceWithTheLevel();
    TheTaperHoldsTheEdges();
    ASurfaceAtRestIsAFlatLineAcrossTheMidline();
    ASurfaceLineSwellsInTheMiddleAndThinsAtTheEnds();
    ASurfaceLineKeepsItsWidthAcrossASteepWave();
    ASurfaceMeetsTheEdgesAtRestAndKeepsItsCrestsInside();
}
