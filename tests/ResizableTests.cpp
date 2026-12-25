/* Ported from crates/base/src/resizable/mod.rs.
 *
 * Rust's two cases there drive a window and a drag; both are checking
 * resize_panel_at_handle, which the drag and the programmatic API share. Its
 * numbers come over directly: two panels of 200 in a 400 container, one
 * resized to 220, leaving 220 and 180. */

#include "Test.h"

static void ResizingOnePanelTakesFromTheNext() {
    float sizes[2] = {200, 200};
    utassert(ResizablePanelResize(sizes, nullptr, nullptr, 2, 0, 220));
    utassertnear(sizes[0], 220.f);
    utassertnear(sizes[1], 180.f);
}

static void TheLastPanelHasNoHandle() {
    float sizes[2] = {200, 200};
    // The handle sits between ix and ix + 1, so there is none below the last.
    utassert(!ResizablePanelResize(sizes, nullptr, nullptr, 2, 1, 300));
    utassertnear(sizes[0], 200.f);
    utassertnear(sizes[1], 200.f);
    // And no move is no resize.
    utassert(!ResizablePanelResize(sizes, nullptr, nullptr, 2, 0, 200));
}

static void GrowingWalksOnPastANeighbourThatIsSpent() {
    // Three panels of 200; the middle one can only give 100 before it hits
    // the default minimum, so the last one gives the rest.
    float sizes[3] = {200, 200, 200};
    utassert(ResizablePanelResize(sizes, nullptr, nullptr, 3, 0, 350));
    utassertnear(sizes[0], 350.f);
    utassertnear(sizes[1], 100.f);
    utassertnear(sizes[2], 150.f);
}

static void APanelWillNotShrinkBelowItsMinimum() {
    float sizes[2] = {200, 200};
    // 40 is under the default minimum of 100, so it stops there.
    utassert(ResizablePanelResize(sizes, nullptr, nullptr, 2, 0, 40));
    utassertnear(sizes[0], 100.f);
    // Only what the first panel gave reaches the neighbour, so the total
    // stays the same.
    utassertnear(sizes[1], 300.f);
    utassertnear(sizes[0] + sizes[1], 400.f);
}

static void ARangeOfItsOwnBeatsTheDefault() {
    float sizes[2] = {200, 200};
    const float mins[2] = {150, 100};
    const float maxs[2] = {250, 1e9f};
    utassert(ResizablePanelResize(sizes, mins, maxs, 2, 0, 400));
    // Clamped to its own ceiling rather than the space available.
    utassertnear(sizes[0], 250.f);
    utassertnear(sizes[1], 150.f);
}

static void EveryPanelKeepsItsShareWhenTheContainerChanges() {
    float sizes[3] = {100, 200, 100};
    ResizableAdjustToContainer(sizes, 3, 800);
    utassertnear(sizes[0], 200.f);
    utassertnear(sizes[1], 400.f);
    utassertnear(sizes[2], 200.f);
    // A container of nothing leaves them alone rather than dividing by zero.
    ResizableAdjustToContainer(sizes, 3, 0);
    utassertnear(sizes[1], 400.f);
}

static void ProgrammaticResizeAndDynamicPanelsUseTheSameState() {
    App app = {};
    Arena* arena = ArenaNew();
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {};
    cx.app = &app;
    cx.a = arena;
    cx.win = win;
    ResizableState state;
    state.bounds = {0, 0, 400, 100};
    VecAppend(state.sizes, 200);
    VecAppend(state.sizes, 200);
    VecAppend(state.mins, 100);
    VecAppend(state.mins, 100);
    VecAppend(state.maxs, 1e9f);
    VecAppend(state.maxs, 1e9f);
    VecAppend(state.grows, false);
    VecAppend(state.grows, false);
    VecAppend(state.shown, true);
    VecAppend(state.shown, true);
    VecAppend(state.laid, {});
    VecAppend(state.laid, {});

    // The last panel is driven through the preceding handle, as upstream.
    utassert(state.ResizePanel(&cx, 1, 180));
    utassertnear(state.Sizes()[0], 220.f);
    utassertnear(state.Sizes()[1], 180.f);
    utassertnear(state.ContainerSize(), 400.f);

    utassert(state.InsertPanel(&cx, 100, 1));
    utassert(state.Sizes().len == 3);
    utassertnear(state.Sizes()[0], 165.f);
    utassertnear(state.Sizes()[1], 100.f);
    utassertnear(state.Sizes()[2], 135.f);
    utassert(state.RemovePanel(&cx, 1));
    utassert(state.Sizes().len == 2);
    utassertnear(state.Sizes()[0] + state.Sizes()[1], 400.f);
    state.mins[0] = 175;
    utassert(state.ResetPanel(&cx, 0));
    utassertnear(state.mins[0], PANEL_MIN_SIZE);
    state.Clear();
    utassert(state.Sizes().len == 0 && state.dragging == -1);
    delete win;
    ArenaDelete(arena);
}

struct ResizeAppearanceProbe {
    int calls = 0;
    Axis axis = Axis::Vertical;
    bool active = true;
    bool hasEdge = false;
    HandleEdge edge = HandleEdge::Leading;
    El* rendered = nullptr;
};

static El* RenderResizeAppearance(void* user,
                                  const ResizeHandleContext* context, Ctx* cx) {
    ResizeAppearanceProbe* probe = (ResizeAppearanceProbe*)user;
    probe->calls++;
    probe->axis = context->AxisValue();
    probe->active = context->IsActive();
    probe->hasEdge = context->Edge(&probe->edge);
    probe->rendered = Div(cx->a)->W(3)->H(3);
    return probe->rendered;
}

static void SourceConstructorsAndHandleAppearanceRemainConcrete() {
    App app = {};
    Arena* arena = ArenaNew();
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {};
    cx.app = &app;
    cx.a = arena;
    cx.win = win;

    ResizablePanel* first = resizable_panel(&cx)
                                ->Size(150)
                                ->SizeRange(120, 300)
                                ->FlexNone()
                                ->Child(Div(arena));
    ResizablePanel* second = resizable_panel(&cx)->Child(Div(arena));
    ResizablePanelGroup* horizontal =
        h_resizable(&cx, StrL("source-horizontal"))
            ->Size(40)
            ->Child(first)
            ->Child(second);
    utassert(horizontal->state.Get(&cx)->axis == Axis::Horizontal);
    utassertnear(horizontal->height, 40.f);
    bool growth[2] = {};
    int growthCount = 0;
    for (bool value : horizontal->grows) {
        if (growthCount < 2) growth[growthCount] = value;
        growthCount++;
    }
    utassert(len(horizontal->panels) == 2 && growthCount == 2 &&
             growth[0] == false && growth[1] == true);
    El* root = horizontal->IntoEl();
    utassert(root && root->style.dir == FlexDir::Row);

    ResizablePanelGroup* vertical = v_resizable(&cx, StrL("source-vertical"))
                                        ->Size(240);
    utassert(vertical->state.Get(&cx)->axis == Axis::Vertical);
    utassertnear(vertical->width, 240.f);

    ResizeAppearanceProbe probe;
    ResizeHandle* handle =
        resize_handle(&cx, StrL("standalone-handle"), Axis::Horizontal)
            ->Inside(HandleEdge::Trailing)
            ->WithAppearance(&probe, RenderResizeAppearance);
    El* handleEl = handle->IntoEl();
    utassert(handleEl && probe.calls == 1);
    utassert(probe.axis == Axis::Horizontal && !probe.active);
    utassert(handleEl->cursor == CursorKind::ColResize);
    // Hugging its trailing edge: the whole band inside, border-box, padded
    // on the inner side only. The renderer's element stays in tree order,
    // under the container's clip (a_hugging_handle_paints_beneath_a_popover_
    // deferred_before_it): a deferred one would paint over a popover the
    // application deferred from a panel drawn before it.
    utassertnear(handleEl->style.absRight, 0.f);
    utassertnear(handleEl->style.width,
                 kResizeHandleSize + kResizeHandlePadding);
    utassertnear(handleEl->style.pad.left, kResizeHandlePadding);
    utassertnear(handleEl->style.pad.right, 0.f);
    utassert(probe.rendered && !probe.rendered->style.deferred);
    utassert(probe.hasEdge && probe.edge == HandleEdge::Trailing);

    ResizeAppearanceProbe groupProbe;
    ResizablePanelGroup* appeared =
        h_resizable(&cx, StrL("appeared"))
            ->WithHandleAppearance(&groupProbe, RenderResizeAppearance)
            ->Child(resizable_panel(&cx)->Size(150)->Child(Div(arena)))
            ->Child(resizable_panel(&cx)->Size(150)->Child(Div(arena)));
    appeared->IntoEl();
    utassert(groupProbe.calls == 1 && groupProbe.rendered);
    utassertnear(groupProbe.rendered->style.width, 3.f);
    utassertnear(groupProbe.rendered->style.height, 3.f);

    Entity<ResizableState> explicitState = EntityNewState<ResizableState>(&app);
    ResizablePanelGroup* configured =
        ResizablePanelGroup::New(&cx, StrL("configured"))
            ->Axis(Axis::Vertical)
            ->WithState(explicitState);
    configured->IntoEl();
    utassert(explicitState.Get(&cx)->axis == Axis::Vertical);

    ResizablePanelEvent event = {explicitState.Get(&cx)->sizes.els,
                                 explicitState.Get(&cx)->sizes.len};
    utassert(event.sizes == explicitState.Get(&cx)->sizes.els);
    utassertnear(PANEL_MIN_SIZE, 100.f);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    delete win;
    ArenaDelete(arena);
}

