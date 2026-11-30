/* gpui's painting example, ported: zed-industries/zed,
   crates/gpui/examples/painting.rs.

   A canvas of paths: translucent shapes over black quads, two overlapping
   circles, a star, a gradient wave, a pie chart and a sine stroke — then
   freehand strokes with the mouse, a dashed toggle, and the stress fills
   (a deterministic scribble and a grid) from the header buttons.

   Rust:

       let mut builder = PathBuilder::fill();
       builder.move_to(point(px(50.), px(50.)));
       .. builder.line_to(..); builder.close();
       let path = builder.build().unwrap();
       lines.push((path, rgb(0xFF0000).alpha(0.5).into()));
       ..
       canvas(move |_, _, _| {}, move |_, _, window, _| {
           for (bounds, color) in background_quads.iter() {
               window.paint_quad(quad(*bounds, px(0.), *color, ..));
           }
           for (path, color) in default_lines { window.paint_path(path, color); }
           for points in lines { .. window.paint_path(path, gpui::black()); }
       }).size_full()
       .. .on_mouse_down(Left, |..| { this._painting = true; .. this.lines.push(vec![pos]) })
       .. .on_mouse_move(|..| { if shifted { straight line } ; path.push(pos); })
       .. .on_mouse_up(Left, |..| this._painting = false)

   The paths are built once into a view-owned arena (a `Path` is recorded into
   the paint context that draws it, so `PathBuilder` keeps the segments), and
   `PathBuilderPaint` fills or strokes them in the canvas callback. The
   background quads are `CanvasFillRect`. A dashed stroke is drawn as lines
   with a dash pattern rather than as a path, because the backend's path
   stroke has round caps but no dash array.

   The lyon rust logo the Rust example draws from `lyon_extra::rust_logo` is
   left out: it is a lyon path, not a gpui one, and the port has no lyon. */

#include "gpui.h"

using namespace gpui;

static const float kMinX = 40.f;
static const float kMaxX = 900.f;
static const float kMinY = 80.f;
static const float kMaxY = 520.f;

struct PaintingExample {
    // The paths' segments live here, for as long as the view does: the frame
    // arena is gone by the time the canvas paints.
    Arena* arena = nullptr;
    // The static picture: one builder per shape and the background to paint it.
    enum { kMaxShapes = 32 };
    PathBuilder* shapes[kMaxShapes] = {};
    Background shapeColor[kMaxShapes] = {};
    int shapeCount = 0;
    // The black quads under the translucent shapes, in window coordinates.
    struct Quad {
        float x, y, w, h;
    };
    Quad quads[8] = {};
    int quadCount = 0;
    // Freehand strokes, one builder each; room for StressGrid's 55 + 108.
    enum { kMaxStrokes = 200 };
    PathBuilder* strokes[kMaxStrokes] = {};
    int strokeCount = 0;
    bool painting = false;
    bool dashed = false;
    Point start = {};

    void AddShape(PathBuilder* b, Background bg) {
        if (shapeCount < kMaxShapes) {
            shapes[shapeCount] = b;
            shapeColor[shapeCount] = bg;
            shapeCount++;
        }
    }
    void AddQuad(float x, float y, float w, float h) {
        if (quadCount < 8) {
            quads[quadCount++] = Quad{x, y, w, h};
        }
    }

    // PathBuilder::fill() + the four-point square the example repeats.
    void AddSquare(float x, float y, float size, Rgba color) {
        PathBuilder* b = PathBuilderNew(arena);
        PathBuilderMoveTo(b, Point{x, y});
        PathBuilderLineTo(b, Point{x + size, y});
        PathBuilderLineTo(b, Point{x + size, y + size});
        PathBuilderLineTo(b, Point{x, y + size});
        PathBuilderClose(b);
        AddShape(b, Background(color));
    }

