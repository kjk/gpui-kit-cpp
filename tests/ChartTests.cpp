/* crates/ui/src/chart/{radar,sankey,scatter}_chart.rs: public label values
   and scatter placement. */

#include "Test.h"

#include <math.h>

using namespace gpui::component;

static bool ChartColorEq(Rgba a, Rgba b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static void RadarLabelsRetainTextAndElements() {
    RadarLabel text = RadarLabel::Text(StrL("Sales"));
    El element = {};
    RadarLabel custom = RadarLabel::Element(&element);
    utassert(text.kind == RadarLabel::Kind::Text);
    utassert(base::StrEq(text.text, StrL("Sales")));
    utassert(text.element == nullptr);
    utassert(custom.kind == RadarLabel::Kind::Element);
    utassert(custom.element == &element);
    utassert(!custom.text.s);

    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    float values[3] = {1, 2, 3};
    El* labelElement =
        Div(a)->FlexCol()->Child(TextEl(a, StrL("custom label")));
    RadarLabel labels[3] = {RadarLabel::Text(StrL("one")),
                            RadarLabel::Element(labelElement),
                            RadarLabel::Text(StrL("three"))};
    Rgba red = RgbaHex(0xff0000);
    RadarChart* chart = RadarChart::New(&cx, values, 3)
                            ->Labels(labels)
                            ->LabelColor(red)
                            ->LabelGap(17)
                            ->GridLevels(0);
    El* root = chart->IntoEl();
    utassert(chart->labels == labels);
    utassert(chart->hasLabelColor);
    utassert(ChartColorEq(chart->labelColor, red));
    utassertnear(chart->labelGap, 17);
    utassert(chart->gridLevels == 1);
    utassert(root->customPaint != nullptr);
    utassert(root->customUser == chart);
    utassert(root->first == labelElement);
    utassert(labelElement->style.absolute);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

static void PlainRadarLabelsProjectToTheTaggedValue() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    float values[3] = {1, 2, 3};
    const char* names[3] = {"one", "two", "three"};
    RadarChart* chart = RadarChart::New(&cx, values, 3)->Labels(names);
    utassert(chart->labels != nullptr);
    for (int i = 0; i < 3; i++) {
        utassert(chart->labels[i].kind == RadarLabel::Kind::Text);
        utassert(base::StrEq(chart->labels[i].text, names[i]));
    }

    AppGlobalClear(&app);
    ArenaDelete(a);
}

static void SankeyLabelsCarryIndependentStylesAndDoNotCap() {
    Rgba red = RgbaHex(0xff0000);
    SankeyLabel plain = SankeyLabel::New(StrL("a"));
    SankeyLabel styled = SankeyLabel::New(StrL("b")).Color(red).FontSize(14);
    utassert(base::StrEq(plain.text, StrL("a")));
    utassert(!plain.hasColor);
    utassert(plain.fontSize == 0);
    // plot/label.rs: TEXT_SIZE 10 + TEXT_GAP 2.
    utassertnear(plain.LineHeight(), 12);
    utassert(styled.hasColor);
    utassert(ChartColorEq(styled.color, red));
    utassertnear(styled.LineHeight(), 16);

    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    SankeyChart* chart = SankeyChart::New(&cx)->Node(StrL("ignored"));
    for (int i = 0; i < 40; i++) {
        chart->CustomLabel(i & 1 ? styled : plain);
    }
    const SankeyChartNode& node = chart->nodes[0];
    utassert(node.hasCustomLabels);
    utassert(len(node.labels) == 40);
    utassert(base::StrEq(node.labels[0].text, StrL("a")));
    utassert(base::StrEq(node.labels[39].text, StrL("b")));
    utassertnear(node.labels[39].fontSize, 14);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

static void PlotPathCachesFollowShapeKeysAndSlots() {
    ShapeKey a = ShapeKey::New(7);
    a.PointValue({1, 2}).Float(3);
    ShapeKey same = ShapeKey::New(7);
    same.PointValue({1, 2}).Float(3);
    ShapeKey moved = ShapeKey::New(7);
    moved.PointValue({1, 4}).Float(3);
    utassert(a.Finish() == same.Finish());
    utassert(a.Finish() != moved.Finish());

    PathCaches caches;
    PathCache* first = caches.Slot(2);
    utassert(first && !first->IsWarm());
    utassert(!first->Touch(a.Finish()));
    utassert(first->Touch(a.Finish()));
    utassert(!first->Touch(moved.Finish()));
    PathCache* pairA = nullptr;
    PathCache* pairB = nullptr;
    caches.SlotPair(3, &pairA, &pairB);
    utassert(pairA == caches.Slot(6));
    utassert(pairB == caches.Slot(7));
}

static void UnchangedPlotLabelsKeepTheScene() {
#if GPUI_OS_WINDOWS
    TestSuite("plot label scene stability");
    PaintApp* app = PaintAppNew();
    utassert(app);
    if (!app) {
        return;
    }
    Arena* arena = ArenaNew();
    PaintCtx paint = {};
    paint.pa = app;
    paint.viewW = 320;
    paint.viewH = 200;
    paint.opacity = 1;
    component::plot::PlotLabel labels = component::plot::PlotLabel::New(arena);
    component::plot::Text label = component::plot::Text::New(
        StrL("axis label"), Point{100, 20}, Rgba8(0, 0, 0, 255));
    label.Align(component::plot::PlotTextAlign::Center);
    labels.Add(label);
    for (int frame = 0; frame < 5; frame++) {
        TextMeasBeginFrame(&paint);
        scene::FrameBegin(&paint);
        // Colour and alignment change drawing. The label's own font weight
        // also changes the shape (plot/label.rs
        // a_label_is_shaped_at_its_own_weight).
        if (frame == 2) {
            labels.items[0].color = Rgba8(255, 0, 0, 255);
        } else if (frame == 3) {
            labels.items[0].align = component::plot::PlotTextAlign::Right;
        } else if (frame == 4) {
            labels.items[0].fontWeight = FontWeight::Bold;
        }
        labels.Paint(&paint, Bounds{0, 0, 320, 200});
        Bounds damage = {};
        bool changed = scene::FrameEnd(&paint, &damage);
        utassert(changed == (frame != 1));
        TextMeasEndFrame(&paint);
    }
    TextMeasClear(&paint);
    scene::Free(&paint);
    ArenaDelete(arena);
    PaintAppFree(app);
#endif
}

static void UnchangedSankeyLabelsKeepTheScene() {
#if GPUI_OS_WINDOWS
    TestSuite("sankey label scene stability");
    App* app = AppNew();
    utassert(app);
    if (!app) {
        return;
    }
    component::Init(app);
    Arena* arena = ArenaNew();
    Ctx cx = {};
    cx.app = app;
    cx.a = arena;
    PaintCtx paint = {};
    paint.pa = app->paint;
    paint.app = app;
    paint.opacity = 1;
    bool ready = PaintTargetBeginOffscreen(&paint, 200, 200);
    utassert(ready);
    if (ready) {
        SankeyChart* chart = SankeyChart::New(&cx)
                                 ->Node(StrL("Source"))
                                 ->Node(StrL("Destination"))
                                 ->Link(0, 1, 10);
        El* el = chart->IntoEl();
        el->w = el->h = 200;
        for (int frame = 0; frame < 2; frame++) {
            TextMeasBeginFrame(&paint);
            scene::FrameBegin(&paint);
            el->customPaint(&paint, el, el->customUser);
            Bounds damage = {};
            bool changed = scene::FrameEnd(&paint, &damage);
            utassert(scene::Stats(&paint).prims > 0);
            utassert(changed == (frame == 0));
            TextMeasEndFrame(&paint);
        }
        uint8_t* pixels = (uint8_t*)Alloc(arena, 200 * 200 * 4);
        utassert(PaintTargetEndOffscreen(&paint, pixels));
    }
    TextMeasClear(&paint);
    scene::Free(&paint);
    ArenaDelete(arena);
    AppFree(app);
#endif
}

// sankey_chart.rs: links must meet the nodes at the current chart origin.
static void SankeyLinksFollowTheChartOrigin() {
#if !GPUI_OS_WASM
    App* app = AppNew();
    utassert(app && app->paint);
    if (!app || !app->paint) {
        AppFree(app);
        return;
    }
    Arena* arena = ArenaNew();
    Ctx cx = {app, nullptr, arena};
    const Rgba red = RgbaHex(0xff0000);
    El* chart = SankeyChart::New(&cx)
                    ->NodeColored({}, red)
                    ->NodeColored({}, red)
                    ->Link(0, 1, 10)
                    ->NodeWidth(8)
                    ->NodeCornerRadius(0)
                    ->LinkOpacity(1)
                    ->IntoEl();
    chart->w = 100;
    chart->h = 40;

    constexpr int width = 254;
    constexpr int height = 110;
    uint8_t* pixels = (uint8_t*)Alloc(arena, width * height * 4);
    PaintCtx paint = {};
    paint.pa = app->paint;
    paint.app = app;
    paint.opacity = 1;
    paint.viewW = width;
    paint.viewH = height;
    auto alphaAt = [&](int x, int y) {
        return pixels[(y * width + x) * 4 + 3];
    };

    const int origins[][2] = {{23, 18}, {137, 59}};
    for (const auto& origin : origins) {
        bool ready = PaintTargetBeginOffscreen(&paint, width, height);
        utassert(ready);
        if (!ready) {
            break;
        }
        int x = origin[0], y = origin[1];
        chart->x = (float)x;
        chart->y = (float)y;
        scene::FrameBegin(&paint);
        CanvasPushClip(&paint, chart->x, chart->y, chart->w, chart->h);
        chart->customPaint(&paint, chart, chart->customUser);
        CanvasPopClip(&paint);
        utassert(scene::FrameEnd(&paint, nullptr));
        scene::Replay(&paint, nullptr);
        bool read = PaintTargetEndOffscreen(&paint, pixels);
        utassert(read);
        if (!read) {
            break;
        }
        // Both nodes, the two join edges, and the ribbon's middle.
        const int paintedX[] = {7, 8, 50, 91, 92};
        for (int localX : paintedX) {
            utassert(alphaAt(x + localX, y + 20) > 240);
        }
        int otherX = x == origins[0][0] ? origins[1][0] : origins[0][0];
        int otherY = y == origins[0][1] ? origins[1][1] : origins[0][1];
        utassert(alphaAt(otherX + 50, otherY + 20) == 0);
    }
    scene::Free(&paint);
    ArenaDelete(arena);
    AppFree(app);
#endif
}

// pie_chart.rs test_pie_chart_inner_radius_ratio_follows_the_ring
static void PieInnerRadiusRatioFollowsTheRing() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    Rgba red = RgbaHex(0xff0000);
    Rgba green = RgbaHex(0x00ff00);
    PieChart* chart = PieChart::New(&cx)
                          ->Slice(1, red)
                          ->Slice(3, green)
                          ->InnerRadiusRatio(0.5f);
    float heights[] = {100.f, 250.f};
    for (float height : heights) {
        float ring = chart->ResolveOuterRadius(height);
        utassertnear(chart->ResolveInnerRadius(ring), ring * 0.5f);
    }
    struct Case {
        float ratio;
        float want;
    };
    Case cases[] = {{0.25f, 20.f}, {1.5f, 80.f}, {-1.f, 0.f}, {nanf(""), 0.f}};
    for (const Case& c : cases) {
        PieChart* sized = PieChart::New(&cx)
                              ->Slice(1, red)
                              ->OuterRadius(80.f)
                              ->InnerRadiusRatio(c.ratio);
        float ring = sized->ResolveOuterRadius(100.f);
        utassertnear(sized->ResolveInnerRadius(ring), c.want);
    }
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// pie_chart.rs test_pie_chart_inner_radius_last_setting_applies.
// A per-slice inner_radius_fn is not on this chart.
static void PieInnerRadiusLastSettingApplies() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    Rgba red = RgbaHex(0xff0000);
    PieChart* fixed = PieChart::New(&cx)
                          ->Slice(1, red)
                          ->InnerRadiusRatio(0.5f)
                          ->InnerRadius(30.f);
    utassertnear(fixed->ResolveInnerRadius(100.f), 30.f);
    PieChart* ratio = PieChart::New(&cx)
                          ->Slice(1, red)
                          ->InnerRadius(30.f)
                          ->InnerRadiusRatio(0.5f);
    utassertnear(ratio->ResolveInnerRadius(100.f), 50.f);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

static void PieSliceRadiusFallsBackToTheRing() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    PieChart* unset = PieChart::New(&cx)
                          ->Slice(1, RgbaHex(0xff0000))
                          ->Slice(3, RgbaHex(0x00ff00));
    utassertnear(unset->ResolveOuterRadius(200.f), 80.f);
    PieChart* set = PieChart::New(&cx)->OuterRadius(50.f);
    utassertnear(set->ResolveOuterRadius(200.f), 50.f);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// pie_chart.rs a_pie_keeps_finite_slices_and_their_indices.
static void APieKeepsFiniteSlicesAndTheirIndices() {
    App app;
    Arena* arena = ArenaNew();
    Ctx cx = {};
    cx.a = arena;
    cx.app = &app;
    PieChart* chart = PieChart::New(&cx);
    for (float value : {1.f, INFINITY, 3.f, NAN, -2.f}) {
        chart->Slice(value, RgbaHex(0xff0000));
    }
    utassertnear(chart->Total(), 4.f);
    ArenaVec<gpui::plot::ArcData> arcs{};
    chart->Arcs(&arcs);
    utassert(len(arcs) == 2);
    const struct {
        int index;
        float endAngle;
    } want[] = {{0, 1.5707963f}, {2, 6.2831853f}};
    int at = 0;
    for (const gpui::plot::ArcData& arc : arcs) {
        if (at >= 2) break;
        utassert(arc.index == want[at].index);
        utassertnear(arc.endAngle, want[at].endAngle);
        at++;
    }
    AppGlobalClear(&app);
    ArenaDelete(arena);
}

// chart/mod.rs tests: a_chart_is_interactive_without_being_given_an_id,
// charts_built_at_different_sites_get_different_ids,
// charts_built_at_one_site_share_an_id, a_named_id_replaces_the_default; and
// radar_chart.rs's builder assertion that `id` names the chart.
static PieChart* PieAtOneSite(Ctx* cx) {
    return PieChart::New(cx)->Slice(1, RgbaHex(0xff0000));
}

// chart/mod.rs a_labelled_chart_is_an_image_named_by_its_label.
static void ALabelledChartIsAnImageNamedByItsLabel() {
    Arena* arena = ArenaNew();
    Ctx cx = {};
    cx.a = arena;
    El* decorative = PieAtOneSite(&cx)->IntoEl();
    utassert(decorative->accessibility.role == AccessibilityRole::None);
    El* named = PieAtOneSite(&cx)
                    ->AccessibilityLabel(StrL("Sales by region"))
                    ->IntoEl();
    utassert(named->accessibility.role == AccessibilityRole::Image);
    utassert(StrEq(named->accessibility.label, StrL("Sales by region")));
    ArenaDelete(arena);
}

static void AChartsIdDefaultsToItsConstructionSite() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    // Interactive without being given an id: every themed chart has one and
    // hands the pointer layer to its element.
    float ys[3] = {1, 2, 3};
    utassert(PieAtOneSite(&cx)->id != 0);
    El* line = LineChart::New(&cx, ys, 3)->IntoEl();
    utassert(ChartOf(line)->tooltip && ChartOf(line)->id != 0);

    uint32_t first = PieChart::New(&cx)->id;
    uint32_t second = PieChart::New(&cx)->id;
    utassert(first != second);
    utassert(PieAtOneSite(&cx)->id == PieAtOneSite(&cx)->id);

    utassert(PieAtOneSite(&cx)->Id(StrL("pie"))->id ==
             IdFoldName(cx.path, StrL("pie")));
    utassert(RadarChart::New(&cx, ys, 3)->Id(StrL("radar"))->id ==
             IdFoldName(cx.path, StrL("radar")));

    // The site is on the id stack: the same site under another parent is
    // another chart.
    uint32_t outside = PieAtOneSite(&cx)->id;
    {
        IdScope scope(&cx, StrL("row-2"));
        utassert(PieAtOneSite(&cx)->id != outside);
    }
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// chart/mod.rs: a_chart_turned_off_keeps_its_id_but_not_its_hitbox — a
// chart turned off has no hitbox, so nothing above it has to fight it for
// the cursor, but it keeps its id for its appear. pie_chart.rs:
// test_tooltip_name_does_not_turn_on_leader_lines. sankey_chart.rs:
// test_tooltip_text_is_settable_without_drawing_labels.
static void AChartTurnedOffKeepsItsIdButNotItsHitbox() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    PieChart* off = PieAtOneSite(&cx)->Interactive(false);
    utassert(!off->PlotInteractive());
    utassert(off->PlotId() != 0);
    utassert(PieAtOneSite(&cx)->Id(StrL("pie"))->Interactive(false)->PlotId() ==
             IdFoldName(cx.path, StrL("pie")));
    utassert(PieAtOneSite(&cx)->PlotInteractive());
    // Standing down takes the hitbox, and with it the crosshair and tooltip.
    float ys[3] = {1, 2, 3};
    El* line = LineChart::New(&cx, ys, 3)->Interactive(false)->IntoEl();
    utassert(!ChartOf(line)->tooltip && ChartOf(line)->id != 0);

    // The row's name is the slice's own, and reaching it does not put labels
    // on the ring: `Label` is what draws the leader lines.
    PieChart* titled = PieAtOneSite(&cx)->TooltipName(StrL("Tech"));
    utassert(StrEq(titled->slices[0].tooltipName, StrL("Tech")));
    utassert(!titled->hasLabels && !titled->slices[0].label.s);
    PieChart* labelled = PieAtOneSite(&cx)->Label(StrL("Tech"));
    utassert(!labelled->slices[0].tooltipName.s && labelled->hasLabels);

    // A sankey drawing its text through CustomLabel sets neither the value
    // label nor anything the tooltip would otherwise read.
    SankeyChart* sankey = SankeyChart::New(&cx)
                              ->Node(StrL("Revenue"))
                              ->TooltipName(StrL("Revenue"))
                              ->TooltipValue(StrL("12M"));
    utassert(StrEq(sankey->nodes[0].tooltipName, StrL("Revenue")));
    utassert(StrEq(sankey->nodes[0].tooltipValue, StrL("12M")));
    utassert(!sankey->nodes[0].value.s && !sankey->showValues);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// chart/mod.rs an_appear_key_replays_the_appear: without a key a chart
// appears once; a key names the generation that replays it.
static void AnAppearKeyReplaysTheAppear() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    uint64_t generation = 1;
    utassert(PieAtOneSite(&cx)->AppearGeneration(&generation) &&
             generation == 0);
    utassert(!PieAtOneSite(&cx)->Appear(false)->AppearGeneration(&generation));
    uint64_t aapl = 0;
    uint64_t tsla = 0;
    uint64_t again = 0;
    utassert(
        PieAtOneSite(&cx)->AppearKey(StrL("AAPL.US"))->AppearGeneration(&aapl));
    utassert(
        PieAtOneSite(&cx)->AppearKey(StrL("TSLA.US"))->AppearGeneration(&tsla));
    utassert(PieAtOneSite(&cx)
                 ->AppearKey(StrL("AAPL.US"))
                 ->AppearGeneration(&again));
    utassert(aapl != tsla && aapl == again);
    // The runtime-painted charts carry it to the paint.
    float ys[3] = {1, 2, 3};
    El* line = LineChart::New(&cx, ys, 3)->AppearKey(StrL("AAPL.US"))->IntoEl();
    utassert(ChartOf(line)->appear && ChartOf(line)->appearGeneration == aapl);
    El* still = BarChart::New(&cx, ys, 3)->Appear(false)->IntoEl();
    utassert(!ChartOf(still)->appear);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// area_chart.rs: test_point_count_fills_the_leading_part. A 100-wide plot
// laid out for five points puts three of data on the first three of them;
// a count below the data's length changes nothing.
static void PointCountFillsTheLeadingPart() {
    const float xs[3] = {0, 1, 2};
    float range[2] = {};
    ChartPointRange(0.f, 100.f, 3, ChartAxisPointCount(5, 3), range);
    ScalePoint x = ScalePoint::New(xs, 3, range, 2);
    float at = -1;
    utassert(x.Tick(0, &at) && at == 0.f);
    utassert(x.Tick(2, &at) && at == 50.f);

    ChartPointRange(0.f, 100.f, 3, ChartAxisPointCount(2, 3), range);
    x = ScalePoint::New(xs, 3, range, 2);
    utassert(x.Tick(2, &at) && at == 100.f);
}

// area_chart.rs: test_y_domain_replaces_the_fit_from_zero, on a 50-high plot
// with no x axis.
static void YDomainReplacesTheFitFromZero() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    float ys[2] = {10, 20};
    El* pinned = AreaChart::New(&cx, ys, 2)->YDomain(10, 20)->IntoEl();
    ScaleLinear y = ChartPointValueScale(*ChartOf(pinned), 50.f);
    float at = -1;
    utassert(y.Tick(10, &at) && at == 50.f);
    utassert(y.Tick(20, &at) && at == 10.f);

    El* fitted = AreaChart::New(&cx, ys, 2)->IntoEl();
    y = ChartPointValueScale(*ChartOf(fitted), 50.f);
    utassert(y.Tick(0, &at) && at == 50.f);
    utassert(y.Tick(20, &at) && at == 10.f);

    // LineChart pins the same way.
    El* line = LineChart::New(&cx, ys, 2)->YDomain(10, 20)->IntoEl();
    y = ChartPointValueScale(*ChartOf(line), 50.f);
    utassert(y.Tick(10, &at) && at == 50.f);

    // A NaN or an infinity is left out of the fit. Nothing finite is a flat
    // zero axis, which places no tick.
    float poisoned[4] = {NAN, INFINITY, 10.f, 20.f};
    El* kept = LineChart::New(&cx, poisoned, 4)->IntoEl();
    y = ChartPointValueScale(*ChartOf(kept), 50.f);
    utassert(y.Tick(0, &at) && at == 50.f);
    utassert(y.Tick(10, &at) && at == 30.f);
    utassert(y.Tick(20, &at) && at == 10.f);
    float onlyNan[1] = {NAN};
    El* flat = LineChart::New(&cx, onlyNan, 1)->IntoEl();
    y = ChartPointValueScale(*ChartOf(flat), 50.f);
    utassert(!y.Tick(0, &at));
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// chart/mod.rs a_series_of_zeros_lies_on_the_baseline. A series that is zero
// everywhere is a line along the bottom of the plot, not an empty chart.
static void ASeriesOfZerosLiesOnTheBaseline() {
    float zeros[2] = {0, 0};
    ChartSeries fitted = {};
    fitted.ys = zeros;
    fitted.n = 2;
    fitted.yPaddingTop = 10;
    fitted.yPaddingBottom = 5;
    ChartValueExtent extent = {};
    ScaleLinear y = ChartPointValueScale(fitted, 100.f, &extent);
    float at = -1;
    utassert(y.Tick(0, &at) && at == 95.f);
    utassert(extent.PositionOf(0.0, &at) && at == 95.f);

    float mixed[2] = {NAN, 0};
    ChartSeries withNan = {};
    withNan.ys = mixed;
    withNan.n = 2;
    withNan.yPaddingTop = 0;
    y = ChartPointValueScale(withNan, 100.f);
    utassert(y.Tick(0, &at) && at == 100.f);

    float onlyNan[1] = {NAN};
    ChartSeries flat = {};
    flat.ys = onlyNan;
    flat.n = 1;
    flat.yPaddingTop = 0;
    y = ChartPointValueScale(flat, 100.f);
    utassert(!y.Tick(0, &at));

    float down[2] = {0, -2};
    ChartSeries negative = {};
    negative.ys = down;
    negative.n = 2;
    negative.yPaddingTop = 0;
    y = ChartPointValueScale(negative, 100.f);
    utassert(y.Tick(0, &at) && at == 0.f);

    // A pinned domain is drawn as it was asked for.
    ChartSeries pinned = {};
    pinned.ys = zeros;
    pinned.n = 1;
    pinned.pinnedDomain = true;
    pinned.domainMin = 0;
    pinned.domainMax = 0;
    pinned.yPaddingTop = 0;
    y = ChartPointValueScale(pinned, 100.f);
    utassert(!y.Tick(0, &at));
}

// chart/mod.rs: only_the_last_point_right_aligns_its_label. The last item of
// data laid out for more points sits mid-axis and stays centered.
static void OnlyTheLastPointRightAlignsItsLabel() {
    using component::plot::PlotTextAlign;
    utassert(ChartPointLabelAlign(0, 3) == PlotTextAlign::Left);
    utassert(ChartPointLabelAlign(1, 3) == PlotTextAlign::Center);
    utassert(ChartPointLabelAlign(2, 3) == PlotTextAlign::Right);
    utassert(ChartPointLabelAlign(0, 5) == PlotTextAlign::Left);
    utassert(ChartPointLabelAlign(1, 5) == PlotTextAlign::Center);
    utassert(ChartPointLabelAlign(2, 5) == PlotTextAlign::Center);
    utassert(ChartPointLabelAlign(0, 1) == PlotTextAlign::Center);
}

// bar_chart.rs: test_value_tick_positions. Both ends are included, so five
// ticks mean four intervals.
static void ValueTickPositionsCountTicks() {
    float out[8] = {};
    utassert(ChartValueTickPositions(10.f, 110.f, 5, out, 8) == 5);
    utassert(out[0] == 10.f && out[1] == 35.f && out[2] == 60.f &&
             out[3] == 85.f && out[4] == 110.f);
    // Top-aligned charts have the baseline before the far edge.
    utassert(ChartValueTickPositions(110.f, 10.f, 3, out, 8) == 3);
    utassert(out[0] == 110.f && out[1] == 60.f && out[2] == 10.f);
    utassert(ChartValueTickPositions(0.f, 50.f, 2, out, 8) == 2);
    utassert(out[0] == 0.f && out[1] == 50.f);
}

// bar_chart.rs: test_min_length_extends_away_from_zero.
static void MinLengthExtendsAwayFromZero() {
    // A zero or tiny bar grows the way a positive one would.
    utassert(BarExtendToMinLength(100, 100, false, BarAlign::Bottom, 2) == 98);
    utassert(BarExtendToMinLength(10, 10, false, BarAlign::Top, 2) == 12);
    utassert(BarExtendToMinLength(10, 10, false, BarAlign::Left, 2) == 12);
    utassert(BarExtendToMinLength(90, 90, false, BarAlign::Right, 2) == 88);
    // A small negative bar grows to the other side of the zero line.
    utassert(BarExtendToMinLength(50.5f, 50, true, BarAlign::Bottom, 2) == 52);
    // A bar already long enough is left alone.
    utassert(BarExtendToMinLength(40, 100, false, BarAlign::Bottom, 2) == 40);
}

// chart/mod.rs: the_default_ticks_keep_the_grid_in_place. Five ticks put the
// grid where it always was: four lines splitting the plot, the baseline left
// to the x axis.
static void TheDefaultTicksKeepTheGridInPlace() {
    float rows[8] = {};
    int n = ChartTickPositions(ChartSeries{}.yTickCount, 100.f, rows, 8);
    utassert(n == 5);
    utassert(rows[0] == 0.f && rows[1] == 25.f && rows[2] == 50.f &&
             rows[3] == 75.f);
}

static int Shown(int len, int count, int margin, int* out) {
    bool labeled[16] = {};
    ChartLabeledItems(len, count, margin, labeled);
    int n = 0;
    for (int i = 0; i < len; i++) {
        if (labeled[i]) {
            out[n++] = i;
        }
    }
    return n;
}

// chart/mod.rs: a_label_count_spreads_labels_from_the_first_item_to_the_last.
static void ALabelCountSpreadsLabelsFromTheFirstItemToTheLast() {
    int ix[16] = {};
    utassert(Shown(11, 3, 1, ix) == 3 && ix[0] == 0 && ix[1] == 5 &&
             ix[2] == 10);
    utassert(Shown(10, 2, 1, ix) == 2 && ix[0] == 0 && ix[1] == 9);
    utassert(Shown(3, 5, 1, ix) == 3 && ix[0] == 0 && ix[2] == 2);
    utassert(Shown(4, 1, 1, ix) == 1 && ix[0] == 0);
    utassert(Shown(4, 0, 1, ix) == 0);
    // Without a count the stride still decides.
    utassert(Shown(4, -1, 2, ix) == 2 && ix[0] == 1 && ix[1] == 3);
}

// chart/mod.rs a_zero_tick_margin_labels_every_item_instead_of_panicking.
static void AZeroTickMarginLabelsEveryItem() {
    bool labeled[3] = {};
    ChartLabeledItems(3, -1, 0, labeled);
    utassert(labeled[0] && labeled[1] && labeled[2]);
}

// chart/mod.rs: a_tick_reads_the_value_at_its_height. The top tick reads past
// the highest value by the padding above it.
static void ATickReadsTheValueAtItsHeight() {
    float ys[2] = {10, 20};
    ChartSeries fitted = {};
    fitted.ys = ys;
    fitted.n = 2;
    ChartValueExtent extent = {};
    ChartPointValueScale(fitted, 110.f, &extent);
    utassert(extent.ValueAt(110.f) == 0.0);
    utassert(extent.ValueAt(10.f) == 20.0);
    utassert(fabs(extent.ValueAt(0.f) - 22.0) < 1e-4);
    float at = 0;
    utassert(extent.PositionOf(20.0, &at) && at == 10.f);

    float zero[1] = {0};
    ChartSeries pinned = {};
    pinned.ys = zero;
    pinned.n = 1;
    pinned.pinnedDomain = true;
    pinned.domainMin = 100;
    pinned.domainMax = 200;
    pinned.yPaddingTop = 0;
    ChartPointValueScale(pinned, 100.f, &extent);
    utassert(extent.ValueAt(0.f) == 200.0);
    utassert(extent.PositionOf(150.0, &at) && at == 50.f);
}

static Str DollarTick(Arena* a, double value, void*) {
    return StrDup(a, fmt("$%.0f", value));
}

// bar_chart.rs nice_extent_rounds_the_axis.
static void NiceExtentRoundsTheAxis() {
    const struct {
        float values[2];
        int ticks;
        float lo;
        float hi;
    } cases[] = {{{0, 9834}, 3, 0, 10000},
                 {{0, 9834}, 5, 0, 10000},
                 {{0, 87}, 5, 0, 100},
                 {{-30, 87}, 5, -50, 150},
                 {{-87, -30}, 5, -100, 0}};
    for (const auto& test : cases) {
        ChartSeries chart = {};
        chart.kind = ChartKind::Bar;
        chart.ys = test.values;
        chart.n = 2;
        chart.valueTickCount = test.ticks;
        float lo = 0;
        float hi = 0;
        ChartValueDomain(chart, &lo, &hi);
        utassert(lo == test.lo && hi == test.hi);
        chart.domainMin = test.values[0];
        chart.domainMax = test.values[1];
        ChartValueDomain(chart, &lo, &hi);
        utassert(lo == test.values[0] && hi == test.values[1]);
    }
    // All zeros: one per tick, so a bar still has a place on the axis.
    const float zeros[2] = {0, 0};
    ChartSeries flat = {};
    flat.kind = ChartKind::Bar;
    flat.ys = zeros;
    flat.n = 2;
    flat.valueTickCount = 5;
    float lo = -1;
    float hi = -1;
    ChartValueDomain(flat, &lo, &hi);
    utassert(lo == 0 && hi == 4);
}

// bar_chart.rs a_horizontal_value_axis_keeps_its_tick_labels_inside.
static void AHorizontalValueAxisKeepsItsTickLabelsInside() {
    // Seven digits at the default size are 42px in Rust's test font, 21px
    // each side of a tick. The fixed gutters are already wider than that, so
    // the ticks sit on the bar scale rather than on the chart's edges.
    float ticks[8];
    int n = ChartBarRowValueTicks(BarAlign::Left, 200.f, 21.f, 5, ticks, 8);
    utassert(n == 5);
    for (int i = 0; i < n; i++) {
        utassert(ticks[i] - 21.f >= -0.01f);
        utassert(ticks[i] + 21.f <= 200.01f);
    }
    // A label wider than those gutters pushes both ends in by its half.
    n = ChartBarRowValueTicks(BarAlign::Left, 200.f, 80.f, 2, ticks, 8);
    utassert(n == 2 && fabsf(ticks[0] - 120.f) < 0.01f &&
             fabsf(ticks[1] - 80.f) < 0.01f);
}

// bar_chart.rs: value_tick_labels_walk_the_domain_from_the_far_end.
static void ValueTickLabelsWalkTheDomainFromTheFarEnd() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    float ys[2] = {10, 20};
    El* bar = BarChart::New(&cx, ys, 2)->ValueTickCount(3)->IntoEl();
    Str labels[4] = {};
    utassert(ChartBarValueTickLabels(a, *ChartOf(bar), labels, 4) == 3);
    utassert(base::StrEq(labels[0], StrL("20")) &&
             base::StrEq(labels[1], StrL("10")) &&
             base::StrEq(labels[2], StrL("0")));
    El* money = BarChart::New(&cx, ys, 2)
                    ->ValueTickCount(3)
                    ->ValueTickFormat(&DollarTick)
                    ->IntoEl();
    ChartBarValueTickLabels(a, *ChartOf(money), labels, 4);
    utassert(base::StrEq(labels[0], StrL("$20")) &&
             base::StrEq(labels[2], StrL("$0")));
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// bar_chart.rs: a_band_count_keeps_each_bar_in_its_band, through the band
// scale the bars are laid out on, and the value-axis gutter: labels inside
// the plot leave the bars their full width.
static void ABandCountKeepsEachBarInItsBand() {
    const float range[2] = {0.f, 40.f};
    ScaleBand wide = ScaleBand::New(2, range, 2).BandCount(2);
    ScaleBand narrow = ScaleBand::New(2, range, 2).BandCount(4);
    wide.paddingInner = narrow.paddingInner = 0.4f;
    wide.paddingOuter = narrow.paddingOuter = 0.2f;
    utassertnear(narrow.BandWidth() * 2.f, wide.BandWidth());
    float t = 0;
    utassert(narrow.Tick(1, &t) && t < 20.f);
    ScaleBand grown = ScaleBand::New(3, range, 2).BandCount(4);
    grown.paddingInner = 0.4f;
    grown.paddingOuter = 0.2f;
    float g = 0;
    utassert(grown.Tick(1, &g) && g == t);
    utassertnear(grown.BandWidth(), narrow.BandWidth());

    ChartSeries outside = {};
    outside.kind = ChartKind::Bar;
    outside.valueAxis = true;
    ChartSeries inside = outside;
    inside.axisLabelPlacement = AxisLabelPlacement::Inside;
    utassert(ChartBarValueAxisGap(outside, kChartValueAxisGap) ==
             kChartValueAxisGap);
    utassert(ChartBarValueAxisGap(inside, kChartValueAxisGap) == 0.f);
}

// plot/tooltip.rs: a_value_color_colors_only_the_row_added_last.
static void AValueColorColorsOnlyTheRowAddedLast() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    Rgba blue = Rgb(0, 0, 255);
    Rgba red = Rgb(255, 0, 0);
    Rgba green = Rgb(0, 255, 0);
    component::plot::Tooltip* tooltip =
        component::plot::Tooltip::New(&cx, {0, 0}, {100, 100})
            ->ValueColor(red)
            ->Row(blue, StrL("Open"), StrL("1"))
            ->Row(blue, StrL("Close"), StrL("2"))
            ->ValueColor(green);
    utassert(len(tooltip->rows) == 2);
    utassert(!tooltip->rows[0].hasValueColor);
    utassert(tooltip->rows[1].hasValueColor &&
             ChartColorEq(tooltip->rows[1].valueColor, green));
    ArenaDelete(a);
}

// plot/tooltip.rs: a_plain_row_has_no_swatch_and_takes_a_value_color and
// plain_rows_keep_a_swatch_slot_only_beside_series_rows.
static void APlainRowHasNoSwatchAndTakesAValueColor() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    Rgba blue = Rgb(0, 0, 255);
    Rgba red = Rgb(255, 0, 0);
    component::plot::Tooltip* mixed =
        component::plot::Tooltip::New(&cx, {0, 0}, {100, 100})
            ->Row(blue, StrL("Call"), StrL("1"))
            ->PlainRow(StrL("Total"), StrL("3"))
            ->ValueColor(red);
    utassert(mixed->rows[0].hasColor &&
             ChartColorEq(mixed->rows[0].color, blue));
    utassert(!mixed->rows[0].hasValueColor);
    utassert(!mixed->rows[1].hasColor && mixed->rows[1].hasValueColor &&
             ChartColorEq(mixed->rows[1].valueColor, red));
    component::plot::Tooltip* plain =
        component::plot::Tooltip::New(&cx, {0, 0}, {100, 100})
            ->PlainRow(StrL("Total"), StrL("3"))
            ->PlainRow(StrL("Ratio"), StrL("0.5"));
    utassert(component::plot::TooltipHasSwatches(mixed->rows));
    utassert(!component::plot::TooltipHasSwatches(plain->rows));
    ArenaDelete(a);
}