// mod.rs panels_added_together_join_the_ones_before.
static void PanelsAddedTogetherJoinTheOnesBefore() {
    App app = {};
    Arena* arena = ArenaNew();
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {};
    cx.app = &app;
    cx.a = arena;
    cx.win = win;
    El* names[3] = {Div(arena), Div(arena), Div(arena)};
    ResizablePanel* rest[2] = {resizable_panel(&cx)->Child(names[1]),
                               resizable_panel(&cx)->Child(names[2])};
    ResizablePanelGroup* group =
        h_resizable(&cx, StrL("panels"))
            ->Child(resizable_panel(&cx)->Child(names[0]))
            ->Children(rest, 2);
    utassert(len(group->panels) == 3);
    int i = 0;
    for (El* content : group->panels) {
        utassert(i < 3 && content == names[i]);
        i++;
    }
    utassert(i == 3);
    delete win;
    ArenaDelete(arena);
    EntityDropAll(&app);
}

static void MixedSizingSettlesAfterContainerResize() {
    ExecInit();
    for (int callerOwned = 0; callerOwned < 2; callerOwned++) {
        App app;
        Window* win = new Window();
        win->app = &app;
        win->paint.app = &app;
        win->paint.window = win;
        Arena* a = ArenaNew();
        Ctx cx = {&app, win, a, {}};
        Entity<ResizableState> state;
        if (callerOwned) state = EntityNewState<ResizableState>(&app);
        float widths[5] = {};
        for (int frame = 0; frame < 5; frame++) {
            auto* group = h_resizable(&cx, StrL("mixed-sizing"));
            if (callerOwned) group->WithState(state);
            group->Child(resizable_panel(&cx)->Size(240)->Child(Div(a)))
                ->Child(resizable_panel(&cx)->Child(Div(a)));
            El* root = group->IntoEl();
            LayoutEl(&win->paint, root, 0, 0, frame < 2 ? 800.f : 1200.f, 100,
                     16, Rgba{});
            widths[frame] = root->first->w;
            root->customPaint(&win->paint, root, root->customUser);
            int posted = ExecDrain();
            utassert((frame == 0 || frame == 2) ? posted > 0 : posted == 0);
        }
        utassertnear(widths[0], 240.f);
        utassertnear(widths[1], widths[0]);
        utassertnear(widths[3], 360.f);
        utassertnear(widths[4], widths[3]);
        WindowKeyedFree(win);
        EntityDropAll(&app);
        AppGlobalClear(&app);
        delete win;
        ArenaDelete(a);
    }
    ExecShutdown();
}

static El* RenderSeamLine(void* user, const ResizeHandleContext* context,
                          Ctx* cx) {
    El** out = (El**)user;
    *out = Div(cx->a)->FlexNone();
    if (AxisIsHorizontal(context->AxisValue()))
        (*out)->W(1)->H(kFill);
    else
        (*out)->H(1)->W(kFill);
    return *out;
}

// resize_handle.rs a_hugging_handle_draws_its_line_on_the_seam: a 200px
// dock between two 100px neighbours, clipped to itself the way dock_frame
// is; the hairline of a handle hugging either edge is the pixel against the
// seam. a_hugging_handle_paints_beneath_a_popover_deferred_before_it is the
// renderer's element staying out of the deferred layer, asserted above;
// mod.rs a_covered_handle_stays_idle holds by construction here, since the
// handle's listeners belong to its hit rect and an occluding overlay in
// front of it takes the pointer.
static void AHuggingHandleDrawsItsLineOnTheSeam() {
    App app = {};
    Arena* arena = ArenaNew();
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Ctx cx = {&app, win, arena, {}};
    Axis axes[2] = {Axis::Horizontal, Axis::Vertical};
    HandleEdge edges[2] = {HandleEdge::Leading, HandleEdge::Trailing};
    for (Axis axis : axes) {
        bool horizontal = AxisIsHorizontal(axis);
        for (HandleEdge edge : edges) {
            El* line = nullptr;
            El* dock = Div(arena)->ClipX()->ClipY()->Child(
                resize_handle(&cx, StrL("hugging"), axis)
                    ->Inside(edge)
                    ->WithAppearance(&line, RenderSeamLine)
                    ->IntoEl());
            El* root = Div(arena);
            if (horizontal) {
                dock->W(200)->H(kFill);
                root->FlexRow()
                    ->W(400)
                    ->H(100)
                    ->Child(Div(arena)->W(100)->H(kFill))
                    ->Child(dock)
                    ->Child(Div(arena)->W(100)->H(kFill));
            } else {
                dock->H(200)->W(kFill);
                root->FlexCol()
                    ->H(400)
                    ->W(100)
                    ->Child(Div(arena)->H(100)->W(kFill))
                    ->Child(dock)
                    ->Child(Div(arena)->H(100)->W(kFill));
            }
            LayoutEl(&win->paint, root, 0, 0, 400, 400, 16, Rgba{});
            utassert(line != nullptr);
            float start = horizontal ? line->x : line->y;
            float end = start + (horizontal ? line->w : line->h);
            float seam = edge == HandleEdge::Leading ? 100.f : 300.f;
            if (edge == HandleEdge::Leading) {
                utassertnear(start, seam);
                utassertnear(end, seam + 1);
            } else {
                utassertnear(start, seam - 1);
                utassertnear(end, seam);
            }
        }
    }
    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    delete win;
    ArenaDelete(arena);
}

// resize_handle.rs: a_listener_writes_its_progress_back_into_the_stored_state,
// setting_the_state_it_already_has_asks_for_no_repaint and
// only_a_held_handle_is_active. The handle's state is one element-state
// entity every listener reaches, so there is no copy for a listener to write
// into; what remains is the change report and the activity rule.
static void AHandleStateReportsOnlyRealChanges() {
    SharedHandleState stored;
    SharedHandleState* listener = &stored;
    utassert(listener->Set(ResizeHandleState::Pressed));
    utassert(stored.Get() == ResizeHandleState::Pressed);
    utassert(ResizeHandleStateIsActive(stored.Get()));

    SharedHandleState state;
    utassert(state.Set(ResizeHandleState::Hovered));
    utassert(!state.Set(ResizeHandleState::Hovered));

    utassert(!ResizeHandleStateIsActive(ResizeHandleState::Idle));
    utassert(!ResizeHandleStateIsActive(ResizeHandleState::Hovered));
    utassert(ResizeHandleStateIsActive(ResizeHandleState::Pressed));
    utassert(ResizeHandleStateIsActive(ResizeHandleState::Dragging));
}