    void Build() {
        // Black squares beneath the translucent paths.
        AddQuad(70, 70, 40, 40);
        AddQuad(170, 70, 40, 40);
        AddQuad(270, 70, 40, 40);
        AddQuad(370, 70, 40, 40);
        AddQuad(450, 50, 80, 80);

        // Four 50% shapes over them, one square each.
        AddSquare(50, 50, 80, Rgba8(255, 0, 0, 128));
        AddSquare(150, 50, 80, Rgba8(0, 0, 255, 128));
        AddSquare(250, 50, 80, Rgba8(0, 255, 0, 128));
        AddSquare(350, 50, 80, Rgba8(0, 0, 0, 128));

        // Two 50% red circles overlapping: the middle is darker.
        for (int i = 0; i < 2; i++) {
            float cx = i == 0 ? 530.f : 570.f;
            float cy = 85.f;
            float r = 30.f;
            PathBuilder* b = PathBuilderNew(arena);
            PathBuilderMoveTo(b, Point{cx + r, cy});
            PathBuilderArcTo(b, Point{r, r}, 0, false, false,
                             Point{cx - r, cy});
            PathBuilderArcTo(b, Point{r, r}, 0, false, false,
                             Point{cx + r, cy});
            PathBuilderClose(b);
            AddShape(b, Background(Rgba8(255, 0, 0, 128)));
        }

        // A lightning bolt: add_polygon.
        {
            Point pts[4] = {{150, 300}, {200, 225}, {200, 275}, {250, 200}};
            PathBuilder* b = PathBuilderNew(arena);
            PathBuilderAddPolygon(b, pts, 4, false);
            AddShape(b, Background(RgbaHex(0x1d4ed8)));
        }

        // A ten-pointed star, filled with a gradient.
        {
            PathBuilder* b = PathBuilderNew(arena);
            const Point pts[10] = {{350, 200}, {370, 260}, {430, 260},
                                   {380, 300}, {400, 360}, {350, 320},
                                   {300, 360}, {320, 300}, {270, 260},
                                   {330, 260}};
            PathBuilderAddPolygon(b, pts, 10, true);
            AddShape(b, BackgroundLinear(180, ColorStopAt(RgbaHex(0xfacc15), 0.7f),
                                         ColorStopAt(RgbaHex(0xd56d0c), 1.f)));
        }

        // A wave band: curve_to, then a straight edge.
        {
            const float x = 450, y = 200, w = 200, h = 80;
            PathBuilder* b = PathBuilderNew(arena);
            PathBuilderMoveTo(b, Point{x, y + h});
            PathBuilderCurveTo(b, Point{x + h, y + 30}, Point{x, y + 30},
                               Point{x + h, y + 30});
            PathBuilderLineTo(b, Point{x + w - h, y + 30});
            PathBuilderCurveTo(b, Point{x + w, y + h}, Point{x + w, y + 30},
                               Point{x + w, y + h});
            PathBuilderLineTo(b, Point{x, y + h});
            AddShape(b, BackgroundLinear(180, ColorStopAt(RgbaHex(0x0000ff), 0.4f),
                                         ColorStopAt(RgbaHex(0xff0000), 1.f)));
        }

        // The pie chart: five wedges of a circle at (96, 96)-sized arcs.
        {
            const float r = 96;
            const Point pie = {775, 255};
            struct Seg {
                Point from, to;
                uint32_t color;
            };
            const Seg segs[5] = {
                {{871, 255}, {747, 163}, 0x1374e9},
                {{747, 163}, {679, 263}, 0xe13527},
                {{679, 263}, {754, 349}, 0x0751ce},
                {{754, 349}, {854, 310}, 0x209742},
                {{854, 310}, {871, 255}, 0xfbc10a},
            };
            for (const Seg& s : segs) {
                PathBuilder* b = PathBuilderNew(arena);
                PathBuilderMoveTo(b, s.from);
                PathBuilderArcTo(b, Point{r, r}, 0, false, false, s.to);
                PathBuilderLineTo(b, pie);
                PathBuilderClose(b);
                AddShape(b, Background(RgbaHex(s.color)));
            }
        }

        // The sine stroke: a stroke builder over 49 segments.
        {
            PathBuilder* b = PathBuilderNewStroke(arena, 1.f);
            // StrokeOptions { line_width: 1., line_join: Bevel } in Rust.
            PathBuilderStrokeStyle(b, LineCap::Butt, LineJoin::Bevel, 4.f);
            PathBuilderMoveTo(b, Point{40, 420});
            for (int i = 1; i < 50; i++) {
                float x = 40.f + (float)i * 10.f;
                float y = 420.f + sinf((float)i * 10.f) * 40.f;
                PathBuilderLineTo(b, Point{x, y});
            }
            AddShape(b, Background(RgbaHex(0x00ff00)));
        }
    }

