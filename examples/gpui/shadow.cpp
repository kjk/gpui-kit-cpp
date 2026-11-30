/* gpui's shadow example, ported: zed-industries/zed,
   crates/gpui/examples/shadow.rs.

   The box-shadow matrix: the same drop shadow on a square, three corner
   radii and a circle; the tailwind scale from shadow_2xs to shadow_2xl;
   growing blur and spread radii; directional offsets; several shadows on one
   element; and the inset ones, down to a drop and an inset together.

   Rust:

       fn base()   { div().size_16().bg(white()).rounded_full().border_1()
                         .border_color(hsla(0., 0., 0., 0.1)) }
       fn square() { .. .bg(white()).border_1() .. }
       fn rounded_small/medium/large() { .. .rounded(px(4./8./12.)) .. }
       fn example(label, example) {
           div().flex().flex_col().justify_center().items_center()
               .w(relative(1. / 6.)).border_r_1().border_color(black())
               .child(div().flex().items_center().justify_center().flex_1()
                   .py_12().child(example))
               .child(div().w_full().border_t_1().border_color(black())
                   .p_1().flex().items_center().child(label))
       }
       .. example("Square", square().shadow(vec![BoxShadow::new(px(0.), px(8.),
               hsla(0., 0.5, 0.5, 0.3)).blur_radius(px(8.))]))

   `shadow_2xs` .. `shadow_2xl` are the same presets here, `shadow(vec![..])`
   is `Shadows`, and `rounded_full` is `Radius(kRadiusFull)`. The page is a
   scroll box, so the rows can be taller than the window and still be
   reached. */

#include "gpui.h"

using namespace gpui;

// hsla(h, s, l, a) in Rust's four floats.
static Rgba H(float hDeg, float s, float l, float a) {
    return RgbaHsla(hDeg / 360.f, s, l, a);
}

// hsla(0, 0, 0, a).
static Rgba BlackA(float a) { return H(0, 0, 0, a); }

// BoxShadow::new(x, y, colour).blur_radius(..).spread_radius(..).inset()
static BoxShadow ShadowOf(float x, float y, Rgba c, float blur = 0,
                          float spread = 0, bool inset = false) {
    BoxShadow s = {};
    s.x = x;
    s.y = y;
    s.blur = blur;
    s.spread = spread;
    s.color = c;
    s.inset = inset;
    return s;
}

struct ShadowExample {
    float scrollY = 0;

    static void OnScroll(ShadowExample* self, Ctx* cx, const ScrollEvent* ev) {
        self->scrollY = ev->offsetY;
        Notify(cx);
    }

    // The 64-DIP test shape, with whichever corner radius it takes.
    static El* Shape(Ctx* cx, float radius) {
        El* e = Div(cx->a)
                    ->W(64)
                    ->H(64)
                    ->Bg(RgbaHex(0xffffff))
                    ->Border(1, BlackA(0.1f));
        e->Radius(radius);
        return e;
    }

    static El* Base(Ctx* cx) { return Shape(cx, kRadiusFull); }
    static El* Square(Ctx* cx) { return Shape(cx, 0); }
    static El* RoundedSmall(Ctx* cx) { return Shape(cx, 4); }
    static El* RoundedMedium(Ctx* cx) { return Shape(cx, 8); }
    static El* RoundedLarge(Ctx* cx) { return Shape(cx, 12); }

    // fn example(label, example): one cell of the matrix.
    static El* Cell(Ctx* cx, Str label, El* sample) {
        return Div(cx->a)
            ->FlexCol()
            ->JustifyCenter()
            ->ItemsCenter()
            ->WFrac(1.f / 6.f)
            ->BorderR(1, BlackA(1.f))
            ->Child(Div(cx->a)
                        ->Flex()
                        ->ItemsCenter()
                        ->JustifyCenter()
                        ->Flex1()
                        ->PadY(48)
                        ->Child(sample))
            ->Child(Div(cx->a)
                        ->W(kFill)
                        ->BorderT(1, BlackA(1.f))
                        ->Pad(4)
                        ->Flex()
                        ->ItemsCenter()
                        ->Child(TextEl(cx->a, label)));
    }

    // One shadowed sample with a caption, at `ix` of six columns.
    static El* Sample(Ctx* cx, Str label, El* sample,
                      const BoxShadow* shadows, int count) {
        sample->Shadows(shadows, count);
        return Cell(cx, label, sample);
    }