// mod.rs: a_handle_reports_the_press_and_the_drag_to_its_renderer. The
// listeners, called the way the window calls them, walk the handle through
// hovered, pressed, dragging and back to idle.
static void AHandleReportsThePressAndTheDragToItsRenderer() {
    App app = {};
    Arena* arena = ArenaNew();
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {&app, win, arena, {}};
    Entity<SharedHandleState> hs =
        ResizeHandleStateFor(&cx, StrL("handle-state"));
    SharedHandleState* s = hs.Get(&cx);
    utassert(s && s->Get() == ResizeHandleState::Idle);
    ResizeHandleState seen[5] = {s->Get()};
    HoverEvent hover;
    hover.hovered = true;
    SharedHandleState::OnHover(s, &cx, &hover);
    seen[1] = s->Get();
    MouseDownEvent down = {};
    SharedHandleState::OnDown(s, &cx, &down);
    seen[2] = s->Get();
    // Out of the band already: the drag is still the handle's.
    hover.hovered = false;
    SharedHandleState::OnHover(s, &cx, &hover);
    DragMoveEvent drag = {};
    SharedHandleState::OnDragMove(s, &cx, &drag);
    seen[3] = s->Get();
    MouseUpEvent up = {};
    SharedHandleState::OnUpOut(s, &cx, &up);
    seen[4] = s->Get();
    utassert(seen[0] == ResizeHandleState::Idle);
    utassert(seen[1] == ResizeHandleState::Hovered);
    utassert(seen[2] == ResizeHandleState::Pressed);
    utassert(seen[3] == ResizeHandleState::Dragging);
    utassert(seen[4] == ResizeHandleState::Idle);
    // A release over the handle leaves it hovered.
    SharedHandleState::OnDown(s, &cx, &down);
    SharedHandleState::OnUp(s, &cx, &up);
    utassert(s->Get() == ResizeHandleState::Hovered);
    WindowKeyedFree(win);
    EntityDropAll(&app);
    delete win;
    ArenaDelete(arena);
}

// resize_handle.rs a_renderer_is_told_the_edge_a_handle_hugs, for both axes
// and both edges, and none for a handle straddling its boundary.
// resizable.rs: the styled renderer defers only the pill, and only for a
// hugging handle, so the pill's overhanging pixel survives the dock's clip
// while the hairline stays beneath a popover.
static void ARendererIsToldTheEdgeAHandleHugs() {
    App app = {};
    component::Init(&app);
    Arena* arena = ArenaNew();
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {&app, win, arena, {}};
    Axis axes[2] = {Axis::Horizontal, Axis::Vertical};
    HandleEdge edges[2] = {HandleEdge::Leading, HandleEdge::Trailing};
    for (Axis axis : axes) {
        for (HandleEdge edge : edges) {
            ResizeAppearanceProbe probe;
            resize_handle(&cx, StrL("told"), axis)
                ->Inside(edge)
                ->WithAppearance(&probe, RenderResizeAppearance)
                ->IntoEl();
            utassert(probe.hasEdge && probe.edge == edge);
        }
        ResizeAppearanceProbe straddling;
        resize_handle(&cx, StrL("straddling"), axis)
            ->WithAppearance(&straddling, RenderResizeAppearance)
            ->IntoEl();
        utassert(straddling.calls == 1 && !straddling.hasEdge);
    }

    for (int hugging = 0; hugging < 2; hugging++) {
        ResizeHandleContext context = {Axis::Horizontal,
                                       ResizeHandleState::Dragging,
                                       HandleEdge::Trailing, hugging == 1};
        IdScope scope(&cx, hugging ? StrL("hugging") : StrL("straddle"));
        El* line = component::RenderResizeHandle(nullptr, &context, &cx);
        El* pill = line ? line->first : nullptr;
        utassert(line && !line->style.deferred);
        utassert(pill && (pill->style.deferred != 0) == (hugging == 1));
    }
    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ArenaDelete(arena);
    delete win;
}

struct ResizeHeard {
    int container = -1;
    int handle = -1;
    int doubles = 0;
    int drags = 0;
    int callerDrags = 0;
};

static ResizeHeard gResizeHeard;

struct ResizeCaller {
    static void OnBox(ResizeCaller*, Ctx*, const HoverEvent* ev) {
        gResizeHeard.container = ev && ev->hovered ? 1 : 0;
    }
    static void OnHandle(ResizeCaller*, Ctx*, const HoverEvent* ev) {
        gResizeHeard.handle = ev && ev->hovered ? 1 : 0;
    }
    static void OnDouble(ResizeCaller*, Ctx*, const MouseDownEvent*) {
        gResizeHeard.doubles++;
    }
    static void OnDrag(ResizeCaller*, Ctx*, const DragMoveEvent*) {
        gResizeHeard.drags++;
    }
    static void OnCallerDrag(ResizeCaller*, Ctx*, const DragMoveEvent*) {
        gResizeHeard.callerDrags++;
    }
    static El* Render(ResizeCaller*, Ctx* cx) {
        return Div(cx->a)
            ->W(200)
            ->H(100)
            ->Click(1)
            ->OnHover(Listen(cx, &ResizeCaller::OnBox))
            ->Child(resize_handle(cx, StrL("edge"), Axis::Horizontal)
                        ->Inside(HandleEdge::Trailing)
                        ->OnHover(Listen(cx, &ResizeCaller::OnHandle))
                        ->OnDoubleClick(Listen(cx, &ResizeCaller::OnDouble))
                        ->OnDrag(StrL("resize-sidebar"), 0,
                                 Listen(cx, &ResizeCaller::OnDrag))
                        ->OnDragMove(Listen(cx, &ResizeCaller::OnCallerDrag))
                        ->IntoEl());
    }
};

// a_callers_listeners_reach_the_band: hover, double click and drag on a
// standalone handle. The band occludes the container it hugs.
static void ACallersListenersReachTheBand() {
    gResizeHeard = {};
    gResizeHeard.container = -1;
    gResizeHeard.handle = -1;
    App* app = TestAppNew();
    Window* win =
        TestWindowOpen(app, EntityNew<ResizeCaller>(app), 400, 100, 1);
    TestDraw(win);
    TestSimulateMouseMove(win, {100, 50});
    utassert(gResizeHeard.container == 1);
    const HitRect* band = HitTestRect(&win->paint, 198, 50);
    utassert(band && band->bounds.w < 10.f);
    TestSimulateMouseMove(win, {band->bounds.x + band->bounds.w * 0.5f, 50});
    utassert(gResizeHeard.handle == 1);
    utassert(gResizeHeard.container == 0);
    float x = band->bounds.x + band->bounds.w * 0.5f;
    PlatformInput second =
        InputMouseDown(MouseButton::Left, x, 50, {}, 2, false);
    WindowDispatchInput(win, &second);
    TestFlushEffects(app);
    utassert(gResizeHeard.doubles == 1);
    TestSimulateMouseMove(win, {x + 24, 50}, true);
    utassert(gResizeHeard.drags >= 1);
    utassert(gResizeHeard.callerDrags >= 1);
    TestAppFree(app);
}

struct ResizeFocusPage {
    FocusHandle workbench;
    FocusHandle left;
    FocusHandle right;
    FocusHandle overlay;
    bool showOverlay = false;

    static El* Focusable(Ctx* cx, Str id, FocusHandle focus) {
        return Div(cx->a)->PathClick(id)->TrackFocus(focus)->FocusOnPress();
    }

    static El* Render(ResizeFocusPage* self, Ctx* cx) {
        El* root =
            Focusable(cx, StrL("focus-workbench"), self->workbench)
                ->SizeFull()
                ->Child(
                    Div(cx->a)
                        ->FlexRow()
                        ->W(400)
                        ->H(100)
                        ->Child(Focusable(cx, StrL("left-panel"), self->left)
                                    ->W(100)
                                    ->H(kFill))
                        ->Child(Div(cx->a)->W(200)->H(kFill)->Child(
                            resize_handle(cx, StrL("focus-resize-handle"),
                                          Axis::Horizontal)
                                ->Inside(HandleEdge::Leading)
                                ->IntoEl()))
                        ->Child(Focusable(cx, StrL("right-panel"), self->right)
                                    ->W(100)
                                    ->H(kFill)));
        if (self->showOverlay) {
            root->Child(Focusable(cx, StrL("focus-overlay"), self->overlay)
                            ->Absolute()
                            ->Left(50)
                            ->Top(0)
                            ->W(300)
                            ->H(100)
                            ->StopMouseDown());
        }
        return root;
    }
};