    void Clear() {
        strokeCount = 0;
    }

    // A deterministic scribble: 30 strokes of 121 points, same seed as Rust's
    // stress_scribble.
    void StressScribble() {
        Clear();
        uint32_t state = 0x9E3779B9u;
        auto next = [&]() {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return (float)state / (float)0xFFFFFFFFu;
        };
        float tau = 6.2831853f;
        for (int s = 0; s < 30 && strokeCount < kMaxStrokes; s++) {
            float x = 40.f + next() * 860.f;
            float y = 80.f + next() * 440.f;
            float angle = next() * tau;
            PathBuilder* b = PathBuilderNewStroke(arena, 1.f);
            PathBuilderMoveTo(b, Point{x, y});
            for (int i = 0; i < 120; i++) {
                angle += (next() - 0.5f) * 1.2f;
                x += cosf(angle) * 12.f;
                y += sinf(angle) * 12.f;
                if (x < kMinX || x > kMaxX) {
                    angle = 3.1415927f - angle;
                    if (x < kMinX) x = kMinX;
                    if (x > kMaxX) x = kMaxX;
                }
                if (y < kMinY || y > kMaxY) {
                    angle = -angle;
                    if (y < kMinY) y = kMinY;
                    if (y > kMaxY) y = kMaxY;
                }
                PathBuilderLineTo(b, Point{x, y});
            }
            strokes[strokeCount++] = b;
        }
    }

    void StressGrid() {
        Clear();
        for (int i = 0; i < 55 && strokeCount < kMaxStrokes; i++) {
            float y = 80.f + (float)i * 8.f;
            PathBuilder* b = PathBuilderNewStroke(arena, 1.f);
            PathBuilderMoveTo(b, Point{kMinX, y});
            PathBuilderLineTo(b, Point{kMaxX, y});
            strokes[strokeCount++] = b;
        }
        for (int i = 0; i < 108 && strokeCount < kMaxStrokes; i++) {
            float x = 40.f + (float)i * 8.f;
            PathBuilder* b = PathBuilderNewStroke(arena, 1.f);
            PathBuilderMoveTo(b, Point{x, kMinY});
            PathBuilderLineTo(b, Point{x, kMaxY});
            strokes[strokeCount++] = b;
        }
    }

    // ── the canvas ────────────────────────────────────────────────────────

    static void Paint(PaintCtx* ctx, El* el, void* data) {
        auto* self = (PaintingExample*)data;
        if (!ctx || !self) {
            return;
        }
        // The quads first, then the shapes over them, as Rust paints.
        for (int i = 0; i < self->quadCount; i++) {
            const Quad& q = self->quads[i];
            CanvasFillRect(ctx, q.x, q.y, q.w, q.h, RgbaHex(0x000000));
        }
        for (int i = 0; i < self->shapeCount; i++) {
            PathBuilderPaint(ctx, self->shapes[i], self->shapeColor[i]);
        }
        for (int i = 0; i < self->strokeCount; i++) {
            // The dash toggle is the same for every freehand stroke.
            PathBuilderDash(self->strokes[i], self->dashed ? 4.f : 0.f,
                            self->dashed ? 2.f : 0.f);
            PathBuilderPaint(ctx, self->strokes[i],
                             Background(RgbaHex(0x000000)));
        }
        (void)el;
    }

    // ── the buttons ───────────────────────────────────────────────────────

    static void OnToggleDashed(PaintingExample* self, Ctx* cx,
                               const ClickEvent*) {
        self->dashed = !self->dashed;
        Notify(cx);
    }
    static void OnScribble(PaintingExample* self, Ctx* cx, const ClickEvent*) {
        self->StressScribble();
        Notify(cx);
    }
    static void OnGrid(PaintingExample* self, Ctx* cx, const ClickEvent*) {
        self->StressGrid();
        Notify(cx);
    }
    static void OnClear(PaintingExample* self, Ctx* cx, const ClickEvent*) {
        self->Clear();
        Notify(cx);
    }