// TooltipContent::<f64>: the datum is a double.
static Str DayTitle(Arena* a, const void* d, void*) {
    return StrDup(a, fmt("Day %g", *(const double*)d));
}

static Str DollarValue(Arena* a, const void*, int, double value, void*) {
    return StrDup(a, fmt("$%.2f", value));
}

static Str SignedValue(Arena* a, const void*, int row, double value, void*) {
    return StrDup(a, fmt("%d: %+g", row, value));
}

static Rgba GreenOrRed(const void*, int, double value, void*) {
    return value >= 0 ? Rgb(0, 255, 0) : Rgb(255, 0, 0);
}

// chart/mod.rs: tooltip_text_falls_back_to_the_chart_own.
static void TooltipTextFallsBackToTheChartOwn() {
    Arena* a = ArenaNew();
    ChartTooltipContent content;
    const double one = 1.;
    const double three = 3.;
    Str title = {};
    utassert(content.TitleText(a, &one, StrL("Jan"), true, &title) &&
             StrEq(title, StrL("Jan")));
    utassert(!content.TitleText(a, &one, {}, false, &title));
    utassert(StrEq(content.ValueText(a, &one, 0, 1234.5), StrL("1234.5")));

    content.title = &DayTitle;
    content.value = &DollarValue;
    utassert(content.TitleText(a, &three, {}, false, &title) &&
             StrEq(title, StrL("Day 3")));
    utassert(StrEq(content.ValueText(a, &three, 0, 1234.5), StrL("$1234.50")));
    // The raw number is the float's own, not its binary expansion.
    utassert(StrEq(ChartFormatValue(a, (double)0.1f), StrL("0.1")));
    utassert(StrEq(ChartFormatValue(a, 3), StrL("3")));
    ArenaDelete(a);
}