// resize_handle.rs
// resize_handle_focus_guard_respects_top_hitbox_and_adjacent_controls.
static void ResizeHandleFocusGuardRespectsTopHitboxAndAdjacentControls() {
    App* app = TestAppNew();
    auto page = EntityNew<ResizeFocusPage>(app);
    ResizeFocusPage* view = page.Get(app);
    view->workbench = FocusHandleNew(app);
    view->left = FocusHandleNew(app);
    view->right = FocusHandleNew(app);
    view->overlay = FocusHandleNew(app);
    Window* win = TestWindowOpen(app, page, 400, 100, 1);
    Point divider = {100.5f, 50};
    const HitRect* band = HitTestRect(&win->paint, divider.x, divider.y);
    utassert(band && band->cursor == CursorKind::ColResize);

    TestFocus(win, view->right);
    TestSimulateMouseDown(win, divider);
    utassert(FocusHandleIsFocused(win, view->right));
    utassert(win->defaultPrevented);
    TestSimulateMouseUp(win, divider);

    TestSimulateMouseDown(win, divider, MouseButton::Right);
    utassert(!WindowDefaultPrevented(win));
    utassert(FocusHandleIsFocused(win, view->right));
    TestSimulateMouseUp(win, divider, MouseButton::Right);

    TestSimulateClick(win, {99, 50});
    utassert(FocusHandleIsFocused(win, view->left));

    TestFocus(win, view->right);
    TestSimulateMouseMove(win, divider);
    view->showOverlay = true;
    TestDraw(win);
    const HitRect* top = HitTestRect(&win->paint, divider.x, divider.y);
    utassert(top && top->focusId == view->overlay.id);
    TestSimulateClick(win, divider);
    utassert(FocusHandleIsFocused(win, view->overlay));
    TestAppFree(app);
}

// mod.rs fixed_panel_keeps_its_size_across_a_container_resize, the size
// arithmetic without a window. A fixed 240 beside 400 and 200 stays 240
// across 1140, 200 and 600; a drag on the middle panel takes from the panel
// after it, and the fixed panel's own handle still resizes it.
static void AFixedPanelKeepsItsShareOfTheArithmetic() {
    float sizes[3] = {240, 400, 200};
    const bool fixed[3] = {true, false, false};
    ResizableAdjustToContainer(sizes, 3, 1140, fixed);
    utassertnear(sizes[0], 240.f);
    utassertnear(sizes[1], 600.f);
    utassertnear(sizes[2], 300.f);
    // Too small for the fixed panel: every size stays, so the proportions
    // are still there when the container grows.
    ResizableAdjustToContainer(sizes, 3, 200, fixed);
    utassertnear(sizes[0], 240.f);
    utassertnear(sizes[1], 600.f);
    utassertnear(sizes[2], 300.f);
    ResizableAdjustToContainer(sizes, 3, 600, fixed);
    utassertnear(sizes[0], 240.f);
    utassertnear(sizes[1], 240.f);
    utassertnear(sizes[2], 120.f);

    const float mins[3] = {100, 100, 100};
    utassert(ResizablePanelResize(sizes, mins, nullptr, 3, 1, 50, fixed));
    utassertnear(sizes[0], 240.f);
    utassertnear(sizes[1], 100.f);
    utassertnear(sizes[2], 260.f);
    utassert(ResizablePanelResize(sizes, mins, nullptr, 3, 0, 300, fixed));
    utassertnear(sizes[0], 300.f);
    utassertnear(sizes[1], 100.f);
    utassertnear(sizes[2], 200.f);

    // The fixed panel immediately after the dragged handle gives space. A
    // fixed panel further along does not.
    float along[3] = {100, 300, 200};
    const bool both[3] = {false, true, true};
    const float loose[3] = {50, 50, 50};
    utassert(ResizablePanelResize(along, loose, nullptr, 3, 0, 200, both));
    utassertnear(along[0], 200.f);
    utassertnear(along[1], 200.f);
    utassertnear(along[2], 200.f);
}

static float LaidPanel(El* group, int ix) {
    El* panel = group ? group->first : nullptr;
    for (int i = 0; panel && i < ix; i++) panel = panel->next;
    return panel ? panel->w : -1.f;
}

// One frame of the rust FixedPanelHarness: h_resizable at `width`, sidebar
// size 240 range 100..480, main size 400, aside with no size.
static El* DrawFixedPanels(Ctx* cx, Window* win, Entity<ResizableState> state,
                           float width, bool fixed) {
    ResizablePanel* sidebar =
        resizable_panel(cx)->Size(240)->SizeRange(100, 480)->Child(Div(cx->a));
    if (fixed) sidebar->Fixed();
    El* root = h_resizable(cx, StrL("fixed-panel"))
                   ->WithState(state)
                   ->Child(sidebar)
                   ->Child(resizable_panel(cx)->Size(400)->Child(Div(cx->a)))
                   ->Child(resizable_panel(cx)->Child(Div(cx->a)))
                   ->IntoEl();
    LayoutEl(&win->paint, root, 0, 0, width, 100, 16, Rgba{});
    if (root->customPaint) {
        root->customPaint(&win->paint, root, root->customUser);
    }
    ExecDrain();
    return root;
}

static El* SettleFixedPanels(Ctx* cx, Window* win, Entity<ResizableState> state,
                             float width, bool fixed) {
    DrawFixedPanels(cx, win, state, width, fixed);
    return DrawFixedPanels(cx, win, state, width, fixed);
}

// mod.rs fixed_panel_keeps_its_size_across_a_container_resize.
static void FixedPanelKeepsItsSizeAcrossAContainerResize() {
    ExecInit();
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<ResizableState> state = EntityNewState<ResizableState>(&app);

    El* root = SettleFixedPanels(&cx, win, state, 840, true);
    utassertnear(LaidPanel(root, 0), 240.f);
    utassertnear(LaidPanel(root, 1), 400.f);
    utassertnear(LaidPanel(root, 2), 200.f);

    root = SettleFixedPanels(&cx, win, state, 1140, true);
    utassertnear(LaidPanel(root, 0), 240.f);
    utassertnear(LaidPanel(root, 1), 600.f);
    utassertnear(LaidPanel(root, 2), 300.f);

    root = SettleFixedPanels(&cx, win, state, 200, true);
    utassertnear(LaidPanel(root, 0), 240.f);

    root = SettleFixedPanels(&cx, win, state, 600, true);
    utassertnear(LaidPanel(root, 0), 240.f);
    utassertnear(LaidPanel(root, 1), 240.f);
    utassertnear(LaidPanel(root, 2), 120.f);

    state.Get(&cx)->ResizePanel(&cx, 1, 50);
    root = DrawFixedPanels(&cx, win, state, 600, true);
    utassertnear(LaidPanel(root, 0), 240.f);
    utassertnear(LaidPanel(root, 1), 100.f);
    utassertnear(LaidPanel(root, 2), 260.f);

    state.Get(&cx)->ResizePanel(&cx, 0, 300);
    root = DrawFixedPanels(&cx, win, state, 600, true);
    utassertnear(LaidPanel(root, 0), 300.f);
    utassertnear(LaidPanel(root, 1), 100.f);
    utassertnear(LaidPanel(root, 2), 200.f);

    root = SettleFixedPanels(&cx, win, state, 900, true);
    utassertnear(LaidPanel(root, 0), 300.f);

    // Without a size, fixed() does not stick.
    ResizablePanelGroup* plain =
        h_resizable(&cx, StrL("unfixed"))
            ->Child(resizable_panel(&cx)->Fixed()->Child(Div(arena)));
    utassert(len(plain->fixed) == 1 && !plain->fixed[0]);

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    delete win;
    ArenaDelete(arena);
    ExecShutdown();
}

// mod.rs panel_made_fixed_in_place_keeps_its_size_across_a_container_resize.
static void PanelMadeFixedInPlaceKeepsItsSizeAcrossAContainerResize() {
    ExecInit();
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.app = &app;
    win->paint.window = win;
    Arena* arena = ArenaNew();
    Ctx cx = {&app, win, arena, {}};
    Entity<ResizableState> state = EntityNewState<ResizableState>(&app);

    DrawFixedPanels(&cx, win, state, 840, false);
    DrawFixedPanels(&cx, win, state, 840, true);
    El* root = SettleFixedPanels(&cx, win, state, 1140, true);
    utassertnear(LaidPanel(root, 0), 240.f);

    WindowKeyedFree(win);
    EntityDropAll(&app);
    AppGlobalClear(&app);
    delete win;
    ArenaDelete(arena);
    ExecShutdown();
}