    // ── drawing with the mouse ────────────────────────────────────────────

    static void OnDown(PaintingExample* self, Ctx* cx,
                       const MouseDownEvent* ev) {
        self->painting = true;
        self->start = Point{ev->x, ev->y};
        if (self->strokeCount < kMaxStrokes) {
            PathBuilder* b = PathBuilderNewStroke(self->arena, 1.f);
            PathBuilderMoveTo(b, self->start);
            self->strokes[self->strokeCount++] = b;
        }
        Notify(cx);
    }

    static void OnMove(PaintingExample* self, Ctx* cx,
                       const MouseMoveEvent* ev) {
        if (!self->painting || self->strokeCount == 0) {
            return;
        }
        Point pos = {ev->x, ev->y};
        // Holding shift draws a straight line: the longer axis wins.
        if (ev->modifiers.shift) {
            float dx = pos.x - self->start.x;
            float dy = pos.y - self->start.y;
            if (fabsf(dx) > fabsf(dy)) {
                pos.y = self->start.y;
            } else {
                pos.x = self->start.x;
            }
        }
        PathBuilderLineTo(self->strokes[self->strokeCount - 1], pos);
        Notify(cx);
    }

    static void OnUp(PaintingExample* self, Ctx*, const MouseUpEvent*) {
        self->painting = false;
    }

    static El* Button(Ctx* cx, const char* label, uint32_t kind) {
        El* b = Div(cx->a)
                    ->Id(Str(label))
                    ->Click((int)kind + 1)
                    ->PadX(12)
                    ->PadY(4)
                    ->Bg(RgbaHex(0x000000))
                    ->Fg(RgbaHex(0xffffff))
                    ->Radius(2)
                    ->Cursor(CursorKind::Pointer)
                    ->Child(TextEl(cx->a, Str(label)));
        if (kind == 1) {
            b->OnClick(Listen(cx, &OnToggleDashed));
        } else if (kind == 2) {
            b->OnClick(Listen(cx, &OnScribble));
        } else if (kind == 3) {
            b->OnClick(Listen(cx, &OnGrid));
        } else {
            b->OnClick(Listen(cx, &OnClear));
        }
        return b;
    }

    static El* Render(PaintingExample* self, Ctx* cx) {
        Arena* a = cx->a;
        El* buttons = Div(a)->FlexRow()->Gap(8);
        buttons->Child(Button(cx, self->dashed ? "Solid" : "Dashed", 1));
        buttons->Child(Button(cx, "Scribble", 2));
        buttons->Child(Button(cx, "Grid", 3));
        buttons->Child(Button(cx, "Clear", 4));

        El* canvas = CanvasEl(a, &Paint, self);
        canvas->SizeFull();

        // Rust's press region is the size_full box around the canvas, not the
        // padded page: the header and the buttons stay outside it.
        El* canvasWrap = Div(a)
                             ->SizeFull()
                             ->Child(canvas)
                             ->OnMouseDown(Listen(cx, &OnDown))
                             ->OnMouseMove(Listen(cx, &OnMove))
                             ->OnMouseUp(Listen(cx, &OnUp));

        return Div(a)
            ->Bg(RgbaHex(0xffffff))
            ->SizeFull()
            ->Pad(16)
            ->FlexCol()
            ->Child(Div(a)
                        ->FlexRow()
                        ->Gap(8)
                        ->JustifyBetween()
                        ->ItemsCenter()
                        ->Child(TextEl(a, StrL("Mouse down any point and drag "
                                               "to draw lines (Hold on shift "
                                               "key to draw straight lines)"))
                                    ->Wrap())
                        ->Child(buttons))
            ->Child(canvasWrap);
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    Entity<PaintingExample> view = EntityNew<PaintingExample>(app);
    PaintingExample* self = view.Get(app);
    self->arena = ArenaNew();
    self->Build();
    return AppRunView(StrL("painting"), 1024, 768, view.id, app, WinOpts{});
}