// The shell's charts read `row.value` as f64: a chart given doubles draws
// them as floats and writes them out as the doubles they are, so a tooltip
// or a bar label says 1234567.89 where the float would say 1234567.9.
static void AChartGivenDoublesWritesThemOutAsDoubles() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    utassert(StrEq(ChartFormatValue(a, 1234567.89, true), StrL("1234567.89")));
    utassert(StrEq(ChartFormatValue(a, 1234567.89), StrL("1234567.9")));
    utassert(StrEq(ChartFormatValue(a, 2.5, true), StrL("2.5")));
    utassert(StrEq(ChartFormatValue(a, 0.1, true), StrL("0.1")));
    utassert(StrEq(ChartFormatValue(a, 3, true), StrL("3")));
    static const double values[] = {1234567.89, 2.5};
    BarChart* bar = BarChart::New(&cx, values, 2);
    utassert(bar->exact == values);
    utassert(bar->ys && bar->ys[0] == (float)values[0]);
    El* e = bar->IntoEl();
    utassert(e && ChartOf(e) && ChartOf(e)->exact == values);
    LineChart* line = LineChart::New(&cx, values, 2);
    utassert(line->exact == values);
    ArenaDelete(a);
}

// The closures receive the datum: an item of what Data(..) gave the chart,
// or the chart's own number for the point.
struct SalesDatum {
    const char* month;
    float sales;
};

static Str SalesMonth(Arena*, const void* d, void*) {
    return Str(((const SalesDatum*)d)->month);
}

static void TooltipClosuresReceiveTheDatum() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    static const float sales[] = {10, 20, 30};
    static const SalesDatum data[] = {{"Jan", 10}, {"Feb", 20}, {"Mar", 30}};
    BarChart* own = BarChart::New(&cx, sales, 3);
    utassert(own->tooltipContent.Datum(1, sales) == &sales[1]);
    BarChart* chart =
        BarChart::New(&cx, sales, 3)->Data(data)->TooltipTitle(&SalesMonth);
    const void* d = chart->tooltipContent.Datum(2, sales);
    utassert(d == &data[2]);
    Str title = {};
    utassert(chart->tooltipContent.TitleText(a, d, {}, false, &title) &&
             StrEq(title, StrL("Mar")));
    ArenaDelete(a);
}

// The month the hovered line chart's tooltip was last titled with.
static const SalesDatum* gTitledDatum = nullptr;

static Str TitleHovered(Arena*, const void* d, void*) {
    gTitledDatum = (const SalesDatum*)d;
    return Str(gTitledDatum->month);
}

static El* FindChartEl(El* e) {
    if (!e) {
        return nullptr;
    }
    if (ChartOf(e)) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* found = FindChartEl(c)) {
            return found;
        }
    }
    return nullptr;
}

struct HoveredLineView {
    static El* Render(HoveredLineView*, Ctx* cx) {
        static const float sales[] = {10, 20, 30};
        static const SalesDatum data[] = {
            {"Jan", 10}, {"Feb", 20}, {"Mar", 30}};
        return Div(cx->a)->SizeFull()->Child(LineChart::New(cx, sales, 3)
                                                 ->Data(data)
                                                 ->TooltipTitle(&TitleHovered)
                                                 ->Id(StrL("hovered-line"))
                                                 ->Appear(false)
                                                 ->IntoEl()
                                                 ->W(300)
                                                 ->H(200));
    }
};

// line_chart.rs Plot::tooltip: hovering a point builds the plot::Tooltip,
// whose title closure is handed the hovered item of the chart's data.
static void AHoveredSeriesChartBuildsItsTooltipFromTheDatum() {
    App* app = TestAppNew();
    component::Init(app);
    Window* win =
        TestWindowOpen(app, EntityNew<HoveredLineView>(app), 300, 200);
    TestDraw(win);
    gTitledDatum = nullptr;
    // The last of three points sits at the right edge.
    TestSimulateMouseMove(win, {295, 80});
    TestAdvanceClock(app, 500);
    TestDraw(win);
    utassert(gTitledDatum && StrEq(Str(gTitledDatum->month), StrL("Mar")));

    // The overlay is the Tooltip's whole: the crosshair, the series' dot and
    // the box, as children of the overlay the chart hangs over its plot,
    // and the chart paints none of them itself. One frame built and painted
    // here, where the tree can be read after.
    Entity<HoveredLineView> view = {};
    view.id = win->root;
    El* root = EntityRender(app, win, win->frameArena, view.id);
    const RuntimeStyle& th = RuntimeStyleNow(app);
    LayoutEl(&win->paint, root, 0, 0, 300, 200, th.fontSize, th.foreground);
    PaintEl(&win->paint, root);
    El* chart = FindChartEl(root);
    El* overlay = chart ? chart->last : nullptr;
    int parts = 0;
    for (El* c = overlay ? overlay->first : nullptr; c; c = c->next) {
        parts++;
    }
    utassert(parts == 3);
    TestAppFree(app);
}

// chart/mod.rs: tooltip_fill_writes_each_row_with_the_value_color and
// tooltip_fill_leaves_the_title_off_without_one.
static void TooltipFillWritesEachRowWithTheValueColor() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    Rgba blue = Rgb(0, 0, 255);
    const double one = 1.;
    ChartTooltipContent content;
    content.value = &SignedValue;
    content.valueColor = &GreenOrRed;
    ChartTooltipSeriesRow rows[2] = {{blue, StrL("Open"), 2.},
                                     {blue, StrL("Close"), -1.}};
    component::plot::Tooltip* tooltip = ChartTooltipApply(
        content, component::plot::Tooltip::New(&cx, {0, 0}, {100, 100}), &one,
        StrL("Jan"), true, rows, 2);
    utassert(tooltip->hasTitle && StrEq(tooltip->title, StrL("Jan")));
    utassert(len(tooltip->rows) == 2);
    utassert(StrEq(tooltip->rows[0].value, StrL("0: +2")) &&
             ChartColorEq(tooltip->rows[0].valueColor, Rgb(0, 255, 0)));
    utassert(StrEq(tooltip->rows[1].value, StrL("1: -1")) &&
             ChartColorEq(tooltip->rows[1].valueColor, Rgb(255, 0, 0)));

    ChartTooltipContent plain;
    ChartTooltipSeriesRow alpha[1] = {{blue, StrL("Alpha"), 80.}};
    component::plot::Tooltip* untitled = ChartTooltipApply(
        plain, component::plot::Tooltip::New(&cx, {0, 0}, {100, 100}), &one, {},
        false, alpha, 1);
    utassert(!untitled->hasTitle);
    utassert(StrEq(untitled->rows[0].value, StrL("80")) && !untitled->rows[0]
                                                                .hasValueColor);
    ArenaDelete(a);
}

static int gContentCalls = 0;
static El* CallerContent(Ctx* cx, const void* d, void*) {
    gContentCalls++;
    return TextEl(cx->a, StrDup(cx->a, fmt("datum %g", *(const double*)d)));
}

// chart/mod.rs: tooltip_fill_renders_the_caller_content_without_building_rows.
static void TooltipFillRendersTheCallerContentWithoutBuildingRows() {
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    const double one = 1.;
    ChartTooltipContent content;
    content.title = &DayTitle;
    content.content = &CallerContent;
    ChartTooltipSeriesRow rows[1] = {{Rgb(0, 0, 255), StrL("Alpha"), 80.}};
    gContentCalls = 0;
    component::plot::Tooltip* tooltip = ChartTooltipApply(
        content, component::plot::Tooltip::New(&cx, {0, 0}, {100, 100}), &one,
        StrL("Jan"), true, rows, 1);
    utassert(gContentCalls == 1);
    utassert(!tooltip->hasTitle);
    utassert(len(tooltip->rows) == 0);
    utassert(len(tooltip->children) == 1 &&
             StrEq(tooltip->children[0]->text, StrL("datum 1")));
    ArenaDelete(a);
}

// A local runtime contract, not a Rust test. A series chart is a gpui canvas
// (CanvasEl), which paints where an element kind paints its own content:
// before the element's customPaint and before its children. A radar's labels
// (its customPaint) and every chart's hover overlay (hung on the chart as its
// last child while the chart paints) land over the marks because of it.
static int gCanvasLog[8] = {};
static int gCanvasLogCount = 0;
static int gCanvasData = 7;
static void LogCanvasPaint(int who) {
    if (gCanvasLogCount < 8) {
        gCanvasLog[gCanvasLogCount++] = who;
    }
}
static void PaintLoggedCanvas(PaintCtx*, El*, void* data) {
    LogCanvasPaint(data == &gCanvasData ? 1 : -1);
}
static void PaintLoggedCustom(PaintCtx*, El*, void*) {
    LogCanvasPaint(2);
}
static void PaintLoggedChild(PaintCtx*, El*, void*) {
    LogCanvasPaint(3);
}
static void PaintOtherCanvas(PaintCtx*, El*, void*) {}

struct CanvasOrderView {
    static El* Render(CanvasOrderView*, Ctx* cx) {
        El* child = Div(cx->a)->W(10)->H(10);
        child->customPaint = &PaintLoggedChild;
        El* canvas = CanvasEl(cx->a, &PaintLoggedCanvas, &gCanvasData)
                         ->W(100)
                         ->H(50)
                         ->Child(child);
        canvas->customPaint = &PaintLoggedCustom;
        return Div(cx->a)->SizeFull()->Child(canvas);
    }
};

static void ACanvasPaintsBeforeItsCustomPaintAndItsChildren() {
    App* app = TestAppNew();
    component::Init(app);
    Window* win =
        TestWindowOpen(app, EntityNew<CanvasOrderView>(app), 300, 200);
    gCanvasLogCount = 0;
    TestDraw(win);
    utassert(gCanvasLogCount == 3 && gCanvasLog[0] == 1 && gCanvasLog[1] == 2 &&
             gCanvasLog[2] == 3);

    // A canvas hands its data only to the painter it was made with, which is
    // how ChartOf tells a chart from every other element.
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = app;
    El* canvas = CanvasEl(a, &PaintLoggedCanvas, &gCanvasData);
    utassert(canvas->kind == ElKind::Canvas);
    utassert(CanvasData(canvas, &PaintLoggedCanvas) == &gCanvasData);
    utassert(CanvasData(canvas, &PaintOtherCanvas) == nullptr);
    utassert(CanvasData(Div(a), &PaintLoggedCanvas) == nullptr);
    utassert(ChartOf(canvas) == nullptr && ChartOf(Div(a)) == nullptr);
    float ys[3] = {1, 2, 3};
    El* line = LineChart::New(&cx, ys, 3)->IntoEl();
    utassert(line->kind == ElKind::Canvas && ChartOf(line) != nullptr);
    ArenaDelete(a);
    TestAppFree(app);
}

static int gHoverContentPainted = 0;
static void NoteHoverContentPainted(PaintCtx*, El*, void*) {
    gHoverContentPainted++;
}
static El* PaintedContent(Ctx* cx, const void*, void*) {
    El* content = Div(cx->a)->W(20)->H(20);
    content->customPaint = &NoteHoverContentPainted;
    return content;
}

struct HoveredContentView {
    static El* Render(HoveredContentView*, Ctx* cx) {
        static const float sales[] = {10, 20, 30};
        return Div(cx->a)
            ->SizeFull()
            ->Child(LineChart::New(cx, sales, 3)
                        ->TooltipContent(&PaintedContent)
                        ->Id(StrL("hovered-content"))
                        ->Appear(false)
                        ->IntoEl()
                        ->W(300)
                        ->H(200));
    }
};

// PlotElement paints the overlay Plot::tooltip returned after the plot. The
// overlay here is built while the chart paints, so it is only drawn if the
// chart paints before its children: building it is not enough.
static void AHoveredSeriesChartPaintsItsTooltip() {
    App* app = TestAppNew();
    component::Init(app);
    Window* win =
        TestWindowOpen(app, EntityNew<HoveredContentView>(app), 300, 200);
    TestDraw(win);
    TestSimulateMouseMove(win, {150, 80});
    TestAdvanceClock(app, 500);
    gHoverContentPainted = 0;
    TestDraw(win);
    utassert(gHoverContentPainted > 0);
    TestAppFree(app);
}

struct CandlestickLayerView {
    static constexpr Rgba kBull{0, 255, 0, 255};
    static constexpr Rgba kBear{255, 0, 0, 255};
    static constexpr Rgba kTip{0, 0, 255, 255};
    int count = 6;
    bool visible = false;
    bool appear = true;
    float maxBandWidth = kChartMaxBandWidth;
    // Leaves the high of the third candle out.
    bool gap = false;
    int tipIndex = -1;
    int tips = 0;

    static El* Tip(Ctx* cx, const void* datum, void* user) {
        auto* self = (CandlestickLayerView*)user;
        self->tipIndex = *(const int*)datum;
        self->tips++;
        return Div(cx->a)->W(12)->H(12)->Bg(kTip);
    }

    static El* Render(CandlestickLayerView* self, Ctx* cx) {
        El* root = Div(cx->a)->SizeFull();
        if (!self->visible) return root;
        static const float opens[] = {10, 11, 12, 13, 14, 15};
        static const float highs[] = {14, 15, 16, 17, 18, 19};
        static const float gapHighs[] = {14, 15, NAN, 17, 18, 19};
        static const float lows[] = {7, 8, 9, 10, 11, 12};
        static const float closes[] = {12, 9, 14, 11, 16, 13};
        static const char* labels[] = {"d0", "d1", "d2", "d3", "d4", "d5"};
        static const int indices[] = {0, 1, 2, 3, 4, 5};
        return root->Child(CandlestickChart::New(cx, opens,
                                                 self->gap ? gapHighs : highs,
                                                 lows, closes, self->count)
                               ->Id(StrL("layer-order"))
                               ->Appear(self->appear)
                               ->Labels(labels)
                               ->Colors(kBull, kBear)
                               ->MaxBandWidth(self->maxBandWidth)
                               ->Data(indices)
                               ->TooltipContent(&Tip, self)
                               ->IntoEl());
    }
};

struct CandlePaintOrder {
    Rgba border;
    Rgba grid;
    Rgba bandInk;
    Bounds band;
    scene::PaintedShape candles[12];
    int count = 0;
    int sequence = 0;
    int lastGrid = -1;
    int firstCandle = -1;
    int lastCandle = -1;
    int tip = -1;

