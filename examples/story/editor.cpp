#include "Story.h"

#include <ctype.h>

// editor_preview.rs, the sample the Rust story loads into its editor.
static const char* kEditorCode =
    "use gpui_kit::{Context, IntoElement, ParentElement, Render, Styled, "
    "Window, div};\n"
    "use gpui_kit::component::{ActiveTheme, Icon, IconName, StyledExt, "
    "h_flex, progress::Progress, v_flex};\n"
    "\n"
    "pub struct ProjectOverview {\n"
    "    progress: f32,\n"
    "}\n"
    "\n"
    "impl ProjectOverview {\n"
    "    pub fn new() -> Self {\n"
    "        Self { progress: 72. }\n"
    "    }\n"
    "\n"
    "    fn metric(&self, label: &'static str, value: &'static str) -> impl "
    "IntoElement {\n"
    "        v_flex()\n"
    "            .gap_1()\n"
    "            .p_4()\n"
    "            .rounded(cx.theme().radius_lg)\n"
    "            .border_1()\n"
    "            .child(div().text_sm().child(label))\n"
    "            .child(div().text_2xl().font_semibold().child(value))\n"
    "    }\n"
    "}\n"
    "\n"
    "impl Render for ProjectOverview {\n"
    "    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl "
    "IntoElement {\n"
    "        v_flex()\n"
    "            .size_full()\n"
    "            .gap_5()\n"
    "            .p_6()\n"
    "            .child(\n"
    "                h_flex()\n"
    "                    .items_center()\n"
    "                    .justify_between()\n"
    "                    .child(\n"
    "                        v_flex()\n"
    "                            .gap_1()\n"
    "                            "
    ".child(div().text_2xl().font_semibold().child(\"Project overview\"))\n"
    "                            .child(div().text_sm().child(\"Everything is "
    "moving on schedule.\")),\n"
    "                    )\n"
    "                    .child(Icon::new(IconName::ChartNoAxesCombined)),\n"
    "            )\n"
    "            .child(\n"
    "                h_flex()\n"
    "                    .gap_3()\n"
    "                    .child(self.metric(\"Open tasks\", \"24\"))\n"
    "                    .child(self.metric(\"Completed\", \"86%\"))\n"
    "                    .child(self.metric(\"Contributors\", \"12\")),\n"
    "            )\n"
    "            .child(\n"
    "                v_flex()\n"
    "                    .gap_3()\n"
    "                    .p_4()\n"
    "                    .rounded(cx.theme().radius_lg)\n"
    "                    .bg(cx.theme().muted)\n"
    "                    .child(\n"
    "                        h_flex()\n"
    "                            .justify_between()\n"
    "                            .child(\"Release progress\")\n"
    "                            .child(format!(\"{}%\", self.progress)),\n"
    "                    )\n"
    "                    "
    ".child(Progress::new(\"release\").value(self.progress)),\n"
    "            )\n"
    "    }\n"
    "}\n";

// The decorations tab shows a short document instead, with four
// TextDecorations hung off it. Weight and slant are not among the things a
// span can change — every run of a line shares one shaped layout — so the
// bold and the italic Rust also asks for are not drawn; the colour, the wash
// and the wavy rule are. The last two paragraphs carry range decorations, a
// fill and a frame, which follow edits.
static const char* kDecorationText =
    "Decoration styles\n"
    "Color highlights important text.\n"
    "Italic adds emphasis.\n"
    "Underline marks review text.\n"
    "\n"
    "Fill: marks a tracked range.\n"
    "\n"
    "Frame: outlines a tracked range.\n"
    "\n"
    "Added: a line background and a gutter icon.\n"
    "Removed: asked again on every frame.\n"
    "Bookmark: a gutter icon alone.";