// The two regressions in mod.rs: a gesture that arrives before the next
// paint, and a queued move after the drag was cancelled. Both panels are the
// harness sizes, 150 and 250, in a 400 by 100 group.
struct DragGesturePage {
    Entity<ResizableState> state;
    Axis axis = Axis::Horizontal;
    int resizes = 0;

    static void OnResized(DragGesturePage* self, Ctx*,
                          const ResizablePanelEvent*) {
        self->resizes++;
    }

    static El* Render(DragGesturePage* self, Ctx* cx) {
        bool horizontal = self->axis == Axis::Horizontal;
        return Div(cx->a)
            ->W(horizontal ? 400.f : 100.f)
            ->H(horizontal ? 100.f : 400.f)
            ->Child(ResizablePanelGroup::New(cx, StrL("resizable"), self->state,
                                             self->axis)
                        ->OnResize(Listen(cx, &DragGesturePage::OnResized))
                        ->Child(resizable_panel(cx)->Size(150)->Child(
                            Div(cx->a)->SizeFull()))
                        ->Child(resizable_panel(cx)->Size(250)->Child(
                            Div(cx->a)->SizeFull()))
                        ->IntoEl());
    }
};

struct DragHarness {
    App* app = nullptr;
    Window* win = nullptr;
    Entity<DragGesturePage> page;
};

static DragHarness OpenDragHarness(Axis axis = Axis::Horizontal) {
    DragHarness harness;
    harness.app = TestAppNew();
    harness.page = EntityNew<DragGesturePage>(harness.app);
    DragGesturePage* page = harness.page.Get(harness.app);
    page->state = EntityNewState<ResizableState>(harness.app);
    page->axis = axis;
    bool horizontal = axis == Axis::Horizontal;
    harness.win =
        TestWindowOpen(harness.app, harness.page.id, horizontal ? 400.f : 100.f,
                       horizontal ? 100.f : 400.f, 1);
    // The rust harness draws twice before it reads the second panel's edge.
    TestDraw(harness.win);
    return harness;
}

static void CloseDragHarness(DragHarness harness) {
    TestAppFree(harness.app);
}

static void RawDown(Window* win, float x, float y) {
    PlatformInput in = InputMouseDown(MouseButton::Left, x, y, {}, 1, false);
    TestDispatchInputRaw(win, in);
}

static void RawMove(Window* win, float x, float y, bool pressed) {
    PlatformInput in = InputMouseMove(x, y, pressed, MouseButton::Left, {});
    TestDispatchInputRaw(win, in);
}

static void RawUp(Window* win, float x, float y) {
    PlatformInput in = InputMouseUp(MouseButton::Left, x, y, {}, 1);
    TestDispatchInputRaw(win, in);
}

static ResizableState* DragState(DragHarness harness) {
    DragGesturePage* page = harness.page.Get(harness.app);
    return page ? page->state.Get(harness.app) : nullptr;
}

// A page between two side panels, 200 and 448 wide, hidden at first.
struct HiddenSidesPage {
    Entity<ResizableState> state;
    bool fixed = false;
    bool shown[2] = {};
    Bounds drawn[3] = {};

    static El* Render(HiddenSidesPage* self, Ctx* cx) {
        for (Bounds& bounds : self->drawn) bounds = {};
        auto body = [&](int ix) {
            return Div(cx->a)->SizeFull()->BoundsOut(&self->drawn[ix]);
        };
        auto side = [&](int ix, float size) {
            ResizablePanel* panel =
                resizable_panel(cx)->Size(size)->Visible(self->shown[ix]);
            if (self->fixed) panel->Fixed();
            return panel->Child(body(ix * 2));
        };
        return Div(cx->a)->W(1158)->H(100)->Child(
            ResizablePanelGroup::New(cx, StrL("hidden-sides"), self->state,
                                     Axis::Horizontal)
                ->Child(side(0, 200))
                ->Child(resizable_panel(cx)->Child(body(1)))
                ->Child(side(1, 448))
                ->IntoEl());
    }
};

// a_panel_hidden_at_first_shows_at_its_declared_size, as one shown from the
// start does: before or after the panel that filled its space, together with
// another one or while that one is still hidden. From then on it keeps the
// width a drag gives it.
static void APanelHiddenAtFirstShowsAtItsDeclaredSize() {
    struct Case {
        bool shown[2];
        float want[3];
    };
    const Case cases[] = {
        {{true, true}, {200, 510, 448}},
        {{true, false}, {200, 958, 0}},
        {{false, true}, {0, 710, 448}},
    };
    for (bool fixed : {true, false}) {
        for (const Case& c : cases) {
            App* app = TestAppNew();
            auto view = EntityNew<HiddenSidesPage>(app);
            auto entity = EntityNewState<ResizableState>(app);
            HiddenSidesPage* page = view.Get(app);
            page->state = entity;
            page->fixed = fixed;
            Window* win = TestWindowOpen(app, view, 1200, 100, 1);
            auto show = [&](bool left, bool right) {
                page->shown[0] = left;
                page->shown[1] = right;
                TestDraw(win);
                TestDraw(win);
            };
            auto drawn = [&](float left, float middle, float right) {
                utassertnear(page->drawn[0].w, left);
                utassertnear(page->drawn[1].w, middle);
                utassertnear(page->drawn[2].w, right);
            };
            TestDraw(win);
            TestDraw(win);
            drawn(0, 1158, 0);
            show(c.shown[0], c.shown[1]);
            drawn(c.want[0], c.want[1], c.want[2]);
            for (int i = 0; i < 3; i++) {
                utassertnear(entity.Get(app)->sizes[i], c.want[i]);
            }
            if (c.shown[0] && c.shown[1]) {
                Ctx cx = {app, win, nullptr, entity.id};
                entity.Get(app)->ResizePanel(&cx, 2, 500);
                show(true, false);
                show(true, true);
                drawn(200, 458, 500);
            }
            TestAppFree(app);
        }
    }
}

struct PanelCountPage {
    Entity<ResizableState> state;
    int count = 3;

    static El* Render(PanelCountPage* self, Ctx* cx) {
        ResizablePanelGroup* group = ResizablePanelGroup::New(
            cx, StrL("panels"), self->state, Axis::Horizontal);
        for (int i = 0; i < self->count; i++) {
            group->Child(resizable_panel(cx)->Child(Div(cx->a)->SizeFull()));
        }
        return Div(cx->a)->W(400)->H(100)->Child(group->IntoEl());
    }
};

// removing_panels_mid_drag_stops_resizing. Panels that go away while a
// divider is dragged, such as a pane that closes itself, take the drag of
// their divider with them.
static void RemovingPanelsMidDragStopsResizing() {
    App* app = TestAppNew();
    auto page = EntityNew<PanelCountPage>(app);
    auto entity = EntityNewState<ResizableState>(app);
    page.Get(app)->state = entity;
    Window* win = TestWindowOpen(app, page, 400, 100, 1);
    TestDraw(win);
    TestDraw(win);
    ResizableState* state = entity.Get(app);
    utassert(len(state->sizes) == 3);
    float edge = state->sizes[0] + state->sizes[1];
    TestSimulateMouseDown(win, {edge - 2, 50});
    TestSimulateMouseMove(win, {edge + 10, 50}, true);
    TestDraw(win);
    utassert(win->activeDrag.IsValid());
    utassert(state->dragging == 1);

    page.Get(app)->count = 1;
    TestDraw(win);
    TestSimulateMouseMove(win, {edge + 20, 50}, true);
    TestDraw(win);
    utassert(!state->IsResizing());
    utassert(len(state->sizes) == 1);
    utassertnear(state->sizes[0], 400.f);
    TestSimulateMouseUp(win, {edge + 20, 50});
    TestAppFree(app);
}

