/* crates/ui/src/label.rs: highlight ranges and styled-text rendering. */

#include "Test.h"

#include <math.h>

using namespace gpui::component;

static bool LabelColorEq(Rgba a, Rgba b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static Ctx LabelTestCx(App* app, Arena* a) {
    Ctx cx = {};
    cx.app = app;
    cx.a = a;
    return cx;
}

static void FullMatchesAreCaseInsensitiveAndOverlap() {
    App app = {};
    Arena* a = ArenaNew();
    Ctx cx = LabelTestCx(&app, a);
    Selection ranges[16] = {};

    Label* single = Label::New(&cx, StrL("Hello World"))
                        ->Highlights(StrL("WORLD"));
    int n = single->HighlightRanges(11, ranges, 16);
    utassert(n == 1);
    utassert(ranges[0].start == 6 && ranges[0].end == 11);

    Label* repeated = Label::New(&cx, StrL("Hello Hello Hello"))
                          ->Highlights(StrL("Hello"));
    n = repeated->HighlightRanges(17, ranges, 16);
    utassert(n == 3);
    utassert(ranges[0].start == 0 && ranges[0].end == 5);
    utassert(ranges[1].start == 6 && ranges[1].end == 11);
    utassert(ranges[2].start == 12 && ranges[2].end == 17);

    Label* overlapping = Label::New(&cx, StrL("aaaa"))->Highlights(StrL("aa"));
    n = overlapping->HighlightRanges(4, ranges, 16);
    utassert(n == 3);
    utassert(ranges[0].start == 0 && ranges[0].end == 2);
    utassert(ranges[1].start == 1 && ranges[1].end == 3);
    utassert(ranges[2].start == 2 && ranges[2].end == 4);

    Label* unicode = Label::New(&cx, StrL("你好世界，Hello World"))
                         ->Highlights(StrL("世界"));
    n = unicode->HighlightRanges(len(unicode->text), ranges, 16);
    utassert(n == 1);
    utassert(ranges[0].start == 6 && ranges[0].end == 12);

    ArenaDelete(a);
}

static void PrefixAndSecondaryRangesMatchRust() {
    App app = {};
    Arena* a = ArenaNew();
    Ctx cx = LabelTestCx(&app, a);
    Selection ranges[8] = {};

    HighlightsMatch prefix = HighlightsMatch::Prefix(StrL("hello"));
    utassert(prefix.IsPrefix());
    utassert(base::StrEq(prefix.AsStr(), StrL("hello")));
    utassert(!HighlightsMatch::Full(StrL("hello")).IsPrefix());

    Label* label = Label::New(&cx, StrL("Hello"))
                       ->Secondary(StrL("World"))
                       ->Highlights(prefix);
    Str full = label->FullText();
    utassert(base::StrEq(full, StrL("Hello World")));
    int n = label->HighlightRanges(len(full), ranges, 8);
    utassert(n == 3);
    utassert(ranges[0].start == 0 && ranges[0].end == 5);
    utassert(ranges[1].start == 5 && ranges[1].end == 11);
    utassert(ranges[2].start == 0 && ranges[2].end == 5);

    Label* noPrefix = Label::New(&cx, StrL("xyz Hello"))
                          ->Highlights(HighlightsMatch::Prefix(StrL("Hello")));
    utassert(noPrefix->HighlightRanges(9, ranges, 8) == 0);

    Label* across = Label::New(&cx, StrL("Hello"))
                        ->Secondary(StrL("World"))
                        ->Highlights(StrL("o W"));
    n = across->HighlightRanges(11, ranges, 8);
    utassert(n == 3);
    utassert(ranges[2].start == 4 && ranges[2].end == 7);

    ArenaDelete(a);
}

// label.rs highlights_use_byte_ranges_in_composed_unicode_text.
static void HighlightsUseByteRangesInComposedUnicodeText() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = LabelTestCx(&app, a);
    // The Rust fixture uses an accented letter, emoji and two Han characters.
    Str primary = StrL("\xc3\xa9\xf0\x9f\x99\x82");
    Str secondary = StrL("\xe4\xb8\x96\xe7\x95\x8c");
    Str query = StrL("\xf0\x9f\x99\x82 \xe4\xb8\x96");
    Str composed = StrL("\xc3\xa9\xf0\x9f\x99\x82 \xe4\xb8\x96\xe7\x95\x8c");
    auto* label =
        Label::New(&cx, primary)->Secondary(secondary)->Highlights(query);
    utassert(StrEq(label->FullText(), composed));

    Selection ranges[3] = {};
    utassert(label
                 ->HighlightRanges(len(composed), ranges, dimofi(ranges)) == 3);
    utassert(ranges[0].start == 0 && ranges[0].end == 6);
    utassert(ranges[1].start == 6 && ranges[1].end == 13);
    utassert(ranges[2].start == 2 && ranges[2].end == 10);

    El* styled = label->IntoEl()->first;
    utassert(styled && StrEq(styled->text, composed) && styled->nSpans == 2);
    if (styled && styled->nSpans == 2) {
        utassert(styled->spans[0].lo == 2 && styled->spans[0].hi == 10);
        utassert(styled->spans[1].lo == 10 && styled->spans[1].hi == 13);
    }

    label->Highlights(HighlightsMatch::Prefix(StrL("\xc3\x89")));
    utassert(label
                 ->HighlightRanges(len(composed), ranges, dimofi(ranges)) == 3);
    utassert(ranges[0].start == 0 && ranges[0].end == 6);
    utassert(ranges[1].start == 6 && ranges[1].end == 13);
    utassert(ranges[2].start == 0 && ranges[2].end == 2);

    label->Highlights(query)->Masked(true);
    El* masked = label->IntoEl()->first;
    Str bullets = StrL(
        "\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2"
        "\xe2\x80\xa2");
    utassert(masked && StrEq(masked->text, bullets) && masked->nSpans == 0);
    El* empty = Label::New(&cx, StrL(""))->Masked(true)->IntoEl()->first;
    utassert(empty && len(empty->text) == 0 && empty->nSpans == 0);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

// label.rs
// highlights_stay_on_character_boundaries_when_lowercasing_changes_length.
static void LowercaseHighlightsMapBackToWholeCharacters() {
    Arena* a = ArenaNew();
    Ctx cx = LabelTestCx(nullptr, a);
    Selection ranges[2] = {};
    auto* label = Label::New(&cx, StrL("\xc4\xb0stanbul"));
    for (bool prefix : {false, true}) {
        label->Highlights(StrL("i"), prefix);
        utassert(label->HighlightRanges(9, ranges, dimofi(ranges)) == 1);
        utassert(ranges[0].start == 0 && ranges[0].end == 2);
    }

    label = Label::New(&cx, StrL("\xe1\xba\x9ex"))->Highlights(StrL("x"));
    utassert(label->HighlightRanges(4, ranges, dimofi(ranges)) == 1);
    utassert(ranges[0].start == 3 && ranges[0].end == 4);

    label = Label::New(&cx, StrL("\xc4\xb0\xc4\xb0"))
                ->Highlights(StrL("\xc4\xb0"));
    utassert(label->HighlightRanges(4, ranges, dimofi(ranges)) == 2);
    utassert(ranges[0].start == 0 && ranges[0].end == 2);
    utassert(ranges[1].start == 2 && ranges[1].end == 4);
    ArenaDelete(a);
}

static void RenderUsesOneStyledRunAndRealBullets() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = LabelTestCx(&app, a);
    const Theme& th = ThemeNow(&app);

    Label* label = Label::New(&cx, StrL("Hello"))
                       ->Secondary(StrL("World"))
                       ->Highlights(StrL("o W"));
    El* root = label->IntoEl();
    El* styled = root->first;
    utassert(styled != nullptr);
    utassert(styled && styled->next == nullptr);
    utassert(styled && base::StrEq(styled->text, StrL("Hello World")));
    utassertnear(root->style.lineHeight, 1.25f);
    utassert(root->style.fontSize == 0);
    utassert(styled && styled->nSpans == 2);
    if (styled && styled->nSpans == 2) {
        utassert(styled->spans[0].lo == 4 && styled->spans[0].hi == 7);
        utassert(LabelColorEq(styled->spans[0].color, th.blue));
        utassert(styled->spans[1].lo == 7 && styled->spans[1].hi == 11);
        utassert(LabelColorEq(styled->spans[1].color, th.mutedFg));
    }

    El* overlap =
        Label::New(&cx, StrL("aaaa"))->Highlights(StrL("aa"))->IntoEl()->first;
    utassert(overlap && overlap->nSpans == 1);
    utassert(overlap && overlap->spans[0].lo == 0);
    utassert(overlap && overlap->spans[0].hi == 4);

    El* masked = Label::New(&cx, StrL("A中"))->Masked(true)->IntoEl()->first;
    utassert(masked != nullptr);
    utassert(masked && len(masked->text) == 6);
    utassert(masked && base::StrEq(masked->text, StrL("••")));

    TempStr longText = AllocStrTemp(80);
    for (int i = 0; i < 80; i++) {
        longText.s[i] = 'x';
    }
    El* longMasked = Label::New(&cx, longText)->Masked(true)->IntoEl()->first;
    utassert(longMasked && len(longMasked->text) == 240);

    AppGlobalClear(&app);
    ArenaDelete(a);
}