static void StoryLineBackgrounds(const InputState* editor, Selection rows,
                                 const App* app, Arena* a,
                                 ArenaVec<LineDecoration>* out, void*) {
    const Theme& theme = ThemeNow(app);
    for (int row = rows.start; row < rows.end; row++) {
        Str line = InputSliceLine(editor, row);
        if (StrStartsWith(line, StrL("Added:"))) {
            out->Append(
                a, LineDecoration::New(row)
                       .WithBackground(RgbaOpacity(theme.success, 0.12f))
                       .WithGutterIcon(StrL("icons/plus.svg"), theme.success));
        } else if (StrStartsWith(line, StrL("Removed:"))) {
            out->Append(
                a, LineDecoration::New(row)
                       .WithBackground(RgbaOpacity(theme.danger, 0.12f))
                       .WithGutterIcon(StrL("icons/minus.svg"), theme.danger));
        } else if (StrStartsWith(line, StrL("Bookmark:"))) {
            out->Append(a, LineDecoration::New(row).WithGutterIcon(
                               StrL("icons/star-fill.svg"), theme.info));
        }
    }
}

// EditorStory::FONT_FAMILIES and FONT_SIZES: what the Options menu offers.
static const char* const kFontFamilies[] = {"Menlo", "Consolas", "Monaco"};
static const float kFontSizes[] = {11, 13, 16, 20};

enum {
    EditorActReadonly = 3500,
    // + 0 for "Theme default", then + 1 + index into kFontFamilies.
    EditorActFamily = 3510,
    // + index into kFontSizes.
    EditorActSize = 3520,
    // + index into Prefix / Contains / Characters.
    EditorActHighlight = 3530,
};

// StoryCompletionHighlight. Words chosen so `fl` and `log` light different
// spans under each matcher.
enum class StoryCompletionHighlight : uint8_t {
    Prefix = 0,
    Contains,
    Characters,
};

static const char* kCompletionWords[] = {
    "flag", "profile", "file_loader", "fallback", "dialog_log", "catalog",
};

// Snippets, offered next to the words: their label and what they insert.
static const char* kCompletionSnippets[][2] = {
    {"clamp", "clamp(${1:value}, ${2:min}, ${3:max})"},
    {"for", "for ${1:item} in ${2:items} {\n\tprintln!(\"{$1}\");$0\n}"},
};