    static void Visit(CandlePaintOrder* self,
                      const scene::PaintedShape& shape) {
        int order = self->sequence++;
        if (ChartColorEq(shape.color, self->border) ||
            ChartColorEq(shape.color, self->grid)) {
            self->lastGrid = order;
        } else if (ChartColorEq(shape.color, CandlestickLayerView::kBull) ||
                   ChartColorEq(shape.color, CandlestickLayerView::kBear)) {
            if (self->count < 12) self->candles[self->count] = shape;
            if (self->firstCandle < 0) self->firstCandle = order;
            self->lastCandle = order;
            self->count++;
        } else if (ChartColorEq(shape.color, CandlestickLayerView::kTip)) {
            self->tip = order;
        } else if (ChartColorEq(shape.color, self->bandInk)) {
            self->band = shape.bounds;
        }
    }
};

static CandlePaintOrder RecordCandles(Window* win) {
    scene::FrameBegin(&win->paint);
    TestDraw(win);
    scene::FrameEnd(&win->paint, nullptr);
    const RuntimeStyle& theme = RuntimeStyleNow(win->app);
    CandlePaintOrder order = {};
    order.border = theme.border;
    order.grid = theme.chartGrid;
    order.bandInk = RgbaOpacity(ThemeNow(win->app).foreground, .08f);
    scene::VisitPaintedShapes(&win->paint,
                              MkFunc1(&CandlePaintOrder::Visit, &order));
    return order;
}

// chart/mod.rs:
// candlestick_layer_stays_above_grid_and_below_tooltip_under_reveal.
static void CandlestickLayerStaysAboveGridAndBelowTooltipUnderReveal() {
    TestSuite("candlestick layer order");
    App* app = TestAppNew();
    component::Init(app);
    Entity<CandlestickLayerView> view = EntityNew<CandlestickLayerView>(app);
    Window* win = TestWindowOpen(app, view, 400, 200);
    // Let window appearance settle before installing the test's motion
    // policy and starting the first reveal.
    TestRunUntilParked(app);
    MotionSetReduced(false, app);
    BaseThemeGlobal(app)->plot = base_theme::PlotTheme::New().WithMotion(
        gpui::plot::PlotMotion{}
            .WithAppear(motion::Transition::New(400).Ease(Easing::Linear())));
    view.Get(app)->visible = true;
    TestDraw(win);
    TestAdvanceClock(app, 200);
    CandlePaintOrder halfway = RecordCandles(win);
    utassert(halfway.count > 0 && halfway.count < 12);
    utassert(halfway.lastGrid >= 0 && halfway.lastGrid < halfway.firstCandle);
    utassert(halfway.tip < 0);
    int contexts = scene::Stats(&win->paint).contexts;
    for (int i = 0; i < halfway.count && i < 12; i++) {
        const Bounds visible = halfway.candles[i].visible;
        utassert(visible.Right() <= 201.f);
    }

    TestAdvanceClock(app, 300);
    TestSimulateMouseMove(win, {200, 100});
    TestAdvanceClock(app, 300);
    CandlePaintOrder full = RecordCandles(win);
    utassert(full.count == 12);
    utassert(full.lastGrid >= 0 && full.lastGrid < full.firstCandle);
    utassert(full.tip > full.lastCandle);
    for (int i = 0; i < full.count / 2 && i < 6; i++) {
        const auto& wick = full.candles[2 * i];
        const auto& body = full.candles[2 * i + 1];
        Rgba color = i % 2 == 0 ? CandlestickLayerView::kBull
                                : CandlestickLayerView::kBear;
        utassert(ChartColorEq(wick.color, color));
        utassert(ChartColorEq(body.color, color));
        utassert(wick.bounds.w < body.bounds.w && wick.bounds.h > body.bounds
                                                                      .h);
    }

    TestSimulateMouseMove(win, {-20, -20});
    TestAdvanceClock(app, 300);
    view.Get(app)->count = 1;
    CandlePaintOrder single = RecordCandles(win);
    utassert(single.count == 2);
    // More candles are more shapes inside the same canvas stacking context.
    utassert(scene::Stats(&win->paint).contexts == contexts);
    TestAppFree(app);
}

// candlestick_chart.rs an_incomplete_quote_cannot_stretch_the_price_scale and
// an_incomplete_quote_has_no_tooltip. The scale maps 98 to the baseline and
// 108 to the 10 DIP headroom on a 110-high plot.
static void AnIncompleteQuoteIsSkipped() {
    TestSuite("candlestick gaps");
    App* app = TestAppNew();
    component::Init(app);
    Arena* arena = ArenaNew();
    Ctx cx = {};
    cx.a = arena;
    cx.app = app;
    const float highs[] = {NAN, 102, 1000, 108};
    const float lows[] = {10, 98, 90, 100};
    const float opens[] = {90, 99, 100, 101};
    const float closes[] = {100, 101, INFINITY, 107};
    El* chart = CandlestickChart::New(&cx, opens, highs, lows, closes, 4)
                    ->IntoEl();
    ScaleLinear scale = ChartCandlestickValueScale(*ChartOf(chart), 110.f);
    float at = -1;
    utassert(scale.Tick(98.f, &at) && at == 110.f);
    utassert(scale.Tick(103.f, &at) && at == 60.f);
    utassert(scale.Tick(108.f, &at) && at == 10.f);
    ArenaDelete(arena);

    auto view = EntityNew<CandlestickLayerView>(app);
    Window* win = TestWindowOpen(app, view, 400, 200);
    TestRunUntilParked(app);
    MotionSetReduced(true, app);
    CandlestickLayerView* state = view.Get(app);
    state->appear = false;
    state->visible = true;
    state->maxBandWidth = -1;
    state->gap = true;
    for (int i = 1; i <= 3; i++) {
        TestSimulateMouseMove(win, {-20, -20});
        TestDraw(win);
        TestAdvanceClock(app, 1000);
        TestDraw(win);
        state->tips = 0;
        TestSimulateMouseMove(win, {400.f * ((float)i + 0.5f) / 6.f, 40});
        CandlePaintOrder frame = RecordCandles(win);
        utassert(frame.count == 10);
        utassert((state->tips > 0) == (i != 2));
        utassert(i == 2 || state->tipIndex == i);
    }
    TestAppFree(app);
}

// candlestick_chart.rs:
// the_price_scale_includes_every_line_and_ignores_missing_samples.
static void ThePriceScaleIncludesEveryLineAndIgnoresMissingSamples() {
    TestSuite("candlestick line scale");
    App* app = TestAppNew();
    component::Init(app);
    Arena* arena = ArenaNew();
    Ctx cx = {};
    cx.a = arena;
    cx.app = app;
    // The first quote is incomplete, and its line still counts.
    const float opens[] = {NAN, 100, 100};
    const float highs[] = {110, 110, 110};
    const float lows[] = {90, 90, 90};
    const float closes[] = {105, 105, 105};
    const float upper[] = {130, NAN, INFINITY};
    const float lower[] = {NAN, 70, 70};
    El* chart = CandlestickChart::New(&cx, opens, highs, lows, closes, 3)
                    ->Line(StrL("Upper"), Rgb(255, 0, 0), upper)
                    ->Line(StrL("Lower"), Rgb(0, 0, 255), lower)
                    ->IntoEl();
    ScaleLinear scale = ChartCandlestickValueScale(*ChartOf(chart), 130.f);
    float tickAt = -1;
    utassert(scale.Tick(130.f, &tickAt) && tickAt == 10.f);
    utassert(scale.Tick(100.f, &tickAt) && tickAt == 70.f);
    utassert(scale.Tick(70.f, &tickAt) && tickAt == 130.f);

    // An isolated price has no segment.
    int at = 0;
    int first = -1;
    int last = -1;
    utassert(!ChartNextLineSegment(upper, 3, &at, &first, &last));
    at = 0;
    utassert(ChartNextLineSegment(lower, 3, &at, &first, &last));
    utassert(first == 1 && last == 2);
    utassert(!ChartNextLineSegment(lower, 3, &at, &first, &last));
    ArenaDelete(arena);
    TestAppFree(app);
}

struct CandleLineTooltipView {
    int rows[8] = {};
    double values[8] = {};
    int count = 0;
    bool custom = false;

    static Str Value(Arena* a, const void*, int row, double value, void* user) {
        auto* self = (CandleLineTooltipView*)user;
        if (self->count < 8) {
            self->rows[self->count] = row;
            self->values[self->count] = value;
        }
        self->count++;
        return StrDup(a, fmt("%.0f", value));
    }

    static El* Custom(Ctx* cx, const void*, void*) { return Div(cx->a); }

    static El* Render(CandleLineTooltipView* self, Ctx* cx) {
        static const float opens[] = {0, 1, 2};
        static const float highs[] = {2, 3, 4};
        static const float lows[] = {-1, 0, 1};
        static const float closes[] = {1, 2, 3};
        static const float missing[] = {NAN, NAN, NAN};
        static const float second[] = {42, NAN, NAN};
        CandlestickChart* chart =
            CandlestickChart::New(cx, opens, highs, lows, closes, 3)
                ->Line(StrL("First"), Rgb(255, 0, 0), missing)
                ->Line(StrL("Second"), Rgb(0, 0, 255), second)
                ->TooltipValue(&CandleLineTooltipView::Value, self)
                ->Id(StrL("line-tooltip"))
                ->Appear(false);
        if (self->custom) {
            chart->TooltipContent(&CandleLineTooltipView::Custom);
        }
        return Div(cx->a)->SizeFull()->Child(chart->IntoEl());
    }
};

// candlestick_chart.rs: a_missing_line_keeps_the_next_tooltip_index.
static void AMissingLineKeepsTheNextTooltipIndex() {
    TestSuite("candlestick line tooltip");
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CandleLineTooltipView>(app);
    Window* win = TestWindowOpen(app, view, 300, 100);
    CandleLineTooltipView* state = view.Get(app);
    TestDraw(win);
    TestSimulateMouseMove(win, {5, 20});
    TestAdvanceClock(app, 500);
    state->count = 0;
    TestDraw(win);
    const int rows[5] = {0, 1, 2, 3, 5};
    const double values[5] = {0, 2, -1, 1, 42};
    utassert(state->count == 5);
    for (int i = 0; i < 5; i++) {
        utassert(state->rows[i] == rows[i]);
        utassertnear((float)state->values[i], (float)values[i]);
    }

    state->custom = true;
    state->count = 0;
    TestDraw(win);
    utassert(state->count == 0);
    TestAppFree(app);
}

struct CandleLineGapView {
    static constexpr Rgba kBull{36, 123, 81, 255};
    static constexpr Rgba kLine{0, 0, 255, 255};

    static El* Render(CandleLineGapView*, Ctx* cx) {
        static const float opens[] = {10, 10, 10, 10, 10, 10, 10};
        static const float highs[] = {14, 14, 14, 14, 14, 14, 14};
        static const float lows[] = {6, 6, 6, 6, 6, 6, 6};
        static const float closes[] = {12, 12, 12, 12, 12, 12, 12};
        static const float line[] = {NAN, 11, 11, NAN, 11, 11, INFINITY};
        return Div(cx->a)
            ->SizeFull()
            ->Child(CandlestickChart::New(cx, opens, highs, lows, closes, 7)
                        ->Colors(kBull, kBull)
                        ->Line(StrL("Average"), kLine, line)
                        ->Interactive(false)
                        ->Appear(false)
                        ->IntoEl());
    }
};

static float CenterX(const Bounds& b) {
    return b.x + b.w * 0.5f;
}

struct CandleLinePaint {
    Bounds candles[14];
    int nCandles = 0;
    Bounds strokes[4];
    int nStrokes = 0;

    static void Visit(CandleLinePaint* self, const scene::PaintedShape& shape) {
        if (ChartColorEq(shape.color, CandleLineGapView::kBull)) {
            // Over the candles.
            utassert(self->nStrokes == 0);
            if (self->nCandles < 14) {
                self->candles[self->nCandles] = shape.bounds;
            }
            self->nCandles++;
        } else if (ChartColorEq(shape.color, CandleLineGapView::kLine)) {
            if (self->nStrokes < 4) {
                self->strokes[self->nStrokes] = shape.bounds;
            }
            self->nStrokes++;
        }
    }
};

// candlestick_chart.rs: a_line_starts_at_the_first_price_and_breaks_at_gaps.
static void ALineStartsAtTheFirstPriceAndBreaksAtGaps() {
    TestSuite("candlestick line gaps");
    App* app = TestAppNew();
    component::Init(app);
    Window* win =
        TestWindowOpen(app, EntityNew<CandleLineGapView>(app), 400, 200);
    TestRunUntilParked(app);
    scene::FrameBegin(&win->paint);
    TestDraw(win);
    scene::FrameEnd(&win->paint, nullptr);
    CandleLinePaint painted;
    scene::VisitPaintedShapes(
        &win->paint, MkFunc1(&CandleLinePaint::Visit, &painted), false, true);
    // A wick and a body each.
    utassert(painted.nCandles == 14);
    utassert(painted.nStrokes == 2);
    const int starts[2] = {1, 4};
    for (int i = 0; i < 2; i++) {
        float left = CenterX(painted.candles[2 * starts[i]]);
        float right = CenterX(painted.candles[2 * starts[i] + 2]);
        // The bounds hold the 2px stroke on both sides.
        utassert(fabsf(painted.strokes[i].x + 2.f - left) < 1.f);
        utassert(fabsf(painted.strokes[i].Right() - 2.f - right) < 1.f);
    }
    TestAppFree(app);
}

// A chart of values with gaps, and what it painted in its stroke color.
struct NonFiniteView {
    static constexpr Rgba kInk{12, 34, 56, 255};
    bool radar = false;
    int tips = 0;
    int shapes = 0;
    int vertices = 0;

    static El* Tip(Ctx* cx, const void*, void* user) {
        ((NonFiniteView*)user)->tips++;
        return Div(cx->a)->W(12)->H(12);
    }
    static El* Render(NonFiniteView* self, Ctx* cx) {
        static const float gaps[] = {1, NAN, 3, INFINITY, 2};
        static const int indices[] = {0, 1, 2, 3, 4};
        El* chart = self->radar ? RadarChart::New(cx, gaps, 5)
                                      ->Stroke(kInk)
                                      ->Dot()
                                      ->Appear(false)
                                      ->IntoEl()
                                : AreaChart::New(cx, gaps, 5)
                                      ->Stroke(kInk)
                                      ->Data(indices)
                                      ->TooltipContent(&Tip, self)
                                      ->Appear(false)
                                      ->IntoEl();
        return Div(cx->a)->SizeFull()->Child(chart->W(kFill)->H(kFill));
    }
    static void Visit(NonFiniteView* self, const scene::PaintedShape& shape) {
        if (!ChartColorEq(shape.color, kInk)) return;
        utassert(isfinite(shape.bounds.x) && isfinite(shape.bounds.y));
        self->shapes++;
        if (shape.bounds.w == 8.f && shape.bounds.h == 8.f) self->vertices++;
    }
    void Record(Window* win) {
        tips = shapes = vertices = 0;
        scene::FrameBegin(&win->paint);
        TestDraw(win);
        scene::FrameEnd(&win->paint, nullptr);
        scene::VisitPaintedShapes(&win->paint, MkFunc1(&Visit, this));
    }
};

// area_chart.rs and radar_chart.rs test_values_that_are_not_finite_are_left_out
// and area_chart.rs test_tooltip_has_no_dot_for_a_value_that_is_not_finite.
static void ValuesThatAreNotFiniteAreLeftOut() {
    App* app = TestAppNew();
    component::Init(app);
    MotionSetReduced(true, app);
    auto view = EntityNew<NonFiniteView>(app);
    NonFiniteView* self = view.Get(app);
    Window* win = TestWindowOpen(app, view, 400, 200);
    TestSuite("chart gaps");
    TestSimulateMouseMove(win, {-20, -20});
    TestDraw(win);
    TestAdvanceClock(app, 500);
    self->Record(win);
    int unhovered = self->shapes;
    utassert(self->tips == 0);
    // The tooltip shows at every point, its dot only where there is a value.
    for (int i = 0; i < 5; i++) {
        TestSimulateMouseMove(win, {std::min(399.f, 1.f + 100.f * i), 40});
        TestAdvanceClock(app, 500);
        self->Record(win);
        utassert(self->tips > 0);
        bool dot = self->shapes > unhovered;
        utassert(dot == (i != 1 && i != 3));
    }
    TestSimulateMouseMove(win, {-20, -20});
    self->radar = true;
    TestDraw(win);
    TestAdvanceClock(app, 500);
    self->Record(win);
    utassert(self->vertices == 3);
    TestAppFree(app);
}

// candlestick_chart.rs y_domain_pins_the_price_scale_and_extent.
static void YDomainPinsThePriceScaleAndExtent() {
    TestSuite("candlestick y domain");
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    const float opens[] = {10};
    const float highs[] = {12};
    const float lows[] = {8};
    const float closes[] = {11};
    El* pinned = CandlestickChart::New(&cx, opens, highs, lows, closes, 1)
                     ->YDomain(80, 120)
                     ->IntoEl();
    ChartValueExtent extent = {};
    ScaleLinear scale =
        ChartCandlestickValueScale(*ChartOf(pinned), 110.f, &extent);
    float at = -1;
    utassert(scale.Tick(80.f, &at) && at == 110.f);
    utassert(scale.Tick(100.f, &at) && at == 60.f);
    utassert(scale.Tick(120.f, &at) && at == 10.f);
    utassert(extent.ValueAt(110.f) == 80.0);
    utassert(extent.ValueAt(10.f) == 120.0);
    utassert(fabs(extent.ValueAt(0.f) - 124.0) < 1e-4);

    El* reversed = CandlestickChart::New(&cx, opens, highs, lows, closes, 1)
                       ->YDomain(120, 80)
                       ->IntoEl();
    scale = ChartCandlestickValueScale(*ChartOf(reversed), 110.f, &extent);
    utassert(scale.Tick(80.f, &at) && at == 110.f);
    utassert(scale.Tick(120.f, &at) && at == 10.f);
    utassert(extent.ValueAt(110.f) == 80.0);

    El* flat = CandlestickChart::New(&cx, opens, highs, lows, closes, 1)
                   ->YDomain(100, 100)
                   ->IntoEl();
    scale = ChartCandlestickValueScale(*ChartOf(flat), 110.f, &extent);
    utassert(!scale.Tick(100.f, &at));
    utassert(extent.hi == extent.lo);

    El* halfNan = CandlestickChart::New(&cx, opens, highs, lows, closes, 1)
                      ->YDomain(100, NAN)
                      ->IntoEl();
    scale = ChartCandlestickValueScale(*ChartOf(halfNan), 110.f, &extent);
    utassert(!scale.Tick(100.f, &at));

    const float nanHigh[] = {NAN};
    const float infLow[] = {INFINITY};
    El* empty = CandlestickChart::New(&cx, opens, nanHigh, infLow, closes, 1)
                    ->IntoEl();
    scale = ChartCandlestickValueScale(*ChartOf(empty), 110.f, &extent);
    utassert(!scale.Tick(100.f, &at));
    ArenaDelete(a);
}