// masked_secondary_text_and_highlights_render: a masked label draws uniform
// bullets — no secondary tint and no match span, whose source byte offsets
// would land inside a bullet's three bytes.
static void MaskedSecondaryTextAndHighlightsRender() {
    App app = {};
    component::Init(&app);
    Arena* a = ArenaNew();
    Ctx cx = LabelTestCx(&app, a);
    const char* texts[][3] = {
        {"Hello", "World", nullptr},
        {"Hello", nullptr, "ell"},
        {"é🙂", "世界", "🙂 世"},
    };
    for (const auto& t : texts) {
        Label* label = Label::New(&cx, Str(t[0]))->Masked(true);
        if (t[1]) {
            label->Secondary(Str(t[1]));
        }
        if (t[2]) {
            label->Highlights(Str(t[2]));
        }
        El* styled = label->IntoEl()->first;
        utassert(styled && styled->nSpans == 0);
    }
    AppGlobalClear(&app);
    ArenaDelete(a);
}

// label.rs match_ranges_find_every_case_insensitive_occurrence.
static void MatchRangesFindEveryCaseInsensitiveOccurrence() {
    Vec<Selection> ranges;
    auto one = [&](Str text, Str query, int start, int end) {
        LabelMatchRanges(text, query, &ranges);
        utassert(len(ranges) == 1);
        if (len(ranges) == 1) {
            utassert(ranges[0].start == start && ranges[0].end == end);
        }
    };
    auto twice = [&](Str text, Str query, int first, int second) {
        LabelMatchRanges(text, query, &ranges);
        utassert(len(ranges) == 2);
        if (len(ranges) == 2) {
            utassert(ranges[0].start == first && ranges[0].end == second);
            utassert(ranges[1].start == second && ranges[1].end == second + 2);
        }
    };
    one(StrL("Rust"), StrL("ru"), 0, 2);
    twice(StrL("Banana"), StrL("AN"), 1, 3);
    twice(StrL("aaaa"), StrL("aa"), 0, 2);
    one(StrL("Caf\xc3\xa9 Cr\xc3\xa8me"), StrL("CR\xc3\x88"), 6, 10);
    one(StrL("\xc4\xb0stanbul"), StrL("i\xcc\x87s"), 0, 3);
    // Lowercasing expands İ, so `i` matches the whole character.
    one(StrL("\xc4\xb0stanbul"), StrL("i"), 0, 2);
    utassert(LabelQueryMatches(StrL("\xc4\xb0stanbul"), StrL("i")));
    // Σ at the end of a word lowercases to ς, so only ς matches there.
    one(StrL("\xce\x9f\xce\xa3"), StrL("\xcf\x82"), 2, 4);
    LabelMatchRanges(StrL("\xce\x9f\xce\xa3"), StrL("\xcf\x83"), &ranges);
    utassert(len(ranges) == 0);
    utassert(LabelQueryMatches(StrL("\xce\x9f\xce\xa3"), StrL("\xcf\x82")));
    utassert(!LabelQueryMatches(StrL("\xce\x9f\xce\xa3"), StrL("\xcf\x83")));
    LabelMatchRanges(StrL("Rust"), StrL("go"), &ranges);
    utassert(len(ranges) == 0);
    LabelMatchRanges(StrL("Rust"), StrL(""), &ranges);
    utassert(len(ranges) == 0);
    utassert(LabelQueryMatches(StrL("Caf\xc3\xa9"), StrL("CAF\xc3\x89")));
}