static bool StoryStartsWithIgnoreCase(Str label, Str query) {
    if (len(query) > len(label) || !label.s || !query.s) {
        return len(query) == 0;
    }
    for (int i = 0; i < len(query); i++) {
        unsigned char a = (unsigned char)label.s[i];
        unsigned char b = (unsigned char)query.s[i];
        if (a >= 'A' && a <= 'Z') {
            a = (unsigned char)(a + 32);
        }
        if (b >= 'A' && b <= 'Z') {
            b = (unsigned char)(b + 32);
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

static bool StoryHighlightMatches(StoryCompletionHighlight mode, Str query,
                                  Str label) {
    if (len(query) == 0) {
        return true;
    }
    if (mode == StoryCompletionHighlight::Prefix) {
        return StoryStartsWithIgnoreCase(label, query);
    }
    CompletionItem item = {};
    item.label = label;
    ByteRange range;
    CompletionHighlightFn fn = mode == StoryCompletionHighlight::Contains
                                   ? HighlightContains
                                   : HighlightCharacters;
    return fn(nullptr, query, &item, &range, 1) > 0;
}

static int StoryCompletions(void* data, Str, int, Str query,
                            const CompletionContext*, CompletionItem* out,
                            int cap) {
    StoryCompletionHighlight mode = data ? *(StoryCompletionHighlight*)data
                                         : StoryCompletionHighlight::Prefix;
    int n = 0;
    for (int i = 0; i < 6; i++) {
        Str label = Str(kCompletionWords[i]);
        if (!StoryHighlightMatches(mode, query, label)) {
            continue;
        }
        if (out && n < cap) {
            out[n] = {};
            out[n].label = label;
        }
        n++;
    }
    for (const auto& snippet : kCompletionSnippets) {
        Str label = Str(snippet[0]);
        if (!StoryHighlightMatches(mode, query, label)) {
            continue;
        }
        if (out && n < cap) {
            out[n] = {};
            out[n].label = label;
            out[n].insertText = Str(snippet[1]);
            out[n].insertTextFormat = InsertTextFormat::Snippet;
        }
        n++;
    }
    return n;
}

static CompletionTrigger StoryCompletionAlways(void*, Str, int, Str) {
    return CompletionTrigger::Open;
}

static CompletionHighlightFn StoryHighlightFn(StoryCompletionHighlight mode) {
    if (mode == StoryCompletionHighlight::Contains) {
        return HighlightContains;
    }
    if (mode == StoryCompletionHighlight::Characters) {
        return HighlightCharacters;
    }
    return HighlightPrefix;
}

static const char* kSignatureHelpText =
    "let value = clamp\nlet price = format_price\n";

// The functions the Signature Help tab knows: a label and its parameters,
// each with a line of documentation.
static const ParameterInformation kClampParameters[] = {
    {StrL("value: f32"), 0, -1, StrL("The number to restrict.")},
    {StrL("min: f32"), 0, -1, StrL("The lower bound.")},
    {StrL("max: f32"), 0, -1, StrL("The upper bound, at least `min`.")},
};
static const ParameterInformation kFormatPriceParameters[] = {
    {StrL("amount: f64"), 0, -1,
     StrL("The price in the currency's major unit.")},
    {StrL("currency: &str"), 0, -1, StrL("An ISO 4217 code, such as `USD`.")},
    {StrL("decimals: usize"), 0, -1, StrL("Digits after the decimal point.")},
};
static const struct {
    Str name;
    SignatureInformation signature;
} kStorySignatures[] = {
    {StrL("clamp"),
     {StrL("fn clamp(value: f32, min: f32, max: f32) -> f32"),
      {},
      kClampParameters,
      3}},
    {StrL("format_price"),
     {StrL("fn format_price(amount: f64, currency: &str, decimals: usize) -> "
           "String"),
      {},
      kFormatPriceParameters,
      3}},
};

// Answers for the caret inside the parentheses of a known function, with the
// argument the caret is in as the active parameter.
static bool StorySignatureHelp(void*, Arena*, Str text, int offset,
                               const SignatureHelpContext*,
                               SignatureHelp* out) {
    int depth = 0;
    int commas = 0;
    for (int ix = offset - 1; ix >= 0; ix--) {
        char ch = text.s[ix];
        if (ch == ')') {
            depth++;
        } else if (ch == '(' && depth > 0) {
            depth--;
        } else if (ch == '(') {
            Str before(text.s, ix);
            for (const auto& known : kStorySignatures) {
                int start = ix - len(known.name);
                if (!StrEndsWith(before, known.name) ||
                    (start > 0 && (text.s[start - 1] == '_' ||
                                   isalnum((uint8_t)text.s[start - 1])))) {
                    continue;
                }
                out->signatures = &known.signature;
                out->nSignatures = 1;
                out->activeParameter = commas;
                return true;
            }
            return false;
        } else if (ch == ',' && depth == 0) {
            commas++;
        }
    }
    return false;
}

static bool StorySignatureTrigger(void*, int, Str newText) {
    return StrEq(newText, StrL("(")) || StrEq(newText, StrL(","));
}

// Renames every word of the text that is the same as the one at the caret.
static bool StoryRename(void*, Arena*, Str text, int offset, Str newName,
                        Vec<TextEditItem>* edits, Str* error) {
    // It looks for the name on the UI thread, unlike a language server.
    if (len(text) > 10000) {
        *error = StrL("This text is too long to search.");
        return false;
    }
    Selection whole;
    if (!RopeExt::Of(newName).WordRange(0, &whole) || whole.start != 0 ||
        whole.end != len(newName)) {
        *error = StrL("A name has no spaces or symbols.");
        return false;
    }
    RopeExt rope = RopeExt::Of(text);
    Str name = rope.WordAt(offset);
    for (int at = 0; len(name) > 0 && at + len(name) <= len(text);) {
        int found = StrFind(Str(text.s + at, len(text) - at), name);
        if (found < 0) break;
        Selection word = {at + found, at + found + len(name)};
        Selection around;
        if (rope.WordRange(word.start, &around) && around.start == word.start &&
            around.end == word.end) {
            VecAppend(*edits, TextEditItem{word, newName});
        }
        at = word.end;
    }
    return true;
}

// Finds every use of the word at the caret. The one after `let`, `mut` or
// `fn` is where the name is written.
static void StoryHighlights(void*, Str text, int offset,
                            Vec<DocumentHighlight>* out) {
    // It answers on the main thread, so it leaves long texts alone.
    if (len(text) > 8 * 1024 || len(text) == 0) return;
    RopeExt rope = RopeExt::Of(text);
    // WordAt finds no word at the end of the text.
    Str name = rope.WordAt(std::min(offset, len(text) - 1));
    for (int at = 0; len(name) > 0 && at + len(name) <= len(text);) {
        int found = StrFind(Str(text.s + at, len(text) - at), name);
        if (found < 0) break;
        int start = at + found;
        at = start + len(name);
        Selection word;
        if (!rope.WordRange(start, &word)) continue;
        // Read a longer word once: it can contain the name many times.
        at = std::max(at, word.end);
        if (word.Len() != len(name)) continue;
        Str before = Str(text.s, word.start);
        bool isWrite = StrEndsWith(before, StrL("let ")) ||
                       StrEndsWith(before, StrL("mut ")) ||
                       StrEndsWith(before, StrL("fn "));
        VecAppend(*out, DocumentHighlight{
                            word, isWrite ? DocumentHighlightKind::Write
                                          : DocumentHighlightKind::Text});
    }
}

static void EditorStoryInitKeys() {
    static uint32_t bound = 0;
    if (bound == KeymapGeneration()) return;
    bound = KeymapGeneration();
    KeyBinding binding = {"f2", input::Rename(), "Input && mode == editor"};
    KeymapBind(&binding, 1);
}

struct EditorStory {
    int tab = 0;
    bool readOnly = false;
    // font_family: -1 is None, the theme's own monospace family; otherwise an
    // index into kFontFamilies.
    int fontFamily = -1;
    // font_size: theme.mono_font_size until the menu picks another.
    float fontSize = kMonoFontSize;
    StoryToolbarState toolbar;
    // One EditorState per tab, the way the Rust story keeps one per document.
    InputState code;
    InputState decorations;
    InputState completions;
    InputState signatureHelp;
    StoryCompletionHighlight completionHighlight =
        StoryCompletionHighlight::Prefix;
    // create_range_decorations_collection: geometry is a separate owner
    // from text styling. Both follow edits, including newlines inserted
    // before these ranges.
    RangeDecorationCollection rangeDecorations;
    LineDecorationCollection lineDecorations;
    // create_gutter_decorations_collection and the overview ruler. Kept so
    // the handles outlive the frame that created them.
    GutterDecorationCollection gutterDecorations;
    OverviewRulerDecorationCollection overviewDecorations;
    bool seeded = false;

    static El* Render(EditorStory* self, Ctx* cx);
};

static void SetEditorTab(EditorStory* self, Ctx* cx, const ClickEvent*,
                         int64_t ix) {
    self->tab = (int)ix;
    Notify(cx);
}
static void EditorAct(EditorStory* self, Ctx* cx, const ClickEvent*,
                      int64_t act) {
    if (act == EditorActReadonly) {
        self->readOnly = !self->readOnly;
    } else if (act >= EditorActSize && act < EditorActSize + 4) {
        self->fontSize = kFontSizes[act - EditorActSize];
    } else if (act >= EditorActFamily && act < EditorActFamily + 4) {
        self->fontFamily = (int)(act - EditorActFamily) - 1;
    } else if (act >= EditorActHighlight && act < EditorActHighlight + 3) {
        self->completionHighlight =
            (StoryCompletionHighlight)(act - EditorActHighlight);
        self->completions.completionHighlight
            .fn = StoryHighlightFn(self->completionHighlight);
        if (self->completions.completion.open) {
            CompletionItem items[8];
            int n = StoryCompletions(&self->completionHighlight, {}, 0,
                                     self->completions.completion.query,
                                     nullptr, items, 8);
            InputPresentCompletionItems(
                &self->completions, self->completions.completion.triggerStart,
                self->completions.completion.query, items, n);
        }
    }
    StoryToolbarApply(&self->toolbar, nullptr,
                      act >= EditorActReadonly ? ToolbarCloseAll : (int)act);
    Notify(cx);
}

El* EditorStory::Render(EditorStory* self, Ctx* cx) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    EditorStoryInitKeys();
    if (!self->seeded) {
        self->seeded = true;
        self->code.kind = InputKind::Editor;
        self->decorations.kind = InputKind::Editor;
        InputSetValue(&self->code, Str(kEditorCode));
        RenameProvider{nullptr, &StoryRename}.Install(&self->code);
        DocumentHighlightProvider{nullptr, &StoryHighlights}
            .Install(&self->code);
        InputSetValue(&self->decorations, Str(kDecorationText));
        self->lineDecorations = InputCreateLineDecorationsCollection(
            &self->decorations, {&StoryLineBackgrounds, nullptr, true});
        self->completions.kind = InputKind::Editor;
        self->completions.completionProvider = &StoryCompletions;
        self->completions.completionData = &self->completionHighlight;
        self->completions.completionTrigger = &StoryCompletionAlways;
        self->completions.completionHighlight.fn = HighlightPrefix;
        self->signatureHelp.kind = InputKind::Editor;
        InputSetValue(&self->signatureHelp, Str(kSignatureHelpText));
        SignatureHelpProvider{nullptr, &StorySignatureHelp,
                              &StorySignatureTrigger}
            .Install(&self->signatureHelp);
        Str text = Str(kDecorationText);
        Str fill = StrL("marks a tracked range.");
        Str frame = StrL("outlines a tracked range.");
        int fillStart = std::max(0, StrFind(text, fill));
        int frameStart = std::max(0, StrFind(text, frame));
        RangeDecoration ranges[2] = {
            RangeDecoration::New({fillStart, fillStart + len(fill)})
                .WithStyle(RangeDecorationStyle::Fill),
            RangeDecoration::New({frameStart, frameStart + len(frame)}),
        };
        self->rangeDecorations = InputCreateRangeDecorationsCollection(
            &self->decorations, ranges, 2);
        // Version-control marks: the Italic line modified, the Underline
        // line added, and a deletion at the start of the Fill line. The
        // gutter strip and the scrollbar track own the same ranges.
        int italicStart = std::max(0, StrFind(text, StrL("Italic")));
        int underlineStart = std::max(0, StrFind(text, StrL("Underline")));
        int underlineLineEnd =
            underlineStart + len(StrL("Underline marks review text.\n"));
        // The deleted mark sits where "Fill: " starts, an empty range.
        int deleted = fillStart - len(StrL("Fill: "));
        if (deleted < 0) {
            deleted = 0;
        }
        Rgba modified = component::HighlightStatusModified(cx->app);
        Rgba added = component::HighlightStatusCreated(cx->app);
        Rgba removed = component::HighlightStatusDeleted(cx->app);
        GutterDecoration gutters[3] = {
            GutterDecoration::New({italicStart, underlineStart})
                .WithColor(modified),
            GutterDecoration::New({underlineStart, underlineLineEnd})
                .WithColor(added),
            GutterDecoration::New({deleted, deleted}).WithColor(removed),
        };
        self->gutterDecorations = InputCreateGutterDecorationsCollection(
            &self->decorations, gutters, 3);
        auto rulerMark = [](Selection range, Rgba color) {
            return OverviewRulerDecoration::New(range)
                .WithLane(OverviewRulerLane::Left)
                .WithColor(RgbaOpacity(color, 0.6f));
        };
        OverviewRulerDecoration rulers[3] = {
            rulerMark({italicStart, underlineStart}, modified),
            rulerMark({underlineStart, underlineLineEnd}, added),
            rulerMark({deleted, deleted}, removed),
        };
        self->overviewDecorations =
            InputCreateOverviewRulerDecorationsCollection(&self->decorations,
                                                          rulers, 3);
    }
    self->code.readonly = self->readOnly;
    self->decorations.readonly = self->readOnly;
    self->completions.readonly = self->readOnly;
    self->signatureHelp.readonly = self->readOnly;
    // v_flex().size_full(): StoryContainerBody gives this page the pane's
    // height, and the editor takes what the tab row leaves.
    El* page = Div(a)->FlexCol()->Gap(12)->SizeFull();

    // The tab bar on the left, the Options menu on the right.
    El* head = Div(a)->FlexRow()->W(kFill)->ItemsCenter()->JustifyBetween();
    // TabBar::new(..).w(px(540)).underline(): four tabs, Code, Decorations,
    // Completions and Signature Help.
    head->Child(Div(a)->Child(component::Tabs::New(cx)
                                  ->W(540)
                                  ->Underline()
                                  ->Tab(StrL("Code"))
                                  ->Tab(StrL("Decorations"))
                                  ->Tab(StrL("Completions"))
                                  ->Tab(StrL("Signature Help"))
                                  ->Selected(self->tab)
                                  ->OnChange(Listen(cx, &SetEditorTab))
                                  ->IntoEl()));
    // render_toolbar: Readonly, then the families under a "Font family"
    // label and the sizes under "Font size".
    StoryToolbarOpt opts[16];
    int nOpts = 0;
    opts[nOpts++] = {"Readonly", self->readOnly, EditorActReadonly};
    opts[nOpts] = {"Font family", false, 0};
    opts[nOpts].sep = true;
    opts[nOpts++].heading = true;
    opts[nOpts++] = {"Theme default", self->fontFamily < 0, EditorActFamily};
    for (int i = 0; i < 3; i++) {
        opts[nOpts++] = {kFontFamilies[i], self->fontFamily == i,
                         EditorActFamily + 1 + i};
    }
    opts[nOpts] = {"Font size", false, 0};
    opts[nOpts].sep = true;
    opts[nOpts++].heading = true;
    static const char* const kSizeLabels[] = {"11px", "13px", "16px", "20px"};
    for (int i = 0; i < 4; i++) {
        opts[nOpts++] = {kSizeLabels[i], self->fontSize == kFontSizes[i],
                         EditorActSize + i};
    }
    static const char* const kHighlightLabels[] = {"Prefix", "Contains",
                                                   "Characters"};
    opts[nOpts] = {"Completion highlight", false, 0};
    opts[nOpts].sep = true;
    opts[nOpts++].heading = true;
    for (int i = 0; i < 3; i++) {
        opts[nOpts++] = {
            kHighlightLabels[i],
            (int)self->completionHighlight == i,
            EditorActHighlight + i,
        };
    }
    head->Child(StoryToolbarOptions(cx, self, opts, nOpts,
                                    Listen(cx, &EditorAct), false));
    page->Child(head);

    El* box = Div(a)->FlexCol()->W(kFill)->Flex1()->MinH(0);
    // The editor owns the box its rows scroll inside, so the caret can bring
    // the view with it; that box virtualizes its rows against a height it
    // has to know now, so it is the pane's less the header, title row and
    // tab row above it rather than the flex_1 Rust leaves to layout.
    // `.when_some(self.font_family, |this, family| this.font_family(family))`:
    // a family that is not installed draws in the platform's mono face.
    InputState* edited = &self->code;
    if (self->tab == 1) {
        edited = &self->decorations;
    } else if (self->tab == 2) {
        edited = &self->completions;
    } else if (self->tab == 3) {
        edited = &self->signatureHelp;
    }
    component::Editor* ed = component::Editor::New(cx, StrL("editor"), edited);
    float editorH = WindowSize(cx->win).dipH - 262;
    if (self->tab == 2) {
        // Label::new("Type fl or log to compare highlights, or for to insert a
        // snippet.").text_sm()
        box->Child(TextEl(a, StrL("Type fl or log to compare highlights, or "
                                  "for to insert a snippet."))
                       ->Font(14)
                       ->Fg(th.mutedFg));
        editorH -= 28.f;
    } else if (self->tab == 3) {
        box->Child(TextEl(a, StrL("Type ( after clamp or format_price, and a "
                                  "comma for the next argument."))
                       ->Font(14)
                       ->Fg(th.mutedFg));
        editorH -= 28.f;
    }
    ed->H(editorH)
        ->Font(self->fontSize)
        ->FontFamily(self->fontFamily >= 0
                         ? Str(kFontFamilies[self->fontFamily])
                         : Str{})
        ->ActiveLine()
        ->IndentGuides();
    if (self->tab == 0) {
        // The Rust tab is the code editor, which is where folding is on
        // upstream: a chevron in the gutter beside every brace block.
        ed->Language(StrL("rust"))->Folding();
    } else if (self->tab == 1) {
        ed->GutterStyle(component::GutterStyle{}
                            .WithGap(0.5f, true)
                            .WithLineNumberFontFamily(th.fontFamily)
                            .WithLineNumberFontSize(0.75f, true)
                            .WithLineNumberColor(th.mutedFg)
                            .WithActiveLineNumberColor(th.foreground));
        // create_decorations_collection: the four runs, found in the text by
        // the words they cover, as Rust finds them.
        Str text = Str(kDecorationText);
        static const Str kWords[4] = {StrL("Decoration styles"), StrL("Color"),
                                      StrL("Italic"), StrL("Underline")};
        auto* runs = (TextSpan*)Alloc(a, (int)sizeof(TextSpan) * 4);
        int n = 0;
        for (int i = 0; i < 4; i++) {
            int at = StrFind(text, kWords[i]);
            if (at < 0) {
                continue;
            }
            TextSpan& sp = runs[n];
            sp.lo = at;
            sp.hi = sp.lo + len(kWords[i]);
            sp.bg = Rgba8(0, 0, 0, 0);
            sp.underline = false;
            switch (i) {
                case 0:
                    sp.color = th.danger;
                    sp.bg = RgbaOpacity(th.warning, 0.2f);
                    break;
                case 1:
                    sp.color = th.success;
                    break;
                case 2:
                    sp.color = th.info;
                    break;
                default:
                    sp.color = th.warning;
                    sp.underline = true;
                    break;
            }
            n++;
        }
        ed->Decorations(runs, n);
    }
    box->Child(ed->IntoEl());
    page->Child(box);
    return page;
}

STORY_PAGE(StoryEditor, EditorStory);

// crates/story/src/stories/editor_diff_story.rs
struct EditorDiffStory {
    InputState panes[2];
    LineDecorationCollection decorations[2];
    StoryToolbarState toolbar;
    bool ready = false;
    bool mirrored = true;
    bool iconsBeforeNumbers = false;
    double lastY = 0;

    static void ChooseLayout(EditorDiffStory* self, Ctx* cx, const ClickEvent*,
                             int64_t value) {
        if (value == 2) {
            self->iconsBeforeNumbers = !self->iconsBeforeNumbers;
            const GutterColumn columns[] = {GutterColumn::FoldIcons,
                                            GutterColumn::Icons};
            for (InputState& pane : self->panes) {
                InputSetGutterOrder(&pane, columns,
                                    self->iconsBeforeNumbers ? 2 : 0, cx->app,
                                    cx->win);
            }
            Notify(cx);
            return;
        }
        self->mirrored = value != 0;
        UpdatePlacement(self, cx);
        Notify(cx);
    }

    static void UpdatePlacement(EditorDiffStory* self, Ctx* cx) {
        InputSetGutterSide(&self->panes[0],
                           self->mirrored ? Side::Right : Side::Left, cx->app,
                           cx->win);
        InputSetScrollbarPlacement(&self->panes[0],
                                   self->mirrored
                                       ? ScrollbarPlacement::BottomLeft
                                       : ScrollbarPlacement::BottomRight,
                                   cx->app, cx->win);
    }

    static void ChangedLines(const InputState* pane, Selection rows,
                             const App* app, Arena* a,
                             ArenaVec<LineDecoration>* out, void* data) {
        auto* self = (EditorDiffStory*)data;
        const Theme& theme = ThemeNow(app);
        bool removed = pane == &self->panes[0];
        Rgba color = removed ? theme.danger : theme.success;
        Str icon = removed ? StrL("icons/minus.svg") : StrL("icons/plus.svg");
        for (int row = rows.start; row < rows.end; row++) {
            if (!StrEq(InputSliceLine(&self->panes[0], row),
                       InputSliceLine(&self->panes[1], row))) {
                out->Append(a, LineDecoration::New(row)
                                   .WithBackground(RgbaOpacity(color, 0.12f))
                                   .WithGutterIcon(icon, color));
            }
        }
    }

    static El* Render(EditorDiffStory* self, Ctx* cx) {
        if (!self->ready) {
            self->ready = true;
            Str modified = StrReplaceAll(
                Str(kEditorCode), StrL("progress: 72."), StrL("progress: 84."));
            Str revised = StrReplaceAll(
                modified, StrL("Everything is moving on schedule."),
                StrL("One milestone needs attention before the release can go "
                     "ahead, and two reviews are still waiting on it."));
            StrFree(modified);
            modified =
                StrReplaceAll(revised, StrL(".gap_3()"), StrL(".gap_4()"));
            StrFree(revised);
            InputSetValue(&self->panes[0], Str(kEditorCode));
            InputSetValue(&self->panes[1], modified);
            StrFree(modified);
            for (int i = 0; i < 2; i++) {
                InputState* pane = &self->panes[i];
                pane->softWrap = false;
                pane->mode.lineNumber = true;
                InputSetScrollBounce(pane, false);
                self->decorations[i] = InputCreateLineDecorationsCollection(
                    pane, {&ChangedLines, self, true});
            }
            UpdatePlacement(self, cx);
        }
        double y = self->panes[0].scrollY != self->lastY
                       ? self->panes[0].scrollY
                       : self->panes[1].scrollY;
        self->panes[0].scrollY = self->panes[1].scrollY = self->lastY = y;
        Arena* a = cx->a;
        const Theme& theme = ThemeNow(cx->app);
        StoryToolbarOpt opts[] = {
            {"Gutter layout", false, 0, false, false, true},
            {"Both on left", !self->mirrored, 0},
            {"Facing center", self->mirrored, 1},
            {"Icons before line numbers", self->iconsBeforeNumbers, 2},
        };
        auto pane = [&](int i, Str label) {
            return Div(a)
                ->FlexCol()
                ->Flex1()
                ->MinW(0)
                ->H(kFill)
                ->Child(
                    Div(a)
                        ->PadX(12)
                        ->PadY(8)
                        ->BorderB(1, theme.border)
                        ->Child(TextEl(a, label)->Font(14)->Fg(theme.mutedFg)))
                ->Child(Div(a)->Flex1()->MinH(0)->Child(
                    component::Editor::New(cx, label, &self->panes[i])
                        ->Language(StrL("rust"))
                        ->Readonly(true)
                        ->Bordered(false)
                        ->Folding(true)
                        ->H(kFill)
                        ->IntoEl()));
        };
        return Div(a)
            ->SizeFull()
            ->FlexCol()
            ->Gap(12)
            ->Child(StoryToolbarOptions(cx, self, opts, 4,
                                        Listen(cx, &ChooseLayout), false))
            ->Child(Div(a)
                        ->FlexRow()
                        ->Flex1()
                        ->MinH(0)
                        ->W(kFill)
                        ->Border(1, theme.border)
                        ->Child(pane(0, StrL("Original · editor_preview.rs")))
                        ->Child(Div(a)->W(1)->H(kFill)->Bg(theme.border))
                        ->Child(pane(1, StrL("Modified · editor_preview.rs"))));
    }
};

STORY_PAGE(StoryEditorDiff, EditorDiffStory);