struct CandleAxisView {
    static constexpr Rgba kBull{0x24, 0x7b, 0x51, 255};
    bool outside = true;
    bool inside = false;
    bool pinned = false;
    bool degenerate = false;
    bool narrow = false;
    bool offscreen = false;
    int labels = 0;
    float gutter = 0;
    float plotBottom = 0;
    El* root = nullptr;

    static Str CountTick(Arena* a, double value, void* user) {
        auto* self = (CandleAxisView*)user;
        self->labels++;
        return StrDup(a, fmt("%.0f", value));
    }
    static Str DollarTick(Arena* a, double value, void* user) {
        auto* self = (CandleAxisView*)user;
        self->labels++;
        return StrDup(a, fmt("$%.2f", value));
    }

    static El* Render(CandleAxisView* self, Ctx* cx) {
        self->labels = 0;
        static const float opens[] = {50000, 60000};
        static const float highs[] = {85000, 90000};
        static const float lows[] = {45000, 55000};
        static const float closes[] = {80000, 85000};
        static const float line[] = {100000, 70000};
        static const float smallOpen[] = {10, 20};
        static const float smallHigh[] = {30, 35};
        static const float smallLow[] = {5, 15};
        static const float smallClose[] = {20, 25};
        static const float pinOpen[] = {10, 18};
        static const float pinHigh[] = {14, 24};
        static const float pinLow[] = {8, 16};
        static const float pinClose[] = {12, 20};
        CandlestickChart* chart = nullptr;
        if (self->inside) {
            chart = CandlestickChart::New(cx, smallOpen, smallHigh, smallLow,
                                          smallClose, 2)
                        ->YAxis(true)
                        ->YAxisLabelPlacement(AxisLabelPlacement::Inside)
                        ->YTickCount(0)
                        ->YTickFormat(&CountTick, self);
        } else if (self->offscreen) {
            chart =
                CandlestickChart::New(cx, pinOpen, pinHigh, pinLow, pinClose, 2)
                    ->Colors(kBull, Rgb(255, 0, 0))
                    ->YDomain(100, 200)
                    ->Grid(false)
                    ->XAxis(false)
                    ->Interactive(false);
        } else if (self->degenerate) {
            chart =
                CandlestickChart::New(cx, pinOpen, pinHigh, pinLow, pinClose, 2)
                    ->Colors(kBull, Rgb(255, 0, 0))
                    ->YDomain(100, 100)
                    ->YAxis(true)
                    ->YTickFormat(&CountTick, self);
        } else if (self->narrow) {
            chart =
                CandlestickChart::New(cx, pinOpen, pinHigh, pinLow, pinClose, 2)
                    ->YAxis(true);
        } else if (self->pinned) {
            chart =
                CandlestickChart::New(cx, pinOpen, pinHigh, pinLow, pinClose, 2)
                    ->Colors(kBull, Rgb(255, 0, 0))
                    ->YDomain(12, 22)
                    ->YAxis(true)
                    ->YTickFormat(&CountTick, self);
        } else {
            chart = CandlestickChart::New(cx, opens, highs, lows, closes, 2)
                        ->Colors(kBull, Rgb(255, 0, 0))
                        ->Line(StrL("MA"), Rgb(0x25, 0x63, 0xeb), line)
                        ->YAxis(true)
                        ->YTickCount(4)
                        ->YTickFormat(&DollarTick, self);
        }
        self->root = chart->Appear(false)->IntoEl()->W(kFill)->H(kFill);
        return self->root;
    }
};

struct CandleAxisPaint {
    Rgba bull;
    Rgba grid;
    int candles = 0;
    int grids = 0;
    float minLeft = 1e9f;
    float maxBottom = -1e9f;
    float maxVisibleBottom = -1e9f;

    static void Visit(CandleAxisPaint* self, const scene::PaintedShape& shape) {
        if (ChartColorEq(shape.color, self->bull)) {
            self->candles++;
            if (shape.bounds.x < self->minLeft) {
                self->minLeft = shape.bounds.x;
            }
            float bottom = shape.bounds.Bottom();
            if (bottom > self->maxBottom) {
                self->maxBottom = bottom;
            }
            float visible = shape.visible.Bottom();
            if (shape.visible.h > 0 && visible > self->maxVisibleBottom) {
                self->maxVisibleBottom = visible;
            }
        } else if (ChartColorEq(shape.color, self->grid)) {
            self->grids++;
        }
    }
};

static CandleAxisPaint RecordAxis(Window* win, Rgba bull) {
    scene::FrameBegin(&win->paint);
    TestDraw(win);
    scene::FrameEnd(&win->paint, nullptr);
    CandleAxisPaint paint = {};
    paint.bull = bull;
    paint.grid = RuntimeStyleNow(win->app).chartGrid;
    scene::VisitPaintedShapes(&win->paint,
                              MkFunc1(&CandleAxisPaint::Visit, &paint));
    return paint;
}

// candlestick_chart.rs
// outside_y_axis_auto_fits_quotes_and_lines_and_reserves_gutter.
static void OutsideYAxisAutoFitsQuotesAndLinesAndReservesGutter() {
    TestSuite("candlestick outside y axis");
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CandleAxisView>(app);
    Window* win = TestWindowOpen(app, view, 300, 300, 1);
    TestDraw(win);
    CandleAxisView* state = view.Get(app);
    utassert(state->labels == 4);
    CandleAxisPaint paint = RecordAxis(win, CandleAxisView::kBull);
    utassert(paint.candles > 0);
    utassert(paint.minLeft >= kChartValueAxisGap);
    TestSimulateMouseMove(win, {8, 40});
    TestDraw(win);
    // Hovering the gutter leaves the candles unhighlighted; a hover inside
    // the plot still paints them.
    CandleAxisPaint gutter = RecordAxis(win, CandleAxisView::kBull);
    utassert(gutter.candles == paint.candles);
    TestAppFree(app);
}

// candlestick_chart.rs inside_y_axis_leaves_no_gutter_and_clamps_tick_count.
static void InsideYAxisLeavesNoGutterAndClampsTickCount() {
    TestSuite("candlestick inside y axis");
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CandleAxisView>(app);
    view.Get(app)->outside = false;
    view.Get(app)->inside = true;
    Window* win = TestWindowOpen(app, view, 300, 300, 1);
    TestDraw(win);
    CandleAxisView* state = view.Get(app);
    utassert(state->labels == 2);
    CandleAxisPaint paint = RecordAxis(win, ThemeNow(app).chartBullish);
    utassert(paint.candles > 0);
    utassert(paint.minLeft < kChartValueAxisGap);
    TestAppFree(app);
}

// candlestick_chart.rs
// pinned_y_domain_clips_candles_to_plot_area_without_bleeding_past_x_axis.
static void PinnedYDomainClipsCandlesToPlotAreaWithoutBleedingPastXAxis() {
    TestSuite("candlestick pinned clip");
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CandleAxisView>(app);
    view.Get(app)->pinned = true;
    Window* win = TestWindowOpen(app, view, 300, 300, 1);
    TestDraw(win);
    CandleAxisView* state = view.Get(app);
    utassert(state->labels > 0);
    CandleAxisPaint paint = RecordAxis(win, CandleAxisView::kBull);
    utassert(paint.candles > 0);
    // The plot sits above the 18 DIP x-axis gap, and the clip keeps every
    // visible candle edge at or above that baseline.
    utassert(paint.maxVisibleBottom <= 300.f - 18.f + 0.5f);

    auto off = EntityNew<CandleAxisView>(app);
    off.Get(app)->offscreen = true;
    Window* offWin = TestWindowOpen(app, off, 300, 300, 1);
    TestDraw(offWin);
    CandleAxisPaint hidden = RecordAxis(offWin, CandleAxisView::kBull);
    utassert(hidden.candles == 0);
    // Candles completely outside the domain are clipped away.
    bool anyVisible = false;
    struct Visible {
        Rgba bull;
        bool* any;
        static void Visit(Visible* self, const scene::PaintedShape& shape) {
            if (ChartColorEq(shape.color, self->bull) && shape.visible.h > 0 &&
                shape.visible.w > 0) {
                *self->any = true;
            }
        }
    } visible{CandleAxisView::kBull, &anyVisible};
    scene::FrameBegin(&offWin->paint);
    TestDraw(offWin);
    scene::FrameEnd(&offWin->paint, nullptr);
    scene::VisitPaintedShapes(&offWin->paint,
                              MkFunc1(&Visible::Visit, &visible));
    utassert(!anyVisible);
    TestAppFree(app);
}

// candlestick_chart.rs
// degenerate_y_domain_and_narrow_bounds_skip_labels_tooltip_and_grid.
static void DegenerateYDomainAndNarrowBoundsSkipLabelsTooltipAndGrid() {
    TestSuite("candlestick degenerate domain");
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CandleAxisView>(app);
    view.Get(app)->degenerate = true;
    Window* win = TestWindowOpen(app, view, 300, 300, 1);
    TestDraw(win);
    utassert(view.Get(app)->labels == 0);
    CandleAxisPaint paint = RecordAxis(win, CandleAxisView::kBull);
    utassert(paint.candles == 0);

    auto narrow = EntityNew<CandleAxisView>(app);
    narrow.Get(app)->narrow = true;
    Window* narrowWin = TestWindowOpen(app, narrow, 20, 200, 1);
    TestDraw(narrowWin);
    CandleAxisPaint thin = RecordAxis(narrowWin, ThemeNow(app).chartBullish);
    utassert(thin.grids == 0);
    TestAppFree(app);
}

// candlestick_chart.rs hover_lays_the_x_scale_out_once_a_frame and
// a_prepared_x_scale_serves_only_its_width. The canvas builds the indexed
// band scale locally in each draw, with no separate prepaint slot to reset.
static void CandlestickHoverBandFollowsTheCurrentPlot() {
    TestSuite("candlestick frame scale");
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<CandlestickLayerView>(app);
    Window* win = TestWindowOpen(app, view, 400, 200);
    TestRunUntilParked(app);
    BaseThemeGlobal(app)->plot = base_theme::PlotTheme::New();
    MotionSetReduced(true, app);
    CandlestickLayerView* state = view.Get(app);
    state->appear = false;
    state->visible = true;
    state->maxBandWidth = -1;
    TestSimulateMouseMove(win, {-10, -10});
    CandlePaintOrder unhovered = RecordCandles(win);
    utassert(state->tips == 0 && unhovered.tip < 0 && unhovered.band.w == 0);

    TestSimulateMouseMove(win, {100, 40});
    auto checkHover = [&](int expectedIndex) {
        int tips = state->tips;
        CandlePaintOrder frame = RecordCandles(win);
        utassert(state->tips == tips + 1 && state->tipIndex == expectedIndex);
        utassert(frame.count == state->count * 2);
        utassert(frame.tip > frame.lastCandle);
        const Bounds wick = frame.candles[expectedIndex * 2].bounds;
        const Bounds body = frame.candles[expectedIndex * 2 + 1].bounds;
        utassert(fabsf(frame.band.CenterX() - wick.CenterX()) <= 1.f);
        utassert(fabsf(frame.band.w * 0.8f - body.w) <= 1.f);
        utassertnear(frame.band.h, 182.f);
    };
    checkHover(1);
    TestSimulateResize(win, 240, 200);
    checkHover(2);
    state->count = 4;
    checkHover(1);

    TestSimulateMouseMove(win, {100, 190});
    int tips = state->tips;
    CandlePaintOrder axis = RecordCandles(win);
    utassert(state->tips == tips && axis.tip < 0 && axis.band.w == 0);
    TestAppFree(app);
}

// radar_chart.rs: test_radar_chart_hovered_index. Bounds 200x200 => center
// (100, 100), default outer radius 80, hover region 80 + 10 (label gap).
static void RadarChartHoveredIndex() {
    Size bounds = {200, 200};
    float r = 200 * 0.4f;
    float gap = kRadarDefaultLabelGap;
    // The four spokes point at 12, 3, 6 and 9 o'clock.
    utassert(RadarHoveredIndex(4, r, gap, {100, 30}, bounds) == 0);
    utassert(RadarHoveredIndex(4, r, gap, {170, 100}, bounds) == 1);
    utassert(RadarHoveredIndex(4, r, gap, {100, 170}, bounds) == 2);
    utassert(RadarHoveredIndex(4, r, gap, {30, 100}, bounds) == 3);
    // Nearest spoke wins between two spokes.
    utassert(RadarHoveredIndex(4, r, gap, {110, 40}, bounds) == 0);
    utassert(RadarHoveredIndex(4, r, gap, {160, 90}, bounds) == 1);
    // Outside the radar.
    utassert(RadarHoveredIndex(4, r, gap, {100, 5}, bounds) == -1);
    utassert(RadarHoveredIndex(4, r, gap, {5, 5}, bounds) == -1);
    utassert(RadarHoveredIndex(0, r, gap, {100, 100}, bounds) == -1);
}

// radial_bar_chart.rs. A 200x200 plot, centred on (100, 100).
static RadialBarChart* RadialChartOf(Ctx* cx, const float* values, int n) {
    return RadialBarChart::New(cx, values, n);
}

static void RadialBarChartBuilder() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    float values[2] = {40, 80};
    Rgba red = RgbaHex(0xff0000);
    RadialBarChart* chart = RadialChartOf(&cx, values, 2)
                                ->MaxValue(100)
                                ->Color(red)
                                ->InnerRadius(30)
                                ->OuterRadius(90)
                                ->StartAngle(-kPi * 0.5f)
                                ->EndAngle(kPi * 0.5f)
                                ->Track(false)
                                ->TooltipName(StrL("Chrome"))
                                ->TooltipValue(StrL("40%"))
                                ->AccessibilityLabel(StrL("Browser share"))
                                ->Interactive(false)
                                ->Id(StrL("radial"));
    utassert(len(chart->bars) == 2);
    utassertnear(chart->bars[0].value, 40);
    utassertnear(chart->bars[1].value, 80);
    utassert(chart->hasMaxValue && chart->maxValue == 100);
    float inner = 0, outer = 0;
    chart->Radii(200, &inner, &outer);
    utassertnear(inner, 30);
    utassertnear(outer, 90);
    utassertnear(chart->Sweep(), kPi);
    utassert(!chart->track);
    utassert(ChartColorEq(chart->color, red));
    utassert(StrEq(chart->bars[1].tooltipName, StrL("Chrome")));
    utassert(StrEq(chart->bars[1].tooltipValue, StrL("40%")));
    utassert(StrEq(chart->accessibilityLabel, StrL("Browser share")));
    utassert(!chart->interactive);
    utassert(chart->id == IdFoldName(cx.path, StrL("radial")));
    ArenaDelete(a);
}

// The bars and the gaps between them fill the radii exactly, first datum
// innermost, and a single bar has no gap to leave.
static void BarsFillTheRadiiFromTheInsideOut() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    float values[3] = {1, 2, 3};
    RadialBarChart* chart =
        RadialChartOf(&cx, values, 3)->InnerRadius(20)->OuterRadius(90);
    float inner = 0, outer = 0;
    chart->Radii(200, &inner, &outer);
    gpui::plot::ScaleBand scale = chart->BandScale(inner, outer);
    utassertnear(scale.BandWidth(), 20);
    float ticks[3] = {};
    for (int i = 0; i < 3; i++) {
        utassert(scale.Tick(i, &ticks[i]));
    }
    utassertnear(ticks[0], 20);
    utassertnear(ticks[1], 45);
    utassertnear(ticks[2], 70);

    float one[1] = {1};
    RadialBarChart* single =
        RadialChartOf(&cx, one, 1)->InnerRadius(70)->OuterRadius(90);
    single->Radii(200, &inner, &outer);
    scale = single->BandScale(inner, outer);
    float tick = 0;
    utassert(scale.Tick(0, &tick));
    utassertnear(tick, 70);
    utassertnear(scale.BandWidth(), 20);
    ArenaDelete(a);
}

static void RadiiDefaultToTheHeightAndNeverCross() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    float one[1] = {1};
    float inner = 0, outer = 0;
    RadialChartOf(&cx, one, 1)->Radii(200, &inner, &outer);
    utassertnear(outer, 80);
    utassertnear(inner, 80 * 0.3f);
    RadialChartOf(&cx, one, 1)->OuterRadius(50)->Radii(200, &inner, &outer);
    utassertnear(outer, 50);
    utassertnear(inner, 50 * 0.3f);
    RadialChartOf(&cx, one, 1)->InnerRadius(95)->Radii(200, &inner, &outer);
    utassertnear(inner, 80);
    utassertnear(outer, 80);
    RadialChartOf(&cx, one, 1)->InnerRadius(-5)->Radii(200, &inner, &outer);
    utassertnear(inner, 0);
    utassertnear(outer, 80);
    RadialChartOf(&cx, one, 1)
        ->InnerRadius(NAN)
        ->OuterRadius(NAN)
        ->Radii(200, &inner, &outer);
    utassertnear(inner, 0);
    utassertnear(outer, 0);
    ArenaDelete(a);
}