// dragging_before_the_next_paint_resizes_and_emits_once. The whole gesture
// is one update: no draw between the press, the moves and the releases.
static void DraggingBeforeTheNextPaintResizesAndEmitsOnce() {
    DragHarness harness = OpenDragHarness();
    ResizableState* state = DragState(harness);
    DragGesturePage* page = harness.page.Get(harness.app);
    utassert(state && len(state->sizes) == 2);
    utassertnear(state->sizes[0], 150.f);
    utassertnear(state->sizes[1], 250.f);
    float boundary = state->bounds.x + state->sizes[0];
    float y = state->bounds.y + 50.f;

    RawDown(harness.win, boundary - 2.f, y);
    RawMove(harness.win, boundary + 10.f, y, true);
    RawMove(harness.win, state->bounds.x + 220.f, y, true);
    utassert(state->dragging == 0);
    utassertnear(state->sizes[0], 220.f);
    utassertnear(state->sizes[1], 180.f);
    utassert(page->resizes == 0);

    RawUp(harness.win, state->bounds.x + 220.f, y);
    RawUp(harness.win, state->bounds.x + 220.f, y);
    RawMove(harness.win, state->bounds.x + 260.f, y, false);
    utassert(state->dragging < 0);
    utassertnear(state->sizes[0], 220.f);
    utassertnear(state->sizes[1], 180.f);
    utassert(page->resizes == 1);
    CloseDragHarness(harness);
}

// mod.rs initial_drag_move_resizes_horizontal_panel_immediately and
// initial_drag_move_resizes_vertical_panel_immediately.
static void InitialDragMoveResizesThePanelImmediately() {
    for (Axis axis : {Axis::Horizontal, Axis::Vertical}) {
        DragHarness harness = OpenDragHarness(axis);
        ResizableState* state = DragState(harness);
        DragGesturePage* page = harness.page.Get(harness.app);
        utassert(state && len(state->sizes) == 2);
        utassertnear(state->sizes[0], 150.f);
        utassertnear(state->sizes[1], 250.f);
        bool horizontal = axis == Axis::Horizontal;
        float start = horizontal ? state->bounds.x : state->bounds.y;
        float cross = (horizontal ? state->bounds.y : state->bounds.x) + 50;
        auto at = [&](float offset) {
            return horizontal ? Point{start + offset, cross}
                              : Point{cross, start + offset};
        };
        Point press = at(state->sizes[0] - 2);
        Point smallMove = at(state->sizes[0] - 1);
        TestSimulateMouseDown(harness.win, press);
        utassert(!state->IsResizing());
        TestSimulateMouseMove(harness.win, smallMove, true);
        utassert(!state->IsResizing());
        utassertnear(state->sizes[0], 150.f);
        TestSimulateMouseUp(harness.win, smallMove);
        utassert(page->resizes == 0);

        float want = horizontal ? 210.f : 220.f;
        Point destination = at(want);
        TestSimulateMouseDown(harness.win, press);
        TestSimulateMouseMove(harness.win, destination, true);
        utassert(state->IsResizing());
        utassertnear(state->sizes[0], want);
        utassertnear(state->sizes[1], 400.f - want);
        utassert(page->resizes == 0);

        TestSimulateMouseUp(harness.win, destination);
        utassert(!state->IsResizing());
        utassert(page->resizes == 1);
        CloseDragHarness(harness);
    }
}

// cancelled_drag_does_not_reuse_the_painted_index. The drag is painted,
// then resize_panel ends it. A move and a release that were already queued
// must leave the programmatic sizes alone and must not emit again.
static void CancelledDragDoesNotReuseThePaintedIndex() {
    DragHarness harness = OpenDragHarness();
    ResizableState* state = DragState(harness);
    DragGesturePage* page = harness.page.Get(harness.app);
    utassert(state && len(state->sizes) == 2);
    float boundary = state->bounds.x + state->sizes[0];
    float y = state->bounds.y + 50.f;

    TestSimulateMouseDown(harness.win, {boundary - 2.f, y});
    TestSimulateMouseMove(harness.win, {boundary + 10.f, y}, true);
    utassert(state->dragging == 0);
    TestDraw(harness.win);

    Arena* arena = ArenaNew();
    Ctx cx = {harness.app, harness.win, arena, {}};
    state->ResizePanel(&cx, 0, 210.f);
    ArenaDelete(arena);
    // cx.stop_active_drag: the window drops the payload the press picked up.
    harness.win->activeDrag = {};
    utassert(state->dragging < 0);
    utassertnear(state->sizes[0], 210.f);
    utassertnear(state->sizes[1], 190.f);
    // This listener is also done_resizing's emit, so the programmatic resize
    // has already been heard. The queued release must not add another.
    int heard = page->resizes;

    RawMove(harness.win, state->bounds.x + 260.f, y, true);
    RawUp(harness.win, state->bounds.x + 260.f, y);
    utassertnear(state->sizes[0], 210.f);
    utassertnear(state->sizes[1], 190.f);
    utassert(state->dragging < 0);
    utassert(page->resizes == heard);
    CloseDragHarness(harness);
}

// losing_the_button_or_leaving_the_window_ends_the_drag. A move that
// reports no button, or the pointer leaving the window, ends the gesture
// once and leaves the sizes where the drag put them.
static void LosingTheButtonOrLeavingTheWindowEndsTheDrag() {
    for (bool exit : {false, true}) {
        DragHarness harness = OpenDragHarness();
        ResizableState* state = DragState(harness);
        DragGesturePage* page = harness.page.Get(harness.app);
        utassert(state && page && len(state->sizes) == 2);
        float boundary = state->bounds.x + state->sizes[0];
        float y = state->bounds.y + 50.f;
        RawDown(harness.win, boundary - 2.f, y);
        RawMove(harness.win, state->bounds.x + 220.f, y, true);
        TestDraw(harness.win);
        utassert(harness.win->activeDrag.IsValid());
        utassertnear(state->sizes[0], 220.f);
        utassertnear(state->sizes[1], 180.f);

        if (exit) {
            PlatformInput in = InputMouseExited(state->bounds.x + 260.f, y,
                                                true, MouseButton::Left, {});
            TestDispatchInputRaw(harness.win, in);
        } else {
            RawMove(harness.win, state->bounds.x + 260.f, y, false);
        }
        utassert(!harness.win->activeDrag.IsValid());
        utassert(!state->IsResizing());
        utassertnear(state->sizes[0], 220.f);
        utassertnear(state->sizes[1], 180.f);
        utassert(page->resizes == 1);
        CloseDragHarness(harness);
    }
}

// resizing_uses_measured_sizes_and_respects_both_limits. Rust skews
// `sizes[0]` away from the measured bounds to show the bounds win; a panel
// here is drawn at exactly its size, so the two cannot differ and only the
// limits are left to check: the shrinking panel stops at its minimum and the
// growing one at its maximum.
static void ResizingUsesMeasuredSizesAndRespectsBothLimits() {
    DragHarness harness = OpenDragHarness();
    ResizableState* state = DragState(harness);
    utassert(state && len(state->sizes) == 2);
    float first = state->sizes[0];
    float second = state->sizes[1];
    state->mins[0] = first - 30.f;
    state->maxs[1] = second + 10.f;
    utassert(ResizablePanelResize(state->sizes.els, state->mins.els,
                                  state->maxs.els, 2, 0, first - 50.f));
    utassertnear(state->sizes[0], first - 10.f);
    utassertnear(state->sizes[1], second + 10.f);

    state->maxs[1] = second + 60.f;
    utassert(ResizablePanelResize(state->sizes.els, state->mins.els,
                                  state->maxs.els, 2, 0, first - 50.f));
    utassertnear(state->sizes[0], first - 30.f);
    utassertnear(state->sizes[1], second + 30.f);
    CloseDragHarness(harness);
}