    static El* Row(Ctx* cx) {
        return Div(cx->a)->FlexRow()->W(kFill)->BorderB(1, BlackA(1.f));
    }

    static El* ShapeRow(Ctx* cx) {
        El* row = Row(cx);
        Rgba teal = H(0, 0.5f, 0.5f, 0.3f);
        El* shapes[5] = {Square(cx), RoundedSmall(cx), RoundedMedium(cx),
                         RoundedLarge(cx), Base(cx)};
        const char* labels[5] = {"Square", "Rounded 4", "Rounded 8",
                                 "Rounded 16", "Circle"};
        for (int i = 0; i < 5; i++) {
            BoxShadow s = ShadowOf(0, 8, teal, 8);
            row->Child(Sample(cx, Str(labels[i]), shapes[i], &s, 1));
        }
        return row;
    }

    // The tailwind scale: None, then shadow_2xs .. shadow_2xl.
    static El* PresetRow(Ctx* cx) {
        El* row = Row(cx);
        const char* labels[8] = {"None",      "2X Small",    "Extra Small",
                                 "Small",     "Medium",      "Large",
                                 "Extra Large", "2X Large"};
        for (int i = 0; i < 8; i++) {
            El* sample = Base(cx);
            switch (i) {
                case 1: sample->Shadow2xs(); break;
                case 2: sample->ShadowXs(); break;
                case 3: sample->ShadowSm(); break;
                case 4: sample->ShadowMd(); break;
                case 5: sample->ShadowLg(); break;
                case 6: sample->ShadowXl(); break;
                case 7: sample->Shadow2xl(); break;
                default: break;
            }
            row->Child(Cell(cx, Str(labels[i]), sample));
        }
        return row;
    }

    // Growing blur radii, then growing spread radii, on the round shape.
    static El* RadiusRow(Ctx* cx, bool spread) {
        El* row = Row(cx);
        Rgba softBlack = BlackA(0.3f);
        const float radii[5] = {0, 2, 4, 8, 16};
        const char* labels[5] = {"0", "2", "4", "8", "16"};
        for (int i = 0; i < 5; i++) {
            El* sample = Base(cx);
            BoxShadow s = spread ? ShadowOf(0, 8, softBlack, 8, radii[i])
                                 : ShadowOf(0, 8, softBlack, radii[i]);
            Str caption = StrDup(cx->a,
                         Str(fmt("%s %s",
                                 Str(spread ? "Spread" : "Blur"),
                                 Str(labels[i]))));
            row->Child(Sample(cx, caption, sample, &s, 1));
        }
        return row;
    }

    // Spread on the square and on the large radius.
    static El* SpreadRow(Ctx* cx, bool square) {
        El* row = Row(cx);
        Rgba softBlack = BlackA(0.3f);
        const float radii[3] = {0, 8, 16};
        const char* labels[3] = {"0", "8", "16"};
        for (int i = 0; i < 3; i++) {
            El* sample = square ? Square(cx) : RoundedLarge(cx);
            BoxShadow s = ShadowOf(0, 8, softBlack, 8, radii[i]);
            Str caption = StrDup(cx->a,
                         Str(fmt("%s Spread %s",
                                 Str(square ? "Square" : "Rounded Large"),
                                 Str(labels[i]))));
            row->Child(Sample(cx, caption, sample, &s, 1));
        }
        return row;
    }

    // One shadow per direction, on the shape the caller names.
    static El* DirectionRow(Ctx* cx, int shape) {
        El* row = Row(cx);
        Rgba teal = H(0, 0.5f, 0.5f, 0.3f);
        const float xs[4] = {-8, 8, 0, 0};
        const float ys[4] = {0, 0, -8, 8};
        const char* dirs[4] = {"Left", "Right", "Top", "Bottom"};
        const char* names[3][4] = {
            {"Left", "Right", "Top", "Bottom"},
            {"Square Left", "Square Right", "Square Top", "Square Bottom"},
            {"Rounded Large Left", "Rounded Large Right",
             "Rounded Large Top", "Rounded Large Bottom"}};
        for (int i = 0; i < 4; i++) {
            El* sample = shape == 0   ? Base(cx)
                         : shape == 1 ? Square(cx)
                                      : RoundedLarge(cx);
            BoxShadow s = ShadowOf(xs[i], ys[i], teal, 8);
            row->Child(Sample(cx, Str(names[shape][i]), sample, &s, 1));
        }
        return row;
    }