static void ASweepIsAtMostOneTurnClockwise() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    utassertnear(RadialBarChart::New(&cx)->Sweep(), 2.f * kPi);
    utassertnear(RadialBarChart::New(&cx)
                     ->StartAngle(-kPi * 0.5f)
                     ->EndAngle(kPi * 0.5f)
                     ->Sweep(),
                 kPi);
    utassertnear(
        RadialBarChart::New(&cx)->StartAngle(0)->EndAngle(4.f * kPi)->Sweep(),
        2.f * kPi);
    utassertnear(
        RadialBarChart::New(&cx)->StartAngle(kPi)->EndAngle(0)->Sweep(), 0);
    utassertnear(
        RadialBarChart::New(&cx)->StartAngle(NAN)->EndAngle(kPi)->Sweep(), 0);
    ArenaDelete(a);
}

// A value past the maximum stops at the end angle, and one with no length
// to draw (zero, negative, not finite) fills nothing.
static void ABarFillsItsShareOfTheMaximum() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    float mixed[6] = {50, 200, 0, -50, NAN, INFINITY};
    RadialBarChart* chart = RadialChartOf(&cx, mixed, 6)->MaxValue(100);
    float maximum = chart->ResolveMaxValue();
    float want[6] = {0.5f, 1, 0, 0, 0, 0};
    for (int i = 0; i < 6; i++) {
        utassertnear(chart->Share(i, maximum), want[i]);
    }
    // The largest finite value is the default maximum.
    float finite[4] = {10, INFINITY, 40, NAN};
    chart = RadialChartOf(&cx, finite, 4);
    maximum = chart->ResolveMaxValue();
    utassertnear(chart->Share(0, maximum), 0.25f);
    utassertnear(chart->Share(1, maximum), 0);
    utassertnear(chart->Share(2, maximum), 1);
    utassertnear(chart->Share(3, maximum), 0);
    // A maximum nothing can be a share of leaves every bar empty rather
    // than dividing by it.
    float empty[2] = {0, -1};
    chart = RadialChartOf(&cx, empty, 2);
    maximum = chart->ResolveMaxValue();
    utassertnear(chart->Share(0, maximum), 0);
    utassertnear(chart->Share(1, maximum), 0);
    float bad[] = {0, -10, NAN, INFINITY};
    float one[1] = {1};
    for (float maximumBad : bad) {
        chart = RadialChartOf(&cx, one, 1)->MaxValue(maximumBad);
        utassertnear(chart->Share(0, chart->ResolveMaxValue()), 0);
    }
    chart = RadialBarChart::New(&cx);
    utassert(len(chart->bars) == 0);
    ArenaDelete(a);
}

static void TheCursorFindsABarAlongItsWholeTrack() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    Size bounds = {200, 200};
    // Bars at 20..46.7 and 53.3..80 from the centre, the gap split at 50.
    float fullValues[2] = {1, 100};
    RadialBarChart* full =
        RadialChartOf(&cx, fullValues, 2)->InnerRadius(20)->OuterRadius(80);
    utassert(full->HoveredIndex({100, 70}, bounds) == 0);
    utassert(full->HoveredIndex({100, 30}, bounds) == 1);
    // The first bar fills 1% of its track; the rest of the track is still it.
    utassert(full->HoveredIndex({70, 100}, bounds) == 0);
    // Either side of the middle of the gap.
    utassert(full->HoveredIndex({100, 51}, bounds) == 0);
    utassert(full->HoveredIndex({100, 49}, bounds) == 1);
    // The hole and past the rim.
    utassert(full->HoveredIndex({100, 95}, bounds) == -1);
    utassert(full->HoveredIndex({100, 10}, bounds) == -1);

    // A half gauge over the top has nothing below its centre.
    RadialBarChart* gauge = RadialChartOf(&cx, fullValues, 2)
                                ->InnerRadius(20)
                                ->OuterRadius(80)
                                ->StartAngle(-kPi * 0.5f)
                                ->EndAngle(kPi * 0.5f);
    utassert(gauge->HoveredIndex({100, 30}, bounds) == 1);
    utassert(gauge->HoveredIndex({100, 170}, bounds) == -1);

    // A value that is not finite has nothing to report, and its neighbour
    // keeps its own index. Nor has a chart with no data.
    float gapValues[2] = {NAN, 100};
    RadialBarChart* gap =
        RadialChartOf(&cx, gapValues, 2)->InnerRadius(20)->OuterRadius(80);
    utassert(gap->HoveredIndex({100, 70}, bounds) == -1);
    utassert(gap->HoveredIndex({100, 30}, bounds) == 1);
    utassert(RadialBarChart::New(&cx)->HoveredIndex({100, 50}, bounds) == -1);
    ArenaDelete(a);
}

static void BarsFadeByTheirDistanceFromTheHoveredOne() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    float values[3] = {1, 2, 3};
    RadialBarChart* chart = RadialChartOf(&cx, values, 3);
    utassertnear(chart->Emphasis(0), 1);
    chart->hasHover = true;
    chart->hoverIndex = 1;
    chart->hoverFocus = 1;
    utassertnear(chart->Emphasis(1), 1);
    utassertnear(chart->Emphasis(0), 1.f - 0.45f);
    utassertnear(chart->Emphasis(2), 1.f - 0.45f);
    ArenaDelete(a);
}

// Values and shapes with nothing to draw are skipped, not tessellated.
struct DegenerateRadialView {
    static El* Render(DegenerateRadialView* self, Ctx* cx) {
        (void)self;
        static const float values[] = {1, 0, -2, NAN, INFINITY, 3};
        El* root = Div(cx->a)->W(100)->H(100);
        root->Child(
            RadialBarChart::New(cx, values, 6)->Id(StrL("values"))->IntoEl());
        root->Child(RadialBarChart::New(cx, values, 6)
                        ->Id(StrL("no-sweep"))
                        ->EndAngle(-1)
                        ->IntoEl());
        root->Child(RadialBarChart::New(cx, values, 6)
                        ->Id(StrL("no-width"))
                        ->InnerRadius(400)
                        ->IntoEl());
        root->Child(RadialBarChart::New(cx)->Id(StrL("empty"))->IntoEl());
        // Data with no value accessor paints nothing, as Rust's paint returns
        // when `value` is unset.
        RadialBarChart* bare =
            RadialBarChart::New(cx)->Bar(1)->Id(StrL("no-value"));
        bare->valued = false;
        root->Child(bare->IntoEl());
        return root;
    }
};

static void DegenerateRadialBarsPaintWithoutPanicking() {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<DegenerateRadialView>(app);
    Window* win = TestWindowOpen(app, view, 100, 100);
    TestDraw(win);
    TestAppFree(app);
}

// radar_chart.rs: test_radar_chart_builder, plus series_stroke's defaults —
// each series takes the next theme chart colour, and its fill the stroke at
// 0.3 until it is given one.
static void RadarChartBuilder() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    const Theme& th = ThemeNow(&app);
    float as[2] = {80, 50};
    float bs[2] = {60, 90};
    Rgba red = RgbaHex(0xff0000);
    RadarChart* chart = RadarChart::New(&cx, as, 2)
                            ->Stroke(red)
                            ->Fill(red)
                            ->Tooltip(StrL("A"))
                            ->Value(bs)
                            ->MaxValue(100)
                            ->OuterRadius(120)
                            ->LabelGap(8)
                            ->Grid(false)
                            ->GridLevels(5)
                            ->Dot()
                            ->Id(StrL("radar"));
    utassert(len(chart->more) == 1);
    utassert(ChartColorEq(chart->stroke, red) &&
             ChartColorEq(chart->fill, red));
    utassert(StrEq(chart->tooltipName, StrL("A")));
    utassert(!chart->more[0].name.s);
    utassert(ChartColorEq(chart->more[0].stroke, th.chart2));
    utassert(
        ChartColorEq(chart->more[0].fillTop, RgbaOpacity(th.chart2, 0.3f)));
    utassert(chart->domainMin == 0 && chart->domainMax == 100);
    utassertnear(chart->outerRadius, 120);
    utassertnear(chart->labelGap, 8);
    utassert(!chart->grid && chart->gridLevels == 5 && chart->dot);
    utassert(chart->id == IdFoldName(cx.path, StrL("radar")));
    utassertnear(chart->ResolveOuterRadius(300), 120);

    RadarChart* plain = RadarChart::New(&cx, as, 2);
    utassert(ChartColorEq(plain->stroke, th.chart1));
    utassert(ChartColorEq(plain->fill, RgbaOpacity(th.chart1, 0.3f)));
    utassertnear(plain->ResolveOuterRadius(200), 80);
    // A later stroke carries an unset fill with it, and a set one stays.
    plain->Value(bs)->Stroke(red);
    utassert(ChartColorEq(plain->more[0].fillTop, RgbaOpacity(red, 0.3f)));
    plain->Fill(th.chart3)->Stroke(th.chart4);
    utassert(ChartColorEq(plain->more[0].fillTop, th.chart3));
    El* e = plain->IntoEl();
    utassert(ChartOf(e)->nMore == 1 && ChartOf(e)->more[0].ys == bs);
    utassert(e->customPaint != nullptr && plain->el == e);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

// bar_chart.rs: the_tooltip_swatch_follows_the_bar_color. A solid fill as is,
// a fill_gradient by its first stop, and the default fill for a ramp across
// the plot. the_tooltip_reads_the_painted_bar_frame checks Rust's frame
// arithmetic, which the colour here does not need.
static void TheTooltipSwatchFollowsTheBarColor() {
    Rgba chart2 = Rgb(1, 2, 3);
    Rgba gain = Rgb(0, 255, 0);
    Rgba loss = Rgb(255, 0, 0);
    ChartSeries bars;
    bars.kind = ChartKind::Bar;
    bars.stroke = chart2;
    utassert(ChartColorEq(ChartBarTooltipColor(bars, 0), chart2));
    Rgba fills[2] = {gain, loss};
    ChartSeries solid = bars;
    solid.barFills = fills;
    utassert(ChartColorEq(ChartBarTooltipColor(solid, 1), loss));
    ChartSeries diagonal = bars;
    diagonal.barGradient = true;
    diagonal.barGradientDiagonal = true;
    diagonal.barFillFrom = gain;
    diagonal.barFillTo = loss;
    utassert(ChartColorEq(ChartBarTooltipColor(diagonal, 0), chart2));
    ChartSeries stops = diagonal;
    stops.barGradientDiagonal = false;
    utassert(ChartColorEq(ChartBarTooltipColor(stops, 0), gain));
}

// Two series: 1 and 3, 2 and -1, 4 and a missing value.
static void TwoBarSeries(ChartSeries* chart, const float* a, const float* b,
                         ChartSeriesExtra* extra) {
    *chart = {};
    chart->kind = ChartKind::Bar;
    chart->ys = a;
    chart->n = 3;
    chart->stroke = Rgb(1, 2, 3);
    chart->bandPadding = 0.4f;
    chart->bandPaddingOuter = 0.2f;
    chart->maxBandWidth = 30;
    chart->xAxis = true;
    chart->valueTickCount = 5;
    *extra = {};
    extra->ys = b;
    extra->stroke = Rgb(4, 5, 6);
    chart->more = extra;
    chart->nMore = 1;
}

// bar_chart.rs: the_bars_of_a_group_share_its_band.
static void TheBarsOfAGroupShareItsBand() {
    const float a[3] = {1, 2, 4};
    const float b[3] = {3, -1, NAN};
    ChartSeriesExtra extra;
    ChartSeries chart;
    TwoBarSeries(&chart, a, b, &extra);
    chart.maxBandWidth = 10;
    ChartBarFrame bars[4];
    int n = ChartLayoutBars(chart, 0, 0, 0, 100, 82, 0, 0, bars, 4);
    utassert(n == 2);
    // The cap is for each bar, so a group of two may be wider than one bar.
    float group = bars[1].x + bars[1].w - bars[0].x;
    utassert(group > 10.f);
    utassert(bars[1].x > bars[0].x + bars[0].w);
    utassertnear(bars[0].w, bars[1].w);
    utassertnear(bars[0].y + bars[0].h, bars[1].y + bars[1].h);
    n = ChartLayoutBars(chart, 2, 0, 0, 100, 82, 0, 0, bars, 4);
    utassert(n == 1);
}

// bar_chart.rs: stacked_bars_start_where_the_last_one_ends.
static void StackedBarsStartWhereTheLastOneEnds() {
    const float a[3] = {1, 2, 4};
    const float b[3] = {3, -1, NAN};
    ChartSeriesExtra extra;
    ChartSeries chart;
    TwoBarSeries(&chart, a, b, &extra);
    chart.barStacked = true;
    chart.barRadius = 4;
    float lo = 0;
    float hi = 0;
    ChartBarDataExtent(chart, &lo, &hi);
    utassert(lo == -1.f && hi == 4.f);
    ChartBarFrame bars[4];
    int n = ChartLayoutBars(chart, 0, 0, 0, 100, 82, 0, 0, bars, 4);
    utassert(n == 2);
    utassertnear(bars[0].x, bars[1].x);
    utassertnear(bars[1].y + bars[1].h, bars[0].y);
    utassert(fabsf(bars[1].h - 3.f * bars[0].h) < 0.05f);
    utassert(bars[0].radii.tl == 0 && bars[0].radii.bl == 4);
    utassert(bars[1].radii.tl == 4 && bars[1].radii.bl == 0);
    n = ChartLayoutBars(chart, 1, 0, 0, 100, 82, 0, 0, bars, 4);
    utassert(n == 2);
    utassertnear(bars[1].y, bars[0].y + bars[0].h);
    utassert(bars[0].radii.tl == 4 && bars[0].radii.bl == 0);
    utassert(bars[1].radii.tl == 0 && bars[1].radii.bl == 4);
    n = ChartLayoutBars(chart, 2, 0, 0, 100, 82, 0, 0, bars, 4);
    utassert(n == 1);
    utassert(bars[0].radii.tl == 4 && bars[0].radii.br == 4);
}

// bar_chart.rs: a_group_with_negative_values_keeps_its_band_labels_apart.
static void AGroupWithNegativeValuesKeepsItsBandLabelsApart() {
    const float a[3] = {1, 2, 4};
    const float b[3] = {3, -1, NAN};
    ChartSeriesExtra extra;
    ChartSeries chart;
    TwoBarSeries(&chart, a, b, &extra);
    utassert(ChartBarLabelAxisGap(chart) == 18.f);
    utassert(ChartBarHasBarsOnBothSides(chart));
    chart.barLabels = true;
    extra.barLabels = true;
    utassert(ChartBarLabelAxisGap(chart) == 30.f);
    chart.barStacked = true;
    utassert(ChartBarLabelAxisGap(chart) == 18.f);
    chart.barStacked = false;
    chart.xAxis = false;
    utassert(ChartBarLabelAxisGap(chart) == 0.f);

    const float single[2] = {1, -2};
    ChartSeries one = {};
    one.kind = ChartKind::Bar;
    one.ys = single;
    one.n = 2;
    one.barLabels = true;
    one.xAxis = true;
    utassert(!ChartBarHasBarsOnBothSides(one));
    utassert(ChartBarLabelAxisGap(one) == 18.f);
}

// bar_chart.rs: a_stack_lies_along_a_horizontal_value_axis.
static void AStackLiesAlongAHorizontalValueAxis() {
    const float a[3] = {1, 2, 4};
    const float b[3] = {3, -1, NAN};
    ChartSeriesExtra extra;
    ChartSeries chart;
    TwoBarSeries(&chart, a, b, &extra);
    chart.barStacked = true;
    chart.barRadius = 4;
    chart.barAlign = BarAlign::Left;
    ChartBarFrame bars[4];
    int n = ChartLayoutBars(chart, 0, 0, 0, 200, 100, 52, 36, bars, 4);
    utassert(n == 2);
    utassertnear(bars[0].y, bars[1].y);
    utassertnear(bars[0].x + bars[0].w, bars[1].x);
    utassert(bars[1].radii.tl == 0 && bars[1].radii.bl == 0);
    utassert(bars[1].radii.tr == 4 && bars[1].radii.br == 4);
}

// bar_chart.rs: stack_labels_must_fit_in_both_dimensions.
static void StackLabelsMustFitInBothDimensions() {
    utassert(!ChartStackLabelFits(false, 60.f, 7.5f, 30.f));
    utassert(!ChartStackLabelFits(true, 60.f, 7.5f, 30.f));
    utassert(!ChartStackLabelFits(false, 8.f, 40.f, 30.f));
    utassert(!ChartStackLabelFits(true, 25.f, 40.f, 30.f));
    utassert(ChartStackLabelFits(false, 60.f, 30.f, 30.f));
    utassert(ChartStackLabelFits(true, 60.f, 10.f, 30.f));
}

// bar_chart.rs: settings_belong_to_the_series_before_them.
static void SettingsBelongToTheSeriesBeforeThem() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    const float first[3] = {1, 2, 4};
    const float second[3] = {3, -1, NAN};
    BarChart* chart = BarChart::New(&cx, first, 3)
                          ->Value(second)
                          ->Value(first)
                          ->Fill(Rgb(255, 0, 0))
                          ->Name(StrL("c"));
    utassert(len(chart->more) == 2);
    utassert(!chart->tooltipName.s);
    utassert(!chart->more[0].name.s);
    utassert(StrEq(chart->more[1].name, StrL("c")));
    El* el = chart->IntoEl();
    const ChartSeries* series = ChartOf(el);
    const Theme& th = ThemeNow(&app);
    utassert(ChartColorEq(ChartBarTooltipColor(*series, 0, 0), th.chart2));
    utassert(ChartColorEq(ChartBarTooltipColor(*series, 0, 1), th.chart4));
    utassert(ChartColorEq(ChartBarTooltipColor(*series, 0, 2), Rgb(255, 0, 0)));
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// bar_chart.rs: a_lone_series_keeps_a_datum_without_a_finite_value.
static void ALoneSeriesKeepsADatumWithoutAFiniteValue() {
    const float ys[2] = {NAN, 2};
    ChartSeries chart = {};
    chart.kind = ChartKind::Bar;
    chart.ys = ys;
    chart.n = 2;
    chart.bandPadding = 0.4f;
    chart.bandPaddingOuter = 0.2f;
    chart.maxBandWidth = 30;
    chart.xAxis = true;
    chart.valueTickCount = 5;
    float lo = 0;
    float hi = 0;
    ChartBarDataExtent(chart, &lo, &hi);
    utassert(lo == 0.f && hi == 2.f);
    ChartBarFrame bars[2];
    int n = ChartLayoutBars(chart, 0, 0, 0, 100, 82, 0, 0, bars, 2);
    utassert(n == 1 && bars[0].h == 0.f);
    n = ChartLayoutBars(chart, 1, 0, 0, 100, 82, 0, 0, bars, 2);
    utassert(n == 1 && bars[0].h > 0.f);
}