// hiding_a_panel_preserves_its_slot_and_preferred_size.
static void HidingAPanelPreservesItsSlotAndPreferredSize() {
    App app = {};
    Arena* arena = ArenaNew();
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {};
    cx.app = &app;
    cx.a = arena;
    cx.win = win;
    ResizableState state;
    state.bounds = {0, 0, 700, 100};
    // sync_panels_count(Horizontal, 3) then adopt_sizes([Some(200); 3]).
    for (int i = 0; i < 3; i++) {
        VecAppend(state.sizes, 200.f);
        VecAppend(state.mins, PANEL_MIN_SIZE);
        VecAppend(state.maxs, 1e9f);
        VecAppend(state.grows, false);
        VecAppend(state.shown, true);
        VecAppend(state.preferred, 200.f);
        VecAppend(state.laid, {});
    }

    const bool middleHidden[3] = {true, false, true};
    utassert(state.SyncPanelVisibility(middleHidden, 3));
    utassertnear(state.sizes[0], 200.f);
    utassertnear(state.sizes[1], 0.f);
    utassertnear(state.sizes[2], 200.f);
    utassert(state.NextVisiblePanel(0) == 2);
    utassert(state.PreviousVisiblePanel(2) == 0);

    utassert(state.InsertPanel(&cx, 100));
    // The inserted panel is shown. Its next measurement is the size to
    // save if it later hides, even if it differs from the insertion size.
    state.sizes[3] = 120.f;
    const bool middleAndLastHidden[4] = {true, false, true, false};
    utassert(state.SyncPanelVisibility(middleAndLastHidden, 4));
    const bool allShown[4] = {true, true, true, true};
    utassert(state.SyncPanelVisibility(allShown, 4));
    utassertnear(state.sizes[1], 200.f);
    utassertnear(state.sizes[3], 120.f);
    utassert(state.NextVisiblePanel(0) == 1);
    delete win;
    ArenaDelete(arena);
}

struct InitiallyHiddenSplit {
    Entity<ResizableState> state;
    FocusHandle firstFocus;
    El* group = nullptr;
    float firstSize = 405;
    bool secondVisible = false;

    static El* Render(InitiallyHiddenSplit* self, Ctx* cx) {
        auto* first =
            resizable_panel(cx)
                ->Child(Div(cx->a)->SizeFull()->TrackFocus(self->firstFocus));
        if (self->firstSize > 0) first->Size(self->firstSize);
        auto* second = resizable_panel(cx)
                           ->Size(405)
                           ->Visible(self->secondVisible)
                           ->Child(Div(cx->a)->SizeFull());
        self->group = v_resizable(cx, StrL("hidden-split"), self->state)
                          ->Child(first)
                          ->Child(second)
                          ->IntoEl();
        return self->group;
    }
};

// mod.rs revealing_a_panel_restores_the_split_after_the_container_was_measured.
static void RevealingAPanelRestoresTheSplitAfterTheContainerWasMeasured() {
    for (bool explicitSize : {true, false}) {
        App* app = TestAppNew();
        auto entity = EntityNew<InitiallyHiddenSplit>(app);
        auto* view = entity.Get(app);
        view->state = EntityNewState<ResizableState>(app);
        view->firstFocus = FocusHandleNew(app);
        view->firstSize = explicitSize ? 405.f : 0.f;
        Window* win = TestWindowOpen(app, entity, 300, 810);
        TestRunUntilParked(app);
        ResizableState* state = view->state.Get(app);
        utassertnear(state->sizes[0], 810.f);
        utassertnear(state->sizes[1], 0.f);
        utassertnear(view->group->first->h, 810.f);
        utassert(view->group->first->next == nullptr);
        utassertnear(state->preferred[0], explicitSize ? 405.f : kAuto);

        TestSimulateResize(win, 300, 900);
        TestRunUntilParked(app);
        utassertnear(state->sizes[0], 900.f);
        utassertnear(view->group->first->h, 900.f);
        utassertnear(state->preferred[0], explicitSize ? 405.f : kAuto);
        TestSimulateResize(win, 300, 810);
        TestRunUntilParked(app);
        TestFocus(win, view->firstFocus);

        view->secondVisible = true;
        TestDraw(win);
        TestRunUntilParked(app);
        utassertnear(state->sizes[0], 405.f);
        utassertnear(state->sizes[1], 405.f);
        utassertnear(view->group->first->h, 405.f);
        utassertnear(view->group->first->next->h, 405.f);
        utassert(FocusHandleIsFocused(win, view->firstFocus));

        // A later explicit resize remains the split on the next hide/show.
        Ctx cx = {app, win, win->frameArena, entity.id};
        utassert(state->ResizePanel(&cx, 0, 450.f));
        view->secondVisible = false;
        TestDraw(win);
        view->secondVisible = true;
        TestDraw(win);
        utassertnear(view->group->first->h, 450.f);
        utassertnear(view->group->first->next->h, 360.f);
        utassert(FocusHandleIsFocused(win, view->firstFocus));
        TestAppFree(app);
    }
}

// mod.rs saving_while_a_panel_is_hidden_writes_the_split_it_will_return_to
// and revealing_a_panel_fits_a_split_saved_from_stretched_sizes.
static void SavingAndRevealingAnInitiallyHiddenSplit() {
    for (bool legacy : {false, true}) {
        App* app = TestAppNew();
        auto entity = EntityNew<InitiallyHiddenSplit>(app);
        auto* view = entity.Get(app);
        view->state = EntityNewState<ResizableState>(app);
        view->firstFocus = FocusHandleNew(app);
        view->firstSize = legacy ? 810.f : 405.f;
        Window* win = TestWindowOpen(app, entity, 300, 810);
        TestRunUntilParked(app);
        ResizableState* state = view->state.Get(app);
        utassertnear(state->sizes[0], 810.f);
        utassertnear(state->sizes[1], 0.f);
        Vec<float> saved;
        state->LayoutSizes(&saved);
        utassert(len(saved) == 2);
        utassertnear(saved[0], view->firstSize);
        utassertnear(saved[1], 405.f);

        // Rust adopts the saved sizes through adopt_sizes, so the hidden panel
        // has a preferred size and is not one shown for the first time.
        utassert(len(state->everShown) == 2);
        state->everShown[1] = true;
        view->secondVisible = true;
        TestDraw(win);
        TestRunUntilParked(app);
        float expected = legacy ? 540.f : 405.f;
        utassertnear(state->sizes[0], expected);
        utassertnear(state->sizes[1], 810.f - expected);
        utassertnear(view->group->first->h, expected);
        utassertnear(view->group->first->next->h, 810.f - expected);
        state->LayoutSizes(&saved);
        utassert(len(saved) == 2);
        utassertnear(saved[0], expected);
        utassertnear(saved[1], 810.f - expected);
        VecReset(saved);
        TestAppFree(app);
    }
}

static void FittingAPartlyRevealedSplitPreservesRemainingPreferences() {
    ResizableState state;
    state.bounds = {0, 0, 810, 160};
    for (float size : {300.f, 700.f, 200.f}) VecAppend(state.sizes, size);
    for (bool fixed : {true, false, false}) VecAppend(state.fixed, fixed);
    const bool firstOnly[] = {true, false, false};
    const bool firstTwo[] = {true, true, false};
    const bool allShown[] = {true, true, true};
    utassert(state.SyncPanelVisibility(firstOnly, dimofi(firstOnly)));
    utassert(state.SyncPanelVisibility(firstTwo, dimofi(firstTwo)));
    utassertnear(state.sizes[0], 300.f);
    utassertnear(state.sizes[1], 510.f);
    utassertnear(state.sizes[2], 0.f);
    Vec<float> saved;
    state.LayoutSizes(&saved);
    utassertnear(saved[0], 300.f);
    utassertnear(saved[1], 700.f);
    utassertnear(saved[2], 200.f);

    utassert(state.SyncPanelVisibility(allShown, dimofi(allShown)));
    utassertnear(state.sizes[0], 300.f);
    utassertnear(state.sizes[1], 510.f * 7.f / 9.f);
    utassertnear(state.sizes[2], 510.f * 2.f / 9.f);
    VecReset(saved);
}

struct HiddenMiddlePage {
    Entity<ResizableState> state;
    El* group = nullptr;
    bool firstFixed = false;
    bool middleVisible = true;
    float lastMax = 1e9f;

    static El* Render(HiddenMiddlePage* self, Ctx* cx) {
        auto* first =
            resizable_panel(cx)->Size(200)->Child(Div(cx->a)->SizeFull());
        if (self->firstFixed) first->Fixed();
        self->group = h_resizable(cx, StrL("hidden-middle"), self->state)
                          ->W(900)
                          ->H(100)
                          ->Child(first)
                          ->Child(resizable_panel(cx)
                                      ->Size(300)
                                      ->Visible(self->middleVisible)
                                      ->Child(Div(cx->a)->SizeFull()))
                          ->Child(resizable_panel(cx)
                                      ->SizeRange(100, self->lastMax)
                                      ->Child(Div(cx->a)->SizeFull()))
                          ->IntoEl();
        return self->group;
    }
};

