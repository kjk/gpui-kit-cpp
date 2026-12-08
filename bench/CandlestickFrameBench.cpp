/* crates/component/tests/candlestick_bench.rs. Headless frames record the
   chart scene without replaying it on a native target. Memory is the C++
   frame arena; the retained data arrays are built outside measurement. */

#define GPUI_INCLUDE_PRIVATE_API 1
#include "Bench.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

namespace {

constexpr int kCandleWarmup = 20;
constexpr int kCandleFrames = 300;
constexpr float kCandleWidth = 1000;
constexpr float kCandleHeight = 500;
constexpr float kCandleStatusHeight = 20;

enum class CandleScenario {
    Redraw,
    Hover,
    Unchanged
};

struct CandleFrameView {
    float* opens = nullptr;
    float* highs = nullptr;
    float* lows = nullptr;
    float* closes = nullptr;
    const char** labels = nullptr;
    int count = 0;
    int tooltips = 0;

    void Seed(Arena* a, int n) {
        count = n;
        opens = (float*)Alloc(a, 4 * n * (int)sizeof(float));
        highs = opens + n;
        lows = highs + n;
        closes = lows + n;
        labels = (const char**)Alloc(a, n * (int)sizeof(const char*));
        for (int i = 0; i < n; i++) {
            float open = (float)(100. + sin(i * 0.17) * 8.);
            opens[i] = open;
            highs[i] = open + 2;
            lows[i] = open - 2;
            closes[i] = open + (i % 2 == 0 ? 0.75f : -0.75f);
            labels[i] = StrDup(a, fmt("%04d-%02d-%02d", 2000 + i / 336,
                                      i / 28 % 12 + 1, i % 28 + 1))
                            .s;
        }
    }

    static Str Title(Arena*, const void* datum, void* user) {
        ((CandleFrameView*)user)->tooltips++;
        return Str(*(const char* const*)datum);
    }

    static El* Render(CandleFrameView* self, Ctx* cx) {
        return component::CandlestickChart::New(cx, self->opens, self->highs,
                                                self->lows, self->closes,
                                                self->count)
            ->Appear(false)
            ->Labels(self->labels)
            ->TickMargin(self->count / 10)
            ->Data(self->labels)
            ->TooltipTitle(&Title, self)
            ->IntoEl()
            ->W(kCandleWidth)
            ->H(kCandleHeight);
    }
};

struct CandleStatusView {
    int updates = 0;

    static El* Render(CandleStatusView* self, Ctx* cx) {
        return TextEl(cx->a,
                      StrDup(cx->a, fmt("Updated %d times", self->updates)))
            ->H(kCandleStatusHeight);
    }
};

struct CandleDashboard {
    Entity<CandleFrameView> chart;
    Entity<CandleStatusView> status;

    static El* Render(CandleDashboard* self, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->FlexCol()
            ->Child(EntityRender(cx->app, cx->win, cx->a, self->chart.id))
            ->Child(EntityRender(cx->app, cx->win, cx->a, self->status.id));
    }
};

int CompareCandleTimes(const void* lhs, const void* rhs) {
    double a = *(const double*)lhs;
    double b = *(const double*)rhs;
    return (a > b) - (a < b);
}

void MeasureCandleFrames(int n, CandleScenario scenario, const char* name) {
    App* app = TestAppNew();
    component::Init(app);
    // Frames use the simulated test clock, so hover finishes immediately.
    BaseThemeGlobal(app)->plot = base_theme::PlotTheme::New();
    Arena* data = ArenaNew();
    auto dashboard = EntityNew<CandleDashboard>(app);
    CandleDashboard* self = dashboard.Get(app);
    self->chart = EntityNew<CandleFrameView>(app);
    self->status = EntityNew<CandleStatusView>(app);
    CandleFrameView* view = self->chart.Get(app);
    view->Seed(data, n);
    Window* win = TestWindowOpen(app, dashboard, kCandleWidth,
                                 kCandleHeight + kCandleStatusHeight);
    auto move = [&](float x, float y) {
        TestDispatchInputRaw(
            win, InputMouseMove(x, y, false, MouseButton::Left, {}));
    };
    move(-20, -20);
    double us[kCandleFrames];
    uint64_t allocs = 0;
    uint64_t bytes = 0;
    int tooltips = 0;
    for (int frame = 0; frame < kCandleWarmup + kCandleFrames; frame++) {
        TestSimulateNextFrame(win);
        if (scenario == CandleScenario::Hover) {
            move(20.f + (float)(frame * 7 % 960), kCandleHeight / 2);
        } else {
            Ctx change{app, win, win->frameArena, self->chart.id};
            if (scenario == CandleScenario::Unchanged) {
                // The chart data stays put while a sibling changes. C++
                // rebuilds the canvas and reuses layout and scene state.
                self->status.Get(app)->updates++;
                change.self = self->status.id;
            }
            Notify(&change);
        }
        int beforeTooltips = view->tooltips;
        double start = ClockMonotonicSecondsSinceStart();
        scene::FrameBegin(&win->paint);
        TestDraw(win);
        scene::FrameEnd(&win->paint, nullptr);
        double elapsed = ClockMonotonicSecondsSinceStart() - start;
        if (frame >= kCandleWarmup) {
            us[frame - kCandleWarmup] = elapsed * 1000000;
            allocs += win->frameArena->nAllocsSinceReset;
            bytes += ArenaUsed(win->frameArena);
            tooltips += view->tooltips - beforeTooltips;
        }
    }
    if ((scenario == CandleScenario::Hover && tooltips < kCandleFrames) ||
        (scenario != CandleScenario::Hover && tooltips != 0)) {
        Panic("candlestick benchmark recorded unexpected tooltip activity");
    }
    qsort(us, kCandleFrames, sizeof(double), CompareCandleTimes);
    printf("| %d | %s | %.1f | %.1f | %llu | %.1f |\n", n, name,
           us[kCandleFrames / 2], us[kCandleFrames * 95 / 100],
           (unsigned long long)(allocs / kCandleFrames),
           (double)bytes / (kCandleFrames * 1024.0));
    TestAppFree(app);
    ArenaDelete(data);
}

} // namespace

void BenchCandlestickFrames() {
    if (!gBenchFilter || !BenchWanted("candlestick", "candlestick_frames")) {
        return;
    }
    printf(
        "\n| candles | scenario | median us | p95 us | arena allocs/frame | "
        "arena KiB/frame |\n|---|---|---|---|---|---|\n");
    for (int n : {1000, 10000}) {
        MeasureCandleFrames(n, CandleScenario::Redraw, "redraw");
        MeasureCandleFrames(n, CandleScenario::Hover, "hover");
        MeasureCandleFrames(n, CandleScenario::Unchanged, "unchanged chart");
    }
}