// bar_chart.rs: negative_horizontal_labels_stay_inside_the_chart.
static void NegativeHorizontalLabelsStayInsideTheChart() {
    const float ys[2] = {-100, 50};
    ChartSeries chart = {};
    chart.kind = ChartKind::Bar;
    chart.ys = ys;
    chart.n = 2;
    chart.barAlign = BarAlign::Left;
    chart.barLabels = true;
    chart.bandPadding = 0.4f;
    chart.bandPaddingOuter = 0.2f;
    chart.maxBandWidth = 30;
    chart.xAxis = true;
    chart.valueTickCount = 5;
    ChartBarFrame bars[2];
    // "-100" at the chart's 10px text is under 30px, and the value-end
    // gutter keeps at least that plus the text gap.
    int n = ChartLayoutBars(chart, 0, 0, 0, 200, 120, 52, 36, bars, 2);
    utassert(n == 1);
    utassert(bars[0].x >= 30.f + 2.f);
}

// line_chart.rs: prepaint_refreshes_the_y_scale_even_at_the_same_height.
// The chart is rebuilt each frame here, so the y scale is taken from the
// current data. A height change uses the new plot height.
static void PrepaintRefreshesTheYScaleEvenAtTheSameHeight() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    float ys[3] = {1, 2, NAN};
    El* line =
        LineChart::New(&cx, ys, 3)->XAxis(false)->YPadding(0, 0)->IntoEl();
    ScaleLinear y = ChartPointValueScale(*ChartOf(line), 50.f);
    float at = -1;
    utassert(y.Tick(2, &at) && at == 0.f);

    ys[1] = 4;
    line = LineChart::New(&cx, ys, 3)->XAxis(false)->YPadding(0, 0)->IntoEl();
    y = ChartPointValueScale(*ChartOf(line), 50.f);
    utassert(y.Tick(2, &at) && at == 25.f);
    y = ChartPointValueScale(*ChartOf(line), 100.f);
    utassert(y.Tick(2, &at) && at == 50.f);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// line_chart.rs: positions_keep_duplicate_labels_separate_without_reading_them.
static void PositionsKeepDuplicateLabelsSeparateWithoutReadingThem() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    const float ys[3] = {1, 2, 3};
    const char* labels[3] = {"same", "same", "same"};
    El* line = LineChart::New(&cx, ys, 3)
                   ->Labels(labels)
                   ->PointCount(5)
                   ->YDomain(0, 4)
                   ->XAxis(false)
                   ->YPadding(0, 0)
                   ->IntoEl();
    const ChartSeries* chart = ChartOf(line);
    float range[2] = {};
    ChartPointRange(0.f, 100.f, chart->n,
                    ChartAxisPointCount(chart->pointCount, chart->n), range);
    const float xs[3] = {0, 1, 2};
    ScalePoint x = ScalePoint::New(xs, 3, range, 2);
    float at = -1;
    utassert(x.TickAt(2, &at) && at == 50.f);
    utassert(x.NearestIndex(25.f) == 1);
    utassert(!x.TickAt(3, &at));
    ScaleLinear y = ChartPointValueScale(*chart, 50.f);
    utassert(y.Tick(2, &at) && at == 25.f);

    const float one[1] = {1};
    El* single = LineChart::New(&cx, one, 1)->IntoEl();
    ChartPointRange(0.f, 100.f, 1, ChartAxisPointCount(0, 1), range);
    x = ScalePoint::New(xs, 1, range, 2);
    utassert(x.TickAt(0, &at) && at == 50.f);
    utassert(x.NearestIndex(99.f) == 0);
    utassert(ChartOf(single)->n == 1);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// line_chart.rs: every_series_fits_the_scales.
static void EverySeriesFitsTheScales() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    const float first[2] = {1, -5};
    const float second[2] = {40, 2};
    El* line = LineChart::New(&cx, first, 2)
                   ->Y(second)
                   ->XAxis(false)
                   ->YPadding(0, 0)
                   ->IntoEl();
    ScaleLinear y = ChartPointValueScale(*ChartOf(line), 50.f);
    float at = -1;
    utassert(y.Tick(40, &at) && at == 0.f);
    utassert(y.Tick(-5, &at) && at == 50.f);
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// line_chart.rs: settings_belong_to_the_series_before_them.
static void LineSettingsBelongToTheSeriesBeforeThem() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    const float one[1] = {1};
    Rgba red = Rgb(255, 0, 0);
    Rgba blue = Rgb(0, 0, 255);
    LineChart* chart = LineChart::New(&cx, one, 1)
                           ->Stroke(red)
                           ->Name(StrL("a"))
                           ->Y(one)
                           ->Y(one)
                           ->Name(StrL("c"))
                           ->Stroke(red)
                           ->Stroke(blue);
    utassert(StrEq(chart->tooltipName, StrL("a")));
    utassert(!chart->more[0].name.s);
    utassert(StrEq(chart->more[1].name, StrL("c")));
    const Theme& th = ThemeNow(&app);
    utassert(ChartColorEq(chart->stroke, red));
    utassert(ChartColorEq(chart->more[0].stroke, th.chart4));
    utassert(ChartColorEq(chart->more[1].stroke, blue));
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// line_chart.rs: a_series_without_a_value_has_no_point.
static void ASeriesWithoutAValueHasNoPoint() {
    const float first[1] = {1};
    const float second[1] = {NAN};
    const float third[1] = {3};
    ChartSeriesExtra extra[2] = {};
    extra[0].ys = second;
    extra[1].ys = third;
    ChartSeries chart = {};
    chart.kind = ChartKind::Line;
    chart.ys = first;
    chart.n = 1;
    chart.more = extra;
    chart.nMore = 2;
    ChartTooltipSeriesRow rows[4] = {};
    int n = ChartSeriesTooltipRows(chart, 0, rows, 4);
    utassert(n == 2);
    utassert(rows[0].row == 0 && rows[0].value == 1);
    utassert(rows[1].row == 2 && rows[1].value == 3);
}

static double gOverflowRows[4] = {};
static int gOverflowRowCount = 0;
static Str RecordOverflowRow(Arena* a, const void*, int, double value, void*) {
    if (gOverflowRowCount < 4) {
        gOverflowRows[gOverflowRowCount++] = value;
    }
    return ChartFormatValue(a, value);
}

struct OverflowLineView {
    static El* Render(OverflowLineView*, Ctx* cx) {
        static const float xs[] = {0, 1};
        static const float huge[] = {3.402823466e+38f, 3.402823466e+38f};
        static const float half[] = {0.5f, 0.5f};
        return Div(cx->a)
            ->SizeFull()
            ->Child(LineChart::New(cx, huge, 2)
                        ->Y(half)
                        ->YDomain(0, 1)
                        ->Appear(false)
                        ->TooltipValue(&RecordOverflowRow)
                        ->Id(StrL("overflow-line"))
                        ->IntoEl()
                        ->W(100)
                        ->H(50));
    }
};

// line_chart.rs: tooltip_rows_match_the_dots_when_a_position_overflows.
static void TooltipRowsMatchTheDotsWhenAPositionOverflows() {
    App* app = TestAppNew();
    component::Init(app);
    Window* win =
        TestWindowOpen(app, EntityNew<OverflowLineView>(app), 100, 50);
    TestDraw(win);
    TestSimulateMouseMove(win, {50, 10});
    TestAdvanceClock(app, 500);
    gOverflowRowCount = 0;
    TestDraw(win);
    utassert(gOverflowRowCount == 1);
    utassert(gOverflowRows[0] == 0.5);
    TestAppFree(app);
}

// bar_chart.rs: a_label_in_a_stack_is_readable_on_a_translucent_fill.
// A 10% fill is as light or dark as the background behind it, so the
// label takes the colour that background itself would.
static void ALabelInAStackIsReadableOnATranslucentFill() {
    App app = {};
    component::Init(&app);
    const ThemeMode modes[2] = {ThemeMode::Light, ThemeMode::Dark};
    for (int i = 0; i < 2; i++) {
        ThemeSet(&app, modes[i]);
        const Theme& th = ThemeNow(&app);
        Rgba fill = RgbaOpacity(th.chart1, 0.1f);
        Rgba label = ReadableColorOn(RgbaBlend(th.background, fill));
        utassert(ChartColorEq(label, ReadableColorOn(th.background)));
    }
    AppGlobalClear(&app);
}

static int gEmptyBandTips = 0;
static El* CountEmptyBandTip(Ctx* cx, const void*, void*) {
    gEmptyBandTips++;
    return Div(cx->a)->W(20)->H(20);
}

struct EmptyBandView {
    bool custom = false;
    static El* Render(EmptyBandView* self, Ctx* cx) {
        static const float missing[] = {NAN};
        BarChart* chart = BarChart::New(cx, missing, 1)
                              ->Value(missing)
                              ->Appear(false)
                              ->Id(StrL("empty-band"));
        if (self->custom) {
            chart->TooltipContent(&CountEmptyBandTip);
        }
        return Div(cx->a)->SizeFull()->Child(chart->IntoEl()->W(100)->H(100));
    }
};

// bar_chart.rs: an_empty_band_can_still_show_custom_content.
static void AnEmptyBandCanStillShowCustomContent() {
    App* app = TestAppNew();
    component::Init(app);
    Entity<EmptyBandView> view = EntityNew<EmptyBandView>(app);
    Window* win = TestWindowOpen(app, view, 100, 100);
    TestDraw(win);
    TestSimulateMouseMove(win, {50, 40});
    TestAdvanceClock(app, 500);
    gEmptyBandTips = 0;
    TestDraw(win);
    utassert(gEmptyBandTips == 0);
    EmptyBandView* self = view.Get(app);
    utassert(self);
    self->custom = true;
    TestDraw(win);
    TestSimulateMouseMove(win, {50, 40});
    TestAdvanceClock(app, 500);
    gEmptyBandTips = 0;
    TestDraw(win);
    utassert(gEmptyBandTips > 0);
    TestAppFree(app);
}

// pie_chart.rs labels_keep_their_gap_when_the_cluster_starts_above_the_top.
static void PieLabelsKeepTheirGapWhenTheClusterStartsAboveTheTop() {
    const float top = -45;
    const float bottom = 45;
    Arena* arena = ArenaNew();
    ArenaVec<PieLabelLayout> labels;
    labels.Append(arena, {});
    labels.Append(arena, {});
    labels[0].y = -50;
    labels[1].y = -44;
    PieSpreadLabels(labels, top, bottom);
    utassertnear(labels[0].y, top);
    utassert(labels[1].y - labels[0].y >= 12);
    utassert(labels[1].y <= bottom);
    ArenaDelete(arena);
}

// shape.rs step_after_vertices_reach_the_last_point.
static void StepAfterVerticesReachTheLastPoint() {
    Vec<Point> out;
    gpui::plot::StepAfterVertices(nullptr, 0, &out);
    utassert(len(out) == 0);
    Point one[] = {{0, 0}};
    gpui::plot::StepAfterVertices(one, 1, &out);
    utassert(len(out) == 1 && out[0].x == 0 && out[0].y == 0);
    Point two[] = {{0, 0}, {10, 5}};
    gpui::plot::StepAfterVertices(two, 2, &out);
    utassert(len(out) == 3);
    utassert(out[0].x == 0 && out[0].y == 0);
    utassert(out[1].x == 10 && out[1].y == 0);
    utassert(out[2].x == 10 && out[2].y == 5);
    Point three[] = {{0, 0}, {10, 5}, {20, 1}};
    gpui::plot::StepAfterVertices(three, 3, &out);
    utassert(len(out) == 5);
    utassert(out[3].x == 20 && out[3].y == 5);
    utassert(out[4].x == 20 && out[4].y == 1);
    VecReset(out);
}

struct AreaSpanDatum {
    float x;
    bool hasY;
    float y;
};

static bool AreaSpanX(const void* item, int, void*, float* out) {
    *out = ((const AreaSpanDatum*)item)->x;
    return true;
}

static bool AreaSpanY(const void* item, int, void*, float* out) {
    const auto* datum = (const AreaSpanDatum*)item;
    if (!datum->hasY) {
        return false;
    }
    *out = datum->y;
    return true;
}

static bool AreaSpanNoX(const void*, int, void*, float*) {
    return false;
}

// plot/shape/area.rs baseline_span_follows_the_drawn_points.
static void BaselineSpanFollowsTheDrawnPoints() {
    AreaSpanDatum data[] = {
        {0, false, 0},
        {10, true, 50},
        {20, true, 30},
        {30, false, 0},
    };
    gpui::plot::Area area = gpui::plot::Area::New();
    area.Data(data, 4, (int)sizeof(AreaSpanDatum))->X(AreaSpanX)->Y1(AreaSpanY);
    float first = 0;
    float last = 0;
    utassert(gpui::plot::AreaDrawnSpan(area, &first, &last));
    utassert(fabsf(first - 10.f) < 0.01f && fabsf(last - 20.f) < 0.01f);
    area.X(AreaSpanNoX);
    utassert(!gpui::plot::AreaDrawnSpan(area, &first, &last));
}

// chart/mod.rs a_tick_at_zero_never_reads_minus_zero.
static void ATickAtZeroNeverReadsMinusZero() {
    Arena* a = ArenaNew();
    const struct {
        double value;
        const char* text;
    } cases[] = {{-1e-7, "0"}, {-0.04, "0.0"}, {-0.0, "0"},
                 {0, "0"},     {-2, "-2"},     {-0.5, "-0.5"}};
    for (const auto& c : cases) {
        utassert(StrEq(ChartFormatTick(a, c.value), Str(c.text)));
    }
    ArenaDelete(a);
}

// scatter_chart.rs: a 100x100 plot, above the x-axis labels.
static const float kScatterPlot = 100.f;

static bool ScatterNear(float a, float b) {
    return fabsf(a - b) < 0.05f;
}

static ChartSeries ScatterOf(const float* xs, const float* ys, int n) {
    ChartSeries c;
    c.kind = ChartKind::Scatter;
    c.xs = xs;
    c.ys = ys;
    c.n = n;
    c.yTickCount = 5;
    c.gridColumns = 4;
    return c;
}

static int ScatterDrawn(const ChartSeries& c, float plotLeft, float width,
                        float* outX, float* outY, int cap) {
    int n = 0;
    int seriesN = 1 + c.nMore;
    for (int i = 0; i < c.n; i++) {
        for (int s = 0; s < seriesN; s++) {
            float x = 0;
            float y = 0;
            if (!ChartScatterPlace(c, i, s, width, kScatterPlot, plotLeft, &x,
                                   &y)) {
                continue;
            }
            if (n < cap) {
                outX[n] = x;
                outY[n] = y;
            }
            n++;
        }
    }
    return n;
}

static Str ScatterMsTick(Arena* a, double value, void*) {
    return StrDup(a, fmt("%gms", value));
}

static Str ScatterPctTick(Arena* a, double value, void*) {
    return StrDup(a, fmt("%g%%", value));
}

static Str ScatterHashTitle(Arena* a, const void* d, void*) {
    return StrDup(a, fmt("#%g", (double)*(const float*)d));
}

static Str ScatterRowValue(Arena* a, const void*, int row, double value,
                           void*) {
    return StrDup(a, fmt("%d: %g", row, value));
}