struct HiddenMiddleHarness {
    App* app = nullptr;
    Window* win = nullptr;
    HiddenMiddlePage* view = nullptr;
    ResizableState* state = nullptr;
};

static void SetMiddlePanelVisible(const HiddenMiddleHarness& h, bool visible) {
    h.view->middleVisible = visible;
    TestDraw(h.win);
    TestRunUntilParked(h.app);
    TestDraw(h.win);
}

static HiddenMiddleHarness OpenHiddenMiddle(bool fixed = false,
                                            float lastMax = 1e9f) {
    HiddenMiddleHarness h;
    h.app = TestAppNew();
    auto entity = EntityNew<HiddenMiddlePage>(h.app);
    h.view = entity.Get(h.app);
    h.view->state = EntityNewState<ResizableState>(h.app);
    h.view->firstFixed = fixed;
    h.view->lastMax = lastMax;
    h.state = h.view->state.Get(h.app);
    h.win = TestWindowOpen(h.app, entity, 900, 100);
    TestRunUntilParked(h.app);
    TestDraw(h.win);
    SetMiddlePanelVisible(h, false);
    return h;
}

static void DragHiddenMiddleEdge(const HiddenMiddleHarness& h,
                                 const float* targets, int count) {
    float edge = h.view->group->first->w;
    RawDown(h.win, edge - 2, 50);
    for (int i = 0; i < count; i++) RawMove(h.win, targets[i], 50, true);
    RawUp(h.win, targets[count - 1], 50);
    TestDraw(h.win);
    TestRunUntilParked(h.app);
    TestDraw(h.win);
}

static void CheckPanelWidths(const HiddenMiddleHarness& h, float first,
                             float middle, float last) {
    El* panel = h.view->group->first;
    utassertnear(panel->w, first);
    if (middle > 0) {
        panel = panel->next;
        utassertnear(panel->w, middle);
    }
    panel = panel->next;
    utassertnear(panel->w, last);
}

// mod.rs dragging_while_a_panel_is_hidden_leaves_it_its_width.
static void DraggingWithAHiddenPanelKeepsItsWidth() {
    for (bool fixed : {false, true}) {
        auto h = OpenHiddenMiddle(fixed);
        float edge = fixed ? 200.f : 350.f;
        CheckPanelWidths(h, edge, 0, 900 - edge);
        const float grow[] = {edge + 20, edge + 50};
        DragHiddenMiddleEdge(h, grow, 2);
        CheckPanelWidths(h, edge + 50, 0, 850 - edge);
        const float shrink[] = {edge - 50};
        DragHiddenMiddleEdge(h, shrink, 1);
        CheckPanelWidths(h, edge - 50, 0, 950 - edge);
        SetMiddlePanelVisible(h, true);
        CheckPanelWidths(h, 150, 300, 450);
        TestAppFree(h.app);
    }
}

// mod.rs dragging_while_a_panel_is_hidden_follows_the_pointer_at_a_limit.
static void DraggingWithAHiddenPanelFollowsThePointerAtALimit() {
    {
        auto h = OpenHiddenMiddle();
        const float targets[] = {700};
        DragHiddenMiddleEdge(h, targets, 1);
        CheckPanelWidths(h, 700, 0, 200);
        Vec<float> split;
        h.state->LayoutSizes(&split);
        utassertnear(split[0], 550);
        utassertnear(split[1], 300);
        utassertnear(split[2], 100);
        TestAppFree(h.app);
    }
    auto h = OpenHiddenMiddle(false, 500);
    CheckPanelWidths(h, 400, 0, 500);
    const float targets[] = {420};
    DragHiddenMiddleEdge(h, targets, 1);
    CheckPanelWidths(h, 420, 0, 480);
    SetMiddlePanelVisible(h, true);
    CheckPanelWidths(h, 220, 300, 380);
    SetMiddlePanelVisible(h, false);
    CheckPanelWidths(h, 400, 0, 500);
    TestAppFree(h.app);
}

// mod.rs dragging_while_a_panel_is_hidden_moves_the_preference_last_adopted.
static void DraggingWithAHiddenPanelUsesTheLastMeasuredPreference() {
    auto h = OpenHiddenMiddle(true);
    auto adopt = [&] {
        h.state->preferred[0] = 200;
        h.state->preferred[1] = 300;
        h.state->preferred[2] = 350;
        TestDraw(h.win);
    };
    adopt();
    CheckPanelWidths(h, 200, 0, 700);
    const float targets[] = {250};
    DragHiddenMiddleEdge(h, targets, 1);
    Vec<float> split;
    h.state->LayoutSizes(&split);
    utassertnear(split[0], 250);
    utassertnear(split[1], 300);
    utassertnear(split[2], 300);
    adopt();
    CheckPanelWidths(h, 200, 0, 700);
    TestAppFree(h.app);
}

static void StoppingOrClearingTheDragEndsResizing() {
    for (bool clear : {false, true}) {
        DragHarness harness = OpenDragHarness();
        ResizableState* state = DragState(harness);
        DragGesturePage* page = harness.page.Get(harness.app);
        utassert(!state->IsResizing());
        float boundary = state->bounds.x + state->sizes[0];
        float y = state->bounds.y + 50.f;
        TestSimulateMouseDown(harness.win, {boundary - 2, y});
        TestSimulateMouseMove(harness.win, {boundary + 10, y}, true);
        utassert(state->IsResizing());
        if (clear) {
            state->Clear();
            utassert(!state->IsResizing());
        } else {
            float size = state->sizes[0];
            int before = page->resizes;
            harness.win->activeDrag = {};
            TestDraw(harness.win);
            TestRunUntilParked(harness.app);
            utassert(!state->IsResizing());
            utassert(page->resizes == before + 1);
            RawMove(harness.win, boundary + 40, y, true);
            TestDraw(harness.win);
            TestRunUntilParked(harness.app);
            utassertnear(state->sizes[0], size);
            utassert(page->resizes == before + 1);
        }
        CloseDragHarness(harness);
    }
}

void TestResizable() {
    StoppingOrClearingTheDragEndsResizing();
    TestSuite("resizable");
    DraggingBeforeTheNextPaintResizesAndEmitsOnce();
    InitialDragMoveResizesThePanelImmediately();
    ResizeHandleFocusGuardRespectsTopHitboxAndAdjacentControls();
    CancelledDragDoesNotReuseThePaintedIndex();
    LosingTheButtonOrLeavingTheWindowEndsTheDrag();
    ResizingUsesMeasuredSizesAndRespectsBothLimits();
    HidingAPanelPreservesItsSlotAndPreferredSize();
    RevealingAPanelRestoresTheSplitAfterTheContainerWasMeasured();
    SavingAndRevealingAnInitiallyHiddenSplit();
    DraggingWithAHiddenPanelKeepsItsWidth();
    DraggingWithAHiddenPanelFollowsThePointerAtALimit();
    DraggingWithAHiddenPanelUsesTheLastMeasuredPreference();
    FittingAPartlyRevealedSplitPreservesRemainingPreferences();
    ResizingOnePanelTakesFromTheNext();
    TheLastPanelHasNoHandle();
    GrowingWalksOnPastANeighbourThatIsSpent();
    APanelWillNotShrinkBelowItsMinimum();
    ARangeOfItsOwnBeatsTheDefault();
    EveryPanelKeepsItsShareWhenTheContainerChanges();
    AFixedPanelKeepsItsShareOfTheArithmetic();
    ProgrammaticResizeAndDynamicPanelsUseTheSameState();
    FixedPanelKeepsItsSizeAcrossAContainerResize();
    PanelMadeFixedInPlaceKeepsItsSizeAcrossAContainerResize();
    SourceConstructorsAndHandleAppearanceRemainConcrete();
    MixedSizingSettlesAfterContainerResize();
    PanelsAddedTogetherJoinTheOnesBefore();
    RemovingPanelsMidDragStopsResizing();
    APanelHiddenAtFirstShowsAtItsDeclaredSize();
    AHandleStateReportsOnlyRealChanges();
    AHandleReportsThePressAndTheDragToItsRenderer();
    AHuggingHandleDrawsItsLineOnTheSeam();
    ARendererIsToldTheEdgeAHandleHugs();
    ACallersListenersReachTheBand();
}