// label.rs render sets no width: in an items_center column the box is the
// text's own width, centered, rather than the column's (issue #2).
static Bounds gLabelBounds;
struct CenteredLabelView {
    static El* Render(CenteredLabelView*, Ctx* cx) {
        return Div(cx->a)->FlexCol()->SizeFull()->ItemsCenter()->Child(
            Label::New(cx, StrL("Hello, World!"))
                ->IntoEl()
                ->BoundsOut(&gLabelBounds));
    }
};

static void ALabelInACenteredColumnIsItsTextsWidth() {
    App* app = TestAppNew();
    component::Init(app);
    Window* win =
        TestWindowOpen(app, EntityNew<CenteredLabelView>(app), 400, 200);
    gLabelBounds = {};
    TestDraw(win);
    utassert(gLabelBounds.w > 0 && gLabelBounds.w < 200);
    utassert(fabsf(gLabelBounds.x + gLabelBounds.w * 0.5f - 200) <= 1);
    TestAppFree(app);
}

// window_selection.rs selectable_labels_share_a_selection_with_text_view,
// ordinary_labels_do_not_start_a_selection, and
// masked_labels_cannot_opt_into_selection.
struct LabelSelectionView {
    Entity<gpui::TextViewState> body;
    bool selectable = false;
    bool masked = false;