// scatter_chart.rs test_scatter_chart_builder.
static void TestScatterChartBuilder() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    float xs[1] = {1};
    float ys[1] = {2};
    float twice[1] = {4};
    Rgba red = Rgb(255, 0, 0);
    ScatterChart* chart = ScatterChart::New(&cx, xs, ys, 1)
                              ->Fill(red)
                              ->Name(StrL("Desktop"))
                              ->Y(twice)
                              ->Name(StrL("Mobile"))
                              ->YAxis(true)
                              ->XDomain(0, 10)
                              ->YDomain(-5, 5)
                              ->XTickFormat(&ScatterMsTick)
                              ->YTickFormat(&ScatterPctTick)
                              ->TooltipTitle(&ScatterHashTitle)
                              ->TooltipValue(&ScatterRowValue)
                              ->AccessibilityLabel(StrL("Latency by load"))
                              ->Interactive(false)
                              ->Id(StrL("scatter"));
    utassert(StrEq(chart->tooltipName, StrL("Desktop")));
    utassert(ChartColorEq(chart->fill, red));
    utassert(len(chart->more) == 1);
    utassert(StrEq(chart->more[0].name, StrL("Mobile")));
    utassert(chart->yAxis);
    utassert(chart->hasXDomain && chart->xDomainMin == 0 &&
             chart->xDomainMax == 10);
    utassert(chart->hasYDomain && chart->yDomainMin == -5 &&
             chart->yDomainMax == 5);
    utassert(StrEq(chart->xTickFormat(a, 1, nullptr), StrL("1ms")));
    utassert(StrEq(chart->yTickFormat(a, 1, nullptr), StrL("1%")));
    utassert(!chart->interactive);
    El* root = chart->IntoEl();
    const ChartSeries* series = ChartOf(root);
    utassert(series && series->kind == ChartKind::Scatter);
    utassert(series->pinnedXDomain && series->xDomainMin == 0 &&
             series->xDomainMax == 10);
    utassert(series->pinnedDomain && series->domainMin == -5 &&
             series->domainMax == 5);
    utassert(series->yAxis && series->yTickCount == 5 &&
             series->gridColumns == 4);
    utassert(series->nMore == 1 && StrEq(series->more[0].name, StrL("Mobile")));
    utassert(StrEq(series->name, StrL("Desktop")));
    utassert(!series->tooltip);
    utassert(series->id == IdFoldName(cx.path, StrL("scatter")));
    utassert(root->accessibility.role == AccessibilityRole::Image);
    utassert(StrEq(root->accessibility.label, StrL("Latency by load")));
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// scatter_chart.rs both_axes_fit_the_points_from_zero_to_a_round_number.
static void BothAxesFitThePointsFromZeroToARoundNumber() {
    float xs[2] = {87, 50};
    float ys[2] = {1500, 500};
    ChartSeries c = ScatterOf(xs, ys, 2);
    float px[2];
    float py[2];
    utassert(ScatterDrawn(c, 0, kScatterPlot, px, py, 2) == 2);
    utassert(ScatterNear(px[0], 87) && ScatterNear(py[0], 25));
    utassert(ScatterNear(px[1], 50) && ScatterNear(py[1], 75));

    float xLo = 0;
    float xHi = 0;
    float yLo = 0;
    float yHi = 0;
    ChartScatterDomain(c, &xLo, &xHi, &yLo, &yHi);
    ChartValueExtent x = {xLo, xHi, 0, kScatterPlot};
    ChartValueExtent y = {yLo, yHi, kScatterPlot, 0};
    utassert(ScatterNear((float)x.ValueAt(0), 0) &&
             ScatterNear((float)x.ValueAt(25), 25) &&
             ScatterNear((float)x.ValueAt(100), 100));
    utassert(ScatterNear((float)y.ValueAt(0), 2000) &&
             ScatterNear((float)y.ValueAt(25), 1500) &&
             ScatterNear((float)y.ValueAt(100), 0));
    Arena* a = ArenaNew();
    const char* texts[] = {"0", "25", "50", "75", "100"};
    for (int i = 0; i < 5; i++) {
        float tick = kScatterPlot * (float)i / 4.f;
        utassert(StrEq(ChartFormatTick(a, x.ValueAt(tick)), Str(texts[i])));
    }
    ArenaDelete(a);
}

// scatter_chart.rs values_on_both_sides_of_zero_keep_their_side.
static void ValuesOnBothSidesOfZeroKeepTheirSide() {
    float xs[2] = {-20, 20};
    float ys[2] = {-1, 1};
    ChartSeries c = ScatterOf(xs, ys, 2);
    float px[2];
    float py[2];
    utassert(ScatterDrawn(c, 0, kScatterPlot, px, py, 2) == 2);
    utassert(ScatterNear(px[0], 0) && ScatterNear(py[0], 100));
    utassert(ScatterNear(px[1], 100) && ScatterNear(py[1], 0));
}

// scatter_chart.rs a_pinned_axis_leaves_out_the_points_outside_it.
static void APinnedAxisLeavesOutThePointsOutsideIt() {
    float xs[4] = {149, 150, 175, 200};
    float ys[4] = {9000, 0, 1, 4};
    ChartSeries c = ScatterOf(xs, ys, 4);
    c.pinnedXDomain = true;
    c.xDomainMin = 150;
    c.xDomainMax = 200;
    float px[4];
    float py[4];
    utassert(ScatterDrawn(c, 0, kScatterPlot, px, py, 4) == 3);
    utassert(ScatterNear(px[0], 0) && ScatterNear(py[0], 100));
    utassert(ScatterNear(px[1], 50) && ScatterNear(py[1], 75));
    utassert(ScatterNear(px[2], 100) && ScatterNear(py[2], 0));

    c.pinnedDomain = true;
    c.domainMin = 0;
    c.domainMax = 2;
    utassert(ScatterDrawn(c, 0, kScatterPlot, px, py, 4) == 2);
    utassert(ScatterNear(px[0], 0) && ScatterNear(py[0], 100));
    utassert(ScatterNear(px[1], 50) && ScatterNear(py[1], 50));

    c.xDomainMin = 175;
    c.xDomainMax = 175;
    utassert(ScatterDrawn(c, 0, kScatterPlot, px, py, 4) == 0);
}

// scatter_chart.rs the_x_scale_starts_past_the_y_axis_gutter.
static void TheXScaleStartsPastTheYAxisGutter() {
    float xs[2] = {0, 100};
    float ys[2] = {0, 100};
    ChartSeries c = ScatterOf(xs, ys, 2);
    c.yAxis = true;
    float px[2];
    float py[2];
    utassert(ScatterDrawn(c, 40, 60, px, py, 2) == 2);
    utassert(ScatterNear(px[0], 40) && ScatterNear(py[0], 100));
    utassert(ScatterNear(px[1], 100) && ScatterNear(py[1], 0));
}

// scatter_chart.rs one_point_is_drawn_wherever_it_is.
static void OnePointIsDrawnWhereverItIs() {
    float x4[1] = {4};
    float y8[1] = {8};
    float z[1] = {0};
    float nx[1] = {-4};
    float ny[1] = {-8};
    float px[1];
    float py[1];
    utassert(ScatterDrawn(ScatterOf(x4, y8, 1), 0, kScatterPlot, px, py, 1) ==
             1);
    utassert(ScatterNear(px[0], 100) && ScatterNear(py[0], 0));
    utassert(ScatterDrawn(ScatterOf(z, z, 1), 0, kScatterPlot, px, py, 1) == 1);
    utassert(ScatterNear(px[0], 0) && ScatterNear(py[0], 100));
    utassert(ScatterDrawn(ScatterOf(z, y8, 1), 0, kScatterPlot, px, py, 1) ==
             1);
    utassert(ScatterNear(px[0], 0) && ScatterNear(py[0], 0));
    utassert(ScatterDrawn(ScatterOf(nx, ny, 1), 0, kScatterPlot, px, py, 1) ==
             1);
    utassert(ScatterNear(px[0], 0) && ScatterNear(py[0], 100));
}

// scatter_chart.rs values_that_are_not_finite_are_left_out.
static void ScatterValuesThatAreNotFiniteAreLeftOut() {
    float xs[6] = {NAN, 50, 9000, INFINITY, 100, 9000};
    float ys[6] = {9000, 50, NAN, 9000, 100, -INFINITY};
    ChartSeries c = ScatterOf(xs, ys, 6);
    float px[2];
    float py[2];
    utassert(ScatterDrawn(c, 0, kScatterPlot, px, py, 2) == 2);
    utassert(ScatterNear(px[0], 50) && ScatterNear(py[0], 50));
    utassert(ScatterNear(px[1], 100) && ScatterNear(py[1], 0));
}

// scatter_chart.rs hover_finds_the_nearest_point_within_reach.
static void HoverFindsTheNearestPointWithinReach() {
    float xs[4] = {50, 50, 56.25f, 100};
    float ys[4] = {0, 100, 100, 50};
    ChartSeries c = ScatterOf(xs, ys, 4);
    int index = -1;
    utassert(ChartScatterHover(c, 50, 96, kScatterPlot, kScatterPlot, 0, &index,
                               nullptr, nullptr) &&
             index == 0);
    utassert(ChartScatterHover(c, 51, 2, kScatterPlot, kScatterPlot, 0, &index,
                               nullptr, nullptr) &&
             index == 1);
    utassert(ChartScatterHover(c, 55, 2, kScatterPlot, kScatterPlot, 0, &index,
                               nullptr, nullptr) &&
             index == 2);
    utassert(ChartScatterHover(c, 90, 50, kScatterPlot, kScatterPlot, 0, &index,
                               nullptr, nullptr) &&
             index == 3);
    utassert(!ChartScatterHover(c, 89, 50, kScatterPlot, kScatterPlot, 0,
                                &index, nullptr, nullptr));
    utassert(!ChartScatterHover(c, 50, 50, kScatterPlot, kScatterPlot, 0,
                                &index, nullptr, nullptr));
}

// scatter_chart.rs hover_takes_the_point_on_top.
static void HoverTakesThePointOnTop() {
    float xs[3] = {50, 50, 100};
    float ys[3] = {50, 50, 100};
    ChartSeries c = ScatterOf(xs, ys, 3);
    int index = -1;
    utassert(ChartScatterHover(c, 50, 50, kScatterPlot, kScatterPlot, 0, &index,
                               nullptr, nullptr) &&
             index == 1);
}

// scatter_chart.rs a_missing_point_keeps_the_next_series_index.
static void AMissingPointKeepsTheNextSeriesIndex() {
    float xs[2] = {50, 100};
    float ys[2] = {NAN, 100};
    float moreY[2] = {50, 100};
    ChartSeriesExtra extra;
    extra.ys = moreY;
    ChartSeries c = ScatterOf(xs, ys, 2);
    c.more = &extra;
    c.nMore = 1;
    float x = 0;
    float y = 0;
    utassert(
        !ChartScatterPlace(c, 0, 0, kScatterPlot, kScatterPlot, 0, &x, &y));
    utassert(ChartScatterPlace(c, 0, 1, kScatterPlot, kScatterPlot, 0, &x, &y));
    int index = -1;
    utassert(ChartScatterHover(c, 50, 50, kScatterPlot, kScatterPlot, 0, &index,
                               nullptr, nullptr) &&
             index == 0);
    int dots = 0;
    for (int s = 0; s < 2; s++) {
        if (ChartScatterPlace(c, 0, s, kScatterPlot, kScatterPlot, 0, &x, &y)) {
            dots++;
        }
    }
    utassert(dots == 1);
}

// scatter_chart.rs series_take_the_theme_colors_in_turn.
static void SeriesTakeTheThemeColorsInTurn() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = {};
    cx.a = a;
    cx.app = &app;
    float ys[1] = {1};
    ScatterChart* chart = ScatterChart::New(&cx, ys, ys, 0);
    for (int i = 0; i < 5; i++) {
        chart->Y(ys);
    }
    El* root = chart->IntoEl();
    const ChartSeries* series = ChartOf(root);
    const Theme& th = ThemeNow(&app);
    Rgba colors[6];
    colors[0] = series->stroke;
    for (int i = 0; i < series->nMore; i++) {
        colors[i + 1] = series->more[i].stroke;
    }
    utassert(ChartColorEq(colors[0], th.chart2));
    utassert(ChartColorEq(colors[5], colors[0]));
    bool distinct = true;
    for (int i = 0; i < 5; i++) {
        for (int j = 0; j < i; j++) {
            if (ChartColorEq(colors[i], colors[j])) {
                distinct = false;
            }
        }
    }
    utassert(distinct);
    Rgba red = Rgb(255, 0, 0);
    chart->Fill(red);
    root = chart->IntoEl();
    series = ChartOf(root);
    utassert(ChartColorEq(series->more[4].stroke, red));
    utassert(ChartColorEq(series->more[3].stroke, colors[4]));
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// scatter_chart.rs dots_are_painted_on_their_points: each point is one 8px
// dot centered on where the scales put it. The paint path is DrawScatterChart;
// the places are the seam.
static void DotsArePaintedOnTheirPoints() {
    float xs[4] = {0, 50, NAN, 100};
    float ys[4] = {0, 100, 1, 50};
    ChartSeries c = ScatterOf(xs, ys, 4);
    float px[3];
    float py[3];
    utassert(ScatterDrawn(c, 0, kScatterPlot, px, py, 3) == 3);
    utassert(ScatterNear(px[0], 0) && ScatterNear(py[0], 100));
    utassert(ScatterNear(px[1], 50) && ScatterNear(py[1], 0));
    utassert(ScatterNear(px[2], 100) && ScatterNear(py[2], 50));
    utassertnear(kChartHoverDotSize, 8);
}

// scatter_chart.rs a_chart_without_points_paints_no_dots.
static void AChartWithoutPointsPaintsNoDots() {
    ChartSeries empty = ScatterOf(nullptr, nullptr, 0);
    empty.yAxis = true;
    float px[1];
    float py[1];
    utassert(ScatterDrawn(empty, 0, kScatterPlot, px, py, 1) == 0);
    int index = -1;
    utassert(!ChartScatterHover(empty, 50, 50, kScatterPlot, kScatterPlot, 0,
                                &index, nullptr, nullptr));
    float xLo = 0;
    float xHi = 0;
    ChartScatterDomain(empty, &xLo, &xHi, nullptr, nullptr);
    utassert(xHi > xLo);
}

void TestChart() {
    TestSuite("chart labels");
    ATickAtZeroNeverReadsMinusZero();
    BaselineSpanFollowsTheDrawnPoints();
    StepAfterVerticesReachTheLastPoint();
    RadarLabelsRetainTextAndElements();
    PlainRadarLabelsProjectToTheTaggedValue();
    SankeyLabelsCarryIndependentStylesAndDoNotCap();
    PlotPathCachesFollowShapeKeysAndSlots();
    UnchangedPlotLabelsKeepTheScene();
    UnchangedSankeyLabelsKeepTheScene();
    SankeyLinksFollowTheChartOrigin();
    PieSliceRadiusFallsBackToTheRing();
    PieInnerRadiusRatioFollowsTheRing();
    PieInnerRadiusLastSettingApplies();
    PieLabelsKeepTheirGapWhenTheClusterStartsAboveTheTop();
    AChartsIdDefaultsToItsConstructionSite();
    AChartTurnedOffKeepsItsIdButNotItsHitbox();
    AnAppearKeyReplaysTheAppear();
    PointCountFillsTheLeadingPart();
    YDomainReplacesTheFitFromZero();
    ASeriesOfZerosLiesOnTheBaseline();
    OnlyTheLastPointRightAlignsItsLabel();
    ValueTickPositionsCountTicks();
    MinLengthExtendsAwayFromZero();
    TheDefaultTicksKeepTheGridInPlace();
    ALabelCountSpreadsLabelsFromTheFirstItemToTheLast();
    AZeroTickMarginLabelsEveryItem();
    ATickReadsTheValueAtItsHeight();
    ValueTickLabelsWalkTheDomainFromTheFarEnd();
    AHorizontalValueAxisKeepsItsTickLabelsInside();
    NiceExtentRoundsTheAxis();
    ABandCountKeepsEachBarInItsBand();
    AValueColorColorsOnlyTheRowAddedLast();
    APlainRowHasNoSwatchAndTakesAValueColor();
    TooltipTextFallsBackToTheChartOwn();
    TooltipClosuresReceiveTheDatum();
    AChartGivenDoublesWritesThemOutAsDoubles();
    AHoveredSeriesChartBuildsItsTooltipFromTheDatum();
    TooltipFillWritesEachRowWithTheValueColor();
    TheTooltipSwatchFollowsTheBarColor();
    TheBarsOfAGroupShareItsBand();
    StackedBarsStartWhereTheLastOneEnds();
    AGroupWithNegativeValuesKeepsItsBandLabelsApart();
    AStackLiesAlongAHorizontalValueAxis();
    StackLabelsMustFitInBothDimensions();
    SettingsBelongToTheSeriesBeforeThem();
    ALoneSeriesKeepsADatumWithoutAFiniteValue();
    NegativeHorizontalLabelsStayInsideTheChart();
    ALabelInAStackIsReadableOnATranslucentFill();
    AnEmptyBandCanStillShowCustomContent();
    PrepaintRefreshesTheYScaleEvenAtTheSameHeight();
    PositionsKeepDuplicateLabelsSeparateWithoutReadingThem();
    EverySeriesFitsTheScales();
    LineSettingsBelongToTheSeriesBeforeThem();
    ASeriesWithoutAValueHasNoPoint();
    TooltipRowsMatchTheDotsWhenAPositionOverflows();
    TooltipFillRendersTheCallerContentWithoutBuildingRows();
    ACanvasPaintsBeforeItsCustomPaintAndItsChildren();
    AHoveredSeriesChartPaintsItsTooltip();
    CandlestickLayerStaysAboveGridAndBelowTooltipUnderReveal();
    CandlestickHoverBandFollowsTheCurrentPlot();
    AnIncompleteQuoteIsSkipped();
    YDomainPinsThePriceScaleAndExtent();
    OutsideYAxisAutoFitsQuotesAndLinesAndReservesGutter();
    InsideYAxisLeavesNoGutterAndClampsTickCount();
    PinnedYDomainClipsCandlesToPlotAreaWithoutBleedingPastXAxis();
    DegenerateYDomainAndNarrowBoundsSkipLabelsTooltipAndGrid();
    ThePriceScaleIncludesEveryLineAndIgnoresMissingSamples();
    AMissingLineKeepsTheNextTooltipIndex();
    ALineStartsAtTheFirstPriceAndBreaksAtGaps();
    ValuesThatAreNotFiniteAreLeftOut();
    APieKeepsFiniteSlicesAndTheirIndices();
    RadarChartHoveredIndex();
    RadarChartBuilder();
    RadialBarChartBuilder();
    BarsFillTheRadiiFromTheInsideOut();
    RadiiDefaultToTheHeightAndNeverCross();
    ASweepIsAtMostOneTurnClockwise();
    ABarFillsItsShareOfTheMaximum();
    TheCursorFindsABarAlongItsWholeTrack();
    BarsFadeByTheirDistanceFromTheHoveredOne();
    DegenerateRadialBarsPaintWithoutPanicking();
    ALabelledChartIsAnImageNamedByItsLabel();
    TestSuite("scatter chart");
    TestScatterChartBuilder();
    BothAxesFitThePointsFromZeroToARoundNumber();
    ValuesOnBothSidesOfZeroKeepTheirSide();
    APinnedAxisLeavesOutThePointsOutsideIt();
    TheXScaleStartsPastTheYAxisGutter();
    OnePointIsDrawnWhereverItIs();
    ScatterValuesThatAreNotFiniteAreLeftOut();
    HoverFindsTheNearestPointWithinReach();
    HoverTakesThePointOnTop();
    AMissingPointKeepsTheNextSeriesIndex();
    SeriesTakeTheThemeColorsInTurn();
    DotsArePaintedOnTheirPoints();
    AChartWithoutPointsPaintsNoDots();
}