    // Four coloured shadows at the four sides: shadow(vec![..]). The three
    // shapes are the three cells of one row.
    static El* MultipleRow(Ctx* cx) {
        El* row = Row(cx);
        const float xs[4] = {0, 12, 0, -12};
        const float ys[4] = {-12, 0, 12, 0};
        const float hues[4] = {0, 60, 120, 240};
        BoxShadow shadows[4];
        for (int i = 0; i < 4; i++) {
            shadows[i] = ShadowOf(xs[i], ys[i], H(hues[i], 1.f, 0.5f, 0.3f), 8,
                                  2);
        }
        row->Child(Sample(cx, StrL("Circle Multiple"), Base(cx), shadows, 4));
        row->Child(Sample(cx, StrL("Square Multiple"), Square(cx), shadows, 4));
        row->Child(Sample(cx, StrL("Rounded Large Multiple"),
                          RoundedLarge(cx), shadows, 4));
        return row;
    }

    // The inset shadows. Rust gives the drop + inset sample a row of its own.
    static El* InsetRow(Ctx* cx) {
        El* row = Row(cx);
        {
            El* sample = Base(cx);
            BoxShadow s = ShadowOf(0, 0, BlackA(0.5f), 12, 0, true);
            row->Child(Sample(cx, StrL("Inset basic"), sample, &s, 1));
        }
        {
            El* sample = Base(cx);
            BoxShadow s = ShadowOf(6, 6, BlackA(0.5f), 8, 0, true);
            row->Child(Sample(cx, StrL("Inset offset"), sample, &s, 1));
        }
        {
            El* sample = Base(cx);
            BoxShadow s = ShadowOf(0, 0, BlackA(0.5f), 4, 8, true);
            row->Child(Sample(cx, StrL("Inset spread"), sample, &s, 1));
        }
        {
            El* sample = RoundedLarge(cx);
            BoxShadow s = ShadowOf(0, 4, BlackA(0.5f), 10, 2, true);
            row->Child(Sample(cx, StrL("Inset rounded"), sample, &s, 1));
        }
        {
            El* sample = Square(cx);
            BoxShadow s = ShadowOf(0, 0, BlackA(0.6f), 0, 6, true);
            row->Child(Sample(cx, StrL("Inset sharp"), sample, &s, 1));
        }
        return row;
    }

    // A drop shadow and an inset shadow on the same element, alone in its row.
    static El* DropInsetRow(Ctx* cx) {
        El* row = Row(cx);
        El* sample = RoundedMedium(cx);
        BoxShadow s[2] = {ShadowOf(0, 8, BlackA(0.25f), 12),
                          ShadowOf(0, 2, BlackA(0.4f), 4, 0, true)};
        row->Child(Sample(cx, StrL("Drop + Inset"), sample, s, 2));
        return row;
    }

    static El* Render(ShadowExample* self, Ctx* cx) {
        Arena* a = cx->a;
        El* rows = Div(a)->FlexCol()->W(kFill);
        rows->Child(ShapeRow(cx));
        rows->Child(PresetRow(cx));
        rows->Child(RadiusRow(cx, false));
        rows->Child(RadiusRow(cx, true));
        rows->Child(SpreadRow(cx, true));
        rows->Child(SpreadRow(cx, false));
        for (int shape = 0; shape < 3; shape++) {
            rows->Child(DirectionRow(cx, shape));
        }
        rows->Child(MultipleRow(cx));
        rows->Child(InsetRow(cx));
        rows->Child(DropInsetRow(cx));
        return Div(a)
            ->Id(StrL("shadow-example"))
            ->ScrollY(self->scrollY)
            ->ScrollId(HashClickId(StrL("shadow-example")))
            ->OnScroll(Listen(cx, &OnScroll))
            ->Bg(RgbaHex(0xffffff))
            ->Fg(RgbaHex(0x000000))
            ->SizeFull()
            ->Font(12)
            ->Child(rows);
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    Entity<ShadowExample> view = EntityNew<ShadowExample>(app);
    return AppRunView(StrL("shadow"), 1000, 800, view.id, app, WinOpts{});
}