    static El* Render(LabelSelectionView* self, Ctx* cx) {
        auto row = [&](Str text, Str id) {
            Label* label = Label::New(cx, text)->Id(id);
            if (self->selectable) label->Selectable(true);
            if (self->masked) label->Masked(true);
            return Div(cx->a)->H(40)->Child(label->IntoEl());
        };
        return Div(cx->a)
            ->SizeFull()
            ->FlexCol()
            ->PadT(10)
            ->Child(row(StrL("Label before"), StrL("before")))
            ->Child(Div(cx->a)->H(40)->Child(
                gpui::TextView::New(cx, self->body)->Selectable()->IntoEl()))
            ->Child(row(StrL("Label after"), StrL("after")));
    }
};

static const TextHit* LabelHitText(Window* win, const char* text) {
    for (const TextHit& hit : win->paint.texts) {
        if (StrEq(hit.text, Str(text))) return &hit;
    }
    return nullptr;
}

static Str DragLabelSelection(bool selectable, bool masked) {
    App* app = TestAppNew();
    component::Init(app);
    auto view = EntityNew<LabelSelectionView>(app);
    LabelSelectionView* host = view.Get(app);
    host->body = gpui::TextViewState::Markdown(app, StrL("TextView body"));
    host->selectable = selectable;
    host->masked = masked;
    Window* win = TestWindowOpen(app, view, 360, 200);
    TestRunUntilParked(app);
    TestDraw(win);
    Point start = {4, 18};
    Point end = {300, 100};
    if (const TextHit* before = LabelHitText(win, "Label before")) {
        start = {before->bounds.x + 1, before->bounds.CenterY()};
    }
    if (const TextHit* after = LabelHitText(win, "Label after")) {
        end = {after->bounds.Right() - 1, after->bounds.CenterY()};
    }
    TestSimulateMouseDown(win, start);
    TestSimulateMouseMove(win, end, true);
    TestSimulateMouseUp(win, end);
    TestDraw(win);
    char buf[256];
    int n = WindowSelectionText(win, buf, (int)sizeof(buf));
    Str selected = StrDup(Str(buf, n));
    TestAppFree(app);
    return selected;
}

static void SelectableLabelsShareASelectionWithTextView() {
    Str selected = DragLabelSelection(true, false);
    // Upstream's participant copy ends in a newline and the joiner adds
    // another, so the body and the next label have a blank line between
    // them. Runs here already separate with one newline, the same join two
    // markdown paragraphs use.
    utassert(StrEq(selected, StrL("Label before\nTextView body\nLabel after")));
    StrFree(selected);

    Str plain = DragLabelSelection(false, false);
    utassert(len(plain) == 0);
    StrFree(plain);

    Str masked = DragLabelSelection(true, true);
    utassert(len(masked) == 0);
    StrFree(masked);
}

void TestLabel() {
    MatchRangesFindEveryCaseInsensitiveOccurrence();
    TestSuite("label");
    FullMatchesAreCaseInsensitiveAndOverlap();
    PrefixAndSecondaryRangesMatchRust();
    HighlightsUseByteRangesInComposedUnicodeText();
    LowercaseHighlightsMapBackToWholeCharacters();
    RenderUsesOneStyledRunAndRealBullets();
    MaskedSecondaryTextAndHighlightsRender();
    ALabelInACenteredColumnIsItsTextsWidth();
    SelectableLabelsShareASelectionWithTextView();
}
