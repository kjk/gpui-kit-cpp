#include "base/text.h"

#include "base/global_state.h"
#include "base/input_keys.h"
#include "base/layout_direction.h"
#include "base/scroll_bounce.h"
#include "base/scrollable_mask.h"
#include "base/scrollbar.h"
#include "base/text_format.h"
#include "base/text_selection.h"
#include "base/virtual_list.h"
#include "gpui/bidi.h"
#include "gpui/image.h"
#include "gpui/keymap.h"
#include "gpui/paint.h"
#include "markdown/markdown.h"
#include "unicode-linebreak/unicode_linebreak.h"

namespace gpui {

void TextViewInitKeys() {
    static uint32_t bound = 0;
    if (bound == KeymapGeneration()) return;
    bound = KeymapGeneration();
    const char* context = "TextView";
    if (base::PlatSecondaryIsCommand()) {
        KeyBinding bindings[] = {
            {"cmd-c", input::Copy(), context},
            {"cmd-a", input::SelectAll(), context},
        };
        KeymapBind(bindings, (int)(sizeof(bindings) / sizeof(bindings[0])));
    } else {
        KeyBinding bindings[] = {
            {"ctrl-c", input::Copy(), context},
            {"ctrl-a", input::SelectAll(), context},
        };
        KeymapBind(bindings, (int)(sizeof(bindings) / sizeof(bindings[0])));
    }
}

TextMark& TextMark::Bold() {
    bold = true;
    return *this;
}
TextMark& TextMark::Italic() {
    italic = true;
    return *this;
}
TextMark& TextMark::Strikethrough() {
    strikethrough = true;
    return *this;
}
TextMark& TextMark::Underline() {
    underline = true;
    return *this;
}
TextMark& TextMark::Code() {
    code = true;
    return *this;
}
TextMark& TextMark::Highlight(Rgba color) {
    highlight = color;
    hasHighlight = true;
    return *this;
}
TextMark& TextMark::Link(LinkMark value) {
    link = value;
    hasLink = true;
    return *this;
}
TextMark& TextMark::Superscript() {
    script = TextScript::Super;
    return *this;
}
TextMark& TextMark::Subscript() {
    script = TextScript::Sub;
    return *this;
}
void TextMark::Merge(const TextMark& other) {
    bold |= other.bold;
    italic |= other.italic;
    strikethrough |= other.strikethrough;
    underline |= other.underline;
    code |= other.code;
    if (script == TextScript::None) script = other.script;
    if (other.hasHighlight) {
        highlight = other.highlight;
        hasHighlight = true;
    }
    if (other.hasLink) {
        link = other.link;
        hasLink = true;
    }
}

Str ImageNode::Title(Arena* a) const {
    return StrDup(a, title.s ? title : alt);
}

Str MarkdownParseContext::Value(const markdown::Node* node,
                                markdown::NodeStrKind kind) const {
    return arena && node ? markdown::NodeGetStr(arena, node, kind) : Str{};
}

Str MarkdownParseContext::NodeSource(const markdown::Node* node) const {
    int32_t start = 0;
    int32_t end = 0;
    if (!markdown::NodePosition(positions, node, &start, &end)) {
        return {};
    }
    start -= offset;
    end -= offset;
    if (start < 0 || end < start || end > len(source)) {
        return {};
    }
    return Str((char*)source.s + start, end - start);
}

Str MarkdownParseContext::Copy(Str value) const {
    return arena ? StrDup(arena, value) : Str{};
}

MarkdownNode MarkdownNode::New(Str value, void* payload) {
    MarkdownNode out;
    out.name = value;
    out.data = payload;
    return out;
}

MarkdownNode& MarkdownNode::Text(Str value) {
    text = value;
    textSet = true;
    return *this;
}

MarkdownNode& MarkdownNode::Markdown(Str value) {
    markdown = value;
    return *this;
}

Str MarkdownNode::ToMarkdown() const {
    return len(markdown) > 0 ? markdown : text;
}

static uint64_t gMarkdownExtensionsRevision = 1;

static uint64_t NextMarkdownExtensionsRevision() {
    uint64_t out = gMarkdownExtensionsRevision++;
    if (gMarkdownExtensionsRevision == 0) {
        gMarkdownExtensionsRevision = 1;
    }
    return out;
}

MarkdownExtensions& MarkdownExtensions::ParserRevision(uint64_t value) {
    parserRevision = value;
    revision = NextMarkdownExtensionsRevision();
    return *this;
}

MarkdownExtensions& MarkdownExtensions::Mdx() {
    enableMdx = true;
    revision = NextMarkdownExtensionsRevision();
    return *this;
}

MarkdownExtensions& MarkdownExtensions::Frontmatter() {
    enableFrontmatter = true;
    revision = NextMarkdownExtensionsRevision();
    return *this;
}

MarkdownExtensions& MarkdownExtensions::RawHtml(bool enabled) {
    disableRawHtml = !enabled;
    revision = NextMarkdownExtensionsRevision();
    return *this;
}

MarkdownExtensions& MarkdownExtensions::BlockParser(Arena* a,
                                                    MarkdownBlockParserFn fn,
                                                    void* data) {
    if (fn) {
        blockParsers.Append(a, {fn, data});
        revision = NextMarkdownExtensionsRevision();
    }
    return *this;
}

MarkdownExtensions& MarkdownExtensions::BlockRenderer(Arena* a, Str name,
                                                      MarkdownBlockRenderFn fn,
                                                      void* data) {
    if (fn) {
        // HashMap::insert replaces a renderer registered for the same name.
        for (int i = 0; i < len(blockRenderers); i++) {
            if (base::StrEq(blockRenderers[i].name, name)) {
                blockRenderers[i] = {name, fn, data};
                revision = NextMarkdownExtensionsRevision();
                return *this;
            }
        }
        blockRenderers.Append(a, {name, fn, data});
        revision = NextMarkdownExtensionsRevision();
    }
    return *this;
}

MarkdownExtensions& MarkdownExtensions::Plugin(Arena* a,
                                               const MarkdownPlugin& plugin) {
    if (plugin.isBlock && plugin.parse && plugin.render) {
        BlockParser(a, plugin.parse, plugin.data);
        BlockRenderer(a, plugin.name, plugin.render, plugin.data);
    } else if (!plugin.isBlock && plugin.parse &&
               (plugin.render || plugin.renderInline)) {
        inlineParsers.Append(a, {plugin.parse, plugin.data});
        inlineRenderers.Append(
            a, {plugin.name, plugin.render, plugin.renderInline, plugin.data});
        revision = NextMarkdownExtensionsRevision();
    }
    return *this;
}

bool MarkdownExtensions::HasSameParserConfiguration(
    const MarkdownExtensions& other) const {
    if (parserRevision != other.parserRevision ||
        enableMdx != other.enableMdx ||
        enableFrontmatter != other.enableFrontmatter ||
        disableRawHtml != other.disableRawHtml ||
        len(blockParsers) != len(other.blockParsers) ||
        len(blockRenderers) != len(other.blockRenderers) ||
        len(inlineParsers) != len(other.inlineParsers) ||
        len(inlineRenderers) != len(other.inlineRenderers) ||
        len(blockSurfaces) != len(other.blockSurfaces)) {
        return false;
    }
    // A Rust parser's TypeId is its function here.
    if (parserRevision == 0) {
        for (int i = 0; i < len(blockParsers); i++) {
            if (blockParsers[i].fn != other.blockParsers[i].fn) return false;
        }
        for (int i = 0; i < len(inlineParsers); i++) {
            if (inlineParsers[i].fn != other.inlineParsers[i].fn) return false;
        }
    }
    // Rust compares the renderer map's keys; the order they were registered
    // in is not part of the parser's shape.
    for (int i = 0; i < len(blockRenderers); i++) {
        if (!other.Renderer(blockRenderers[i].name)) {
            return false;
        }
    }
    for (int i = 0; i < len(inlineRenderers); i++) {
        if (!other.InlineRenderer(inlineRenderers[i].name)) {
            return false;
        }
    }
    // has_same_parser_configuration also requires the surface-name sets to
    // match. The callbacks are not part of the parse.
    for (int i = 0; i < len(blockSurfaces); i++) {
        if (!other.BlockSurfaceOf(blockSurfaces[i].name)) {
            return false;
        }
    }
    return true;
}

uint64_t MarkdownExtensions::ParserFingerprint() const {
    uint64_t h = enableMdx ? 0x9e3779b97f4a7c15ull : 0xcbf29ce484222325ull;
    h = h * 1099511628211ull + (enableFrontmatter ? 1ull : 0ull);
    h = h * 1099511628211ull + (disableRawHtml ? 1ull : 0ull);
    h = h * 1099511628211ull + parserRevision;
    h = h * 1099511628211ull + (uint64_t)len(blockParsers);
    h = h * 1099511628211ull + (uint64_t)len(blockRenderers);
    h = h * 1099511628211ull + (uint64_t)len(inlineParsers);
    h = h * 1099511628211ull + (uint64_t)len(inlineRenderers);
    h = h * 1099511628211ull + (uint64_t)len(blockSurfaces);
    if (parserRevision == 0) {
        for (int i = 0; i < len(blockParsers); i++) {
            h = h * 1099511628211ull + (uint64_t)(uintptr_t)blockParsers[i].fn;
        }
        for (int i = 0; i < len(inlineParsers); i++) {
            h = h * 1099511628211ull + (uint64_t)(uintptr_t)inlineParsers[i].fn;
        }
    }
    // Name by name, and order-independent, so a renderer table rebuilt in a
    // different order is still the same parser configuration.
    uint64_t names = 0;
    for (int i = 0; i < len(blockRenderers); i++) {
        Str name = blockRenderers[i].name;
        names += Fnv1a64(kFnv1aBasis64, name.s, (size_t)len(name));
    }
    for (int i = 0; i < len(inlineRenderers); i++) {
        Str name = inlineRenderers[i].name;
        names += Fnv1a64(kFnv1aBasis64, name.s, (size_t)len(name));
    }
    for (int i = 0; i < len(blockSurfaces); i++) {
        Str name = blockSurfaces[i].name;
        names += Fnv1a64(kFnv1aBasis64, name.s, (size_t)len(name));
    }
    return h * 1099511628211ull + names;
}

static bool AsciiEqFold(Str a, Str b) {
    if (len(a) != len(b)) {
        return false;
    }
    for (int i = 0; i < len(a); i++) {
        unsigned char ca = (unsigned char)a.s[i];
        unsigned char cb = (unsigned char)b.s[i];
        if (ca >= 'A' && ca <= 'Z') {
            ca = (unsigned char)(ca - 'A' + 'a');
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (unsigned char)(cb - 'A' + 'a');
        }
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

static Str AsciiLowerDup(Arena* a, Str name) {
    bool upper = false;
    for (int i = 0; i < len(name); i++) {
        unsigned char c = (unsigned char)name.s[i];
        if (c >= 'A' && c <= 'Z') {
            upper = true;
            break;
        }
    }
    if (!upper || !a) {
        return name;
    }
    char* buf = (char*)Alloc(a, len(name) + 1);
    if (!buf) {
        return name;
    }
    for (int i = 0; i < len(name); i++) {
        unsigned char c = (unsigned char)name.s[i];
        buf[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : (char)c;
    }
    buf[len(name)] = 0;
    return Str(buf, len(name));
}

MarkdownExtensions& MarkdownExtensions::BlockSurface(Arena* a, Str name,
                                                     MarkdownBlockSurfaceFn fn,
                                                     void* data) {
    if (fn && len(name) > 0) {
        Str key = AsciiLowerDup(a, name);
        for (int i = 0; i < len(blockSurfaces); i++) {
            if (base::StrEq(blockSurfaces[i].name, key)) {
                blockSurfaces[i] = {key, fn, data};
                revision = NextMarkdownExtensionsRevision();
                return *this;
            }
        }
        blockSurfaces.Append(a, {key, fn, data});
        revision = NextMarkdownExtensionsRevision();
    }
    return *this;
}

Str MarkdownExtensions::BlockSurfaceName(Str written) const {
    for (int i = 0; i < len(blockSurfaces); i++) {
        if (AsciiEqFold(blockSurfaces[i].name, written)) {
            return blockSurfaces[i].name;
        }
    }
    return {};
}

const MarkdownBlockSurface* MarkdownExtensions::BlockSurfaceOf(Str name) const {
    for (int i = 0; i < len(blockSurfaces); i++) {
        if (base::StrEq(blockSurfaces[i].name, name)) {
            return &blockSurfaces[i];
        }
    }
    return nullptr;
}

El* MarkdownExtensions::RenderBlockSurface(Str name, Ctx* cx) const {
    const MarkdownBlockSurface* surface = BlockSurfaceOf(name);
    if (!surface || !surface->fn) {
        return nullptr;
    }
    return surface->fn(cx, surface->data);
}

const MarkdownBlockRenderer* MarkdownExtensions::Renderer(Str name) const {
    for (int i = 0; i < len(blockRenderers); i++) {
        if (base::StrEq(blockRenderers[i].name, name)) {
            return &blockRenderers[i];
        }
    }
    return nullptr;
}

const MarkdownInlineRenderer* MarkdownExtensions::InlineRenderer(
    Str name) const {
    for (int i = 0; i < len(inlineRenderers); i++) {
        if (base::StrEq(inlineRenderers[i].name, name)) {
            return &inlineRenderers[i];
        }
    }
    return nullptr;
}

TextView* TextViewPlugin::Setup(TextView* view) const {
    return setup ? setup(view, data) : view;
}

CodeBlock CodeBlock::FromCode(Str code, Str lang) {
    CodeBlock out;
    out.code = code;
    out.lang = lang;
    return out;
}

TextViewDefaults& TextViewDefaults::WithStyle(const TextViewStyle& value) {
    style = value;
    hasStyle = true;
    return *this;
}

TextViewDefaults& TextViewDefaults::WithCodeBlockHighlighter(
    CodeBlockHighlighterFn fn, void* data) {
    codeBlockHighlighter = fn;
    codeBlockHighlighterData = data;
    return *this;
}

TextViewDefaults& TextViewDefaults::WithInheritTextColor(bool inherit) {
    inheritTextColor = inherit;
    return *this;
}

void TextViewDefaults::Install(App* app) const {
    if (TextViewDefaults* slot = AppGlobalEnsure<TextViewDefaults>(app)) {
        *slot = *this;
    }
}

TextViewDefaults TextViewDefaults::Global(const App* app) {
    const TextViewDefaults* installed = AppGlobalGet<TextViewDefaults>(app);
    return installed ? *installed : TextViewDefaults{};
}

TextViewStyle TextViewStyle::FromColors(const ColorTokens& colors,
                                        bool isDarkValue) {
    // Rich text needs a handful of roles the palette does not name directly —
    // a code background, a link colour — so they are mapped here once instead
    // of at every call site.
    TextViewStyle out;
    out.foreground = colors.foreground;
    out.mutedForeground = colors.mutedForeground;
    out.link = colors.primary;
    out.selection = colors.selection;
    out.codeBackground = colors.accent;
    out.border = colors.border;
    out.isDark = isDarkValue;
    return out;
}

TextViewStyle TextViewStyle::FromTheme(const base_theme::Theme& theme) {
    return FromColors(theme.tokens.colors,
                      theme.appearance == base_theme::ThemeAppearance::Dark);
}

TextViewStyle TextViewStyle::Default() {
    return FromColors(ColorTokens::Light(), false);
}

Rgba TextViewStyle::InlineCodeBackground() const {
    if ((inlineCodeFields & StyleFieldBg) && inlineCode.bg.color.a) {
        return inlineCode.bg.color;
    }
    return codeBackground;
}

uint32_t TextViewStyle::Heading(uint8_t level, gpui::Style* out) const {
    *out = {};
    return heading ? heading(level, out, headingData) : 0;
}

TextViewStyle& TextViewStyle::WithForeground(Rgba value) {
    foreground = value;
    return *this;
}

TextViewStyle& TextViewStyle::WithMutedForeground(Rgba value) {
    mutedForeground = value;
    return *this;
}

TextViewStyle& TextViewStyle::WithLink(Rgba value) {
    link = value;
    return *this;
}

TextViewStyle& TextViewStyle::WithLinkHover(Rgba value) {
    linkHover = value;
    hasLinkHover = true;
    return *this;
}

TextViewStyle& TextViewStyle::WithSelection(Rgba value) {
    selection = value;
    return *this;
}

TextViewStyle& TextViewStyle::WithCodeBackground(Rgba value) {
    codeBackground = value;
    return *this;
}

TextViewStyle& TextViewStyle::WithBorder(Rgba value) {
    border = value;
    return *this;
}

TextViewStyle& TextViewStyle::WithParagraphGap(float gap) {
    paragraphGap = gap;
    return *this;
}

TextViewStyle& TextViewStyle::WithHeading(HeadingStyleFn fn, void* data) {
    heading = fn;
    headingData = data;
    return *this;
}

TextViewStyle& TextViewStyle::WithCodeBlock(const gpui::Style& value,
                                            uint32_t fields) {
    codeBlock = value;
    codeBlockFields = fields;
    return *this;
}

TextViewStyle& TextViewStyle::WithTable(const gpui::Style& value,
                                        uint32_t fields) {
    table = value;
    tableFields = fields;
    return *this;
}

TextViewStyle& TextViewStyle::WithTableHead(const gpui::Style& value,
                                            uint32_t fields) {
    tableHead = value;
    tableHeadFields = fields;
    return *this;
}

TextViewStyle& TextViewStyle::WithTableCell(const gpui::Style& value,
                                            uint32_t fields) {
    tableCell = value;
    tableCellFields = fields;
    return *this;
}

TextViewStyle& TextViewStyle::WithInlineCode(const gpui::Style& value,
                                             uint32_t fields) {
    inlineCode = value;
    inlineCodeFields = fields;
    return *this;
}

// Drop a font size that cannot replace the inherited one, and that would
// make retained style equality fail every frame (NaN is never equal).
static gpui::Style NormalizeInlineCodeStyle(gpui::Style style,
                                            uint32_t* fields) {
    if (fields && (*fields & StyleFieldFontSize)) {
        float size = style.fontSize;
        // NaN is not equal to itself. +inf is larger than any font.
        if (!(size > 0.f) || size > 1.0e20f || size != size) {
            *fields &= ~StyleFieldFontSize;
        }
    }
    return style;
}

TextViewStyle& TextViewStyle::WithInlineCodeStyle(const gpui::Style& value,
                                                  uint32_t fields) {
    uint32_t kept = fields;
    inlineCodeStyle = NormalizeInlineCodeStyle(value, &kept);
    inlineCodeStyleFields = kept;
    return *this;
}

TextViewStyle& TextViewStyle::WithListStyle(const gpui::Style& value,
                                            uint32_t fields) {
    listStyle = value;
    listStyleFields = fields;
    return *this;
}

TextViewStyle& TextViewStyle::WithBlockquoteStyle(const gpui::Style& value,
                                                  uint32_t fields) {
    blockquoteStyle = value;
    blockquoteStyleFields = fields;
    return *this;
}

TextViewStyle& TextViewStyle::WithBlockStyle(Str name, const gpui::Style& value,
                                             uint32_t fields) {
    for (int i = 0; i < blockStyleCount; i++) {
        if (StrEq(blockStyles[i].name, name)) {
            blockStyles[i].style = value;
            blockStyles[i].fields = fields;
            return *this;
        }
    }
    if (blockStyleCount < 8 && len(name) > 0) {
        blockStyles[blockStyleCount].name = name;
        blockStyles[blockStyleCount].style = value;
        blockStyles[blockStyleCount].fields = fields;
        blockStyleCount++;
    }
    return *this;
}

bool TextViewStyle::BlockStyle(Str name, gpui::Style* out,
                               uint32_t* fields) const {
    for (int i = 0; i < blockStyleCount; i++) {
        if (!StrEq(blockStyles[i].name, name)) {
            continue;
        }
        if (out) {
            *out = blockStyles[i].style;
        }
        if (fields) {
            *fields = blockStyles[i].fields;
        }
        return true;
    }
    return false;
}

TextViewStyle& TextViewStyle::WithDark(bool value) {
    isDark = value;
    return *this;
}

TextViewStyle& TextViewStyle::WithStrong(const HighlightStyle& value) {
    strong = value;
    return *this;
}

static bool HighlightStrokeEq(const HighlightStroke& a,
                              const HighlightStroke& b) {
    return a.thickness == b.thickness && a.hasColor == b.hasColor &&
           (!a.hasColor || RgbaEq(a.color, b.color));
}

static bool HighlightStyleEq(const HighlightStyle& a, const HighlightStyle& b) {
    return a.hasColor == b.hasColor &&
           (!a.hasColor || RgbaEq(a.color, b.color)) &&
           RgbaEq(a.background, b.background) &&
           HighlightStrokeEq(a.underline, b.underline) &&
           HighlightStrokeEq(a.strike, b.strike) && a.weight == b.weight &&
           a.fontStyle == b.fontStyle && a.fade == b.fade && a.wavy == b.wavy;
}

// HighlightStyle::highlight, over a run that has only its weight: `strong`
// layered over bold.
static HighlightStyle StrongRunStyle(const HighlightStyle& strong,
                                     FontWeight weight) {
    HighlightStyle style = strong;
    if (style.weight == FontWeight{}) style.weight = weight;
    return style;
}

TextViewStyle& TextViewStyle::WithTableRowHover(Rgba color) {
    tableRowHover = color;
    hasTableRowHover = true;
    return *this;
}

static bool TextRgbaEq(Rgba a, Rgba b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

// The perceptual (Oklab) lightness of `color`, from 0 (black) to 1 (white).
static float OklabLightness(Rgba color) {
    auto linear = [](float c) {
        return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
    };
    float r = linear((float)color.r / 255.f);
    float g = linear((float)color.g / 255.f);
    float b = linear((float)color.b / 255.f);
    float l = cbrtf(0.41222146f * r + 0.53633255f * g + 0.051445995f * b);
    float m = cbrtf(0.2119035f * r + 0.6806995f * g + 0.10739696f * b);
    float s = cbrtf(0.08830246f * r + 0.28171885f * g + 0.6299787f * b);
    return 0.21045426f * l + 0.7936178f * m - 0.004072047f * s;
}

bool TextViewStyle::IsInvertedBy(Rgba color) const {
    // INVERTED_LIGHTNESS_GAP.
    const float kInvertedLightnessGap = 0.6f;
    return fabsf(OklabLightness(color) - OklabLightness(foreground)) >
           kInvertedLightnessGap;
}

TextViewStyle TextViewStyle::OnTextColor(Rgba color) const {
    TextViewStyle style = *this;
    style.WithForeground(color);
    if (!IsInvertedBy(color)) {
        return style;
    }

    Rgba codeBg = RgbaOpacity(color, 0.12f);
    gpui::Style head = tableHead;
    head.bg = Background(codeBg);
    head.color = color;
    gpui::Style code = inlineCode;
    code.bg = Background(codeBg);
    style.WithMutedForeground(RgbaOpacity(color, 0.7f))
        .WithLink(color)
        .WithSelection(RgbaOpacity(color, 0.25f))
        .WithCodeBackground(codeBg)
        .WithBorder(RgbaOpacity(color, 0.2f))
        .WithInlineCode(code, inlineCodeFields | StyleFieldBg)
        .WithTableHead(head, tableHeadFields | StyleFieldBg | StyleFieldColor)
        .WithDark(!isDark);
    style.hasLinkHover = false;
    // gpui::transparent_black().
    style.tableBackground = Rgba{0, 0, 0, 0};
    style.hasTableBackground = true;
    if (style.hasTableRowHover) {
        style.tableRowHover = RgbaOpacity(color, 0.08f);
    }
    return style;
}

static bool TextBackgroundEq(const Background& a, const Background& b) {
    return TextRgbaEq(a.color, b.color) &&
           TextRgbaEq(a.from.color, b.from.color) &&
           a.from.percentage == b.from.percentage &&
           TextRgbaEq(a.to.color, b.to.color) &&
           a.to.percentage == b.to.percentage && a.angle == b.angle &&
           a.gradient == b.gradient;
}

static bool TextEdgesEq(Edges a, Edges b) {
    return a == b;
}

static bool StyleFieldsEqual(const gpui::Style& a, const gpui::Style& b,
                             uint32_t fields) {
    if ((fields & StyleFieldBg) && !TextBackgroundEq(a.bg, b.bg)) return false;
    if ((fields & StyleFieldColor) && !TextRgbaEq(a.color, b.color))
        return false;
    if ((fields & StyleFieldBorderColor) &&
        !TextRgbaEq(a.borderColor, b.borderColor))
        return false;
    if ((fields & StyleFieldPad) && !TextEdgesEq(a.pad, b.pad)) return false;
    if ((fields & StyleFieldMargin) && !TextEdgesEq(a.margin, b.margin))
        return false;
    if ((fields & StyleFieldGap) && (a.gapX != b.gapX || a.gapY != b.gapY))
        return false;
    if ((fields & StyleFieldRadius) && a.radius != b.radius) return false;
    if ((fields & StyleFieldBorder) && a.border != b.border) return false;
    if ((fields & StyleFieldBorderT) && a.borderT != b.borderT) return false;
    if ((fields & StyleFieldBorderB) && a.borderB != b.borderB) return false;
    if ((fields & StyleFieldBorderL) && a.borderL != b.borderL) return false;
    if ((fields & StyleFieldBorderR) && a.borderR != b.borderR) return false;
    if ((fields & StyleFieldFontSize) && a.fontSize != b.fontSize) return false;
    if ((fields & StyleFieldFontWeight) &&
        (a.fontWeight != b.fontWeight || a.fontBold != b.fontBold ||
         a.fontSemibold != b.fontSemibold || a.fontMedium != b.fontMedium))
        return false;
    if ((fields & StyleFieldFontMono) && a.fontMono != b.fontMono) return false;
    if ((fields & StyleFieldFontFamily) && a.fontFamily != b.fontFamily)
        return false;
    if ((fields & StyleFieldFontFallbacks) &&
        a.fontFallbacks != b.fontFallbacks)
        return false;
    if ((fields & StyleFieldFontFeatures) && a.fontFeatures != b.fontFeatures)
        return false;
    if ((fields & StyleFieldItalic) && a.italic != b.italic) return false;
    if ((fields & StyleFieldUnderline) &&
        (a.underline != b.underline || a.underlineSet != b.underlineSet ||
         a.underlineThickness != b.underlineThickness ||
         a.underlineWavy != b.underlineWavy))
        return false;
    if ((fields & StyleFieldStrike) && a.strike != b.strike) return false;
    if ((fields & StyleFieldWidth) && a.width != b.width) return false;
    if ((fields & StyleFieldHeight) && a.height != b.height) return false;
    if ((fields & StyleFieldMinWidth) && a.minW != b.minW) return false;
    if ((fields & StyleFieldMinHeight) && a.minH != b.minH) return false;
    if ((fields & StyleFieldMaxWidth) &&
        (a.maxW != b.maxW || a.maxWFrac != b.maxWFrac))
        return false;
    if ((fields & StyleFieldMaxHeight) && a.maxH != b.maxH) return false;
    if ((fields & StyleFieldOpacity) && a.opacity != b.opacity) return false;
    if ((fields & StyleFieldHoverBg) && !TextBackgroundEq(a.hoverBg, b.hoverBg))
        return false;
    if ((fields & StyleFieldHoverFg) && !TextRgbaEq(a.hoverFg, b.hoverFg))
        return false;
    if ((fields & StyleFieldActiveBg) &&
        !TextBackgroundEq(a.activeBg, b.activeBg))
        return false;
    return true;
}

bool TextViewStyle::Equals(const TextViewStyle& other) const {
    // The colours are part of the fingerprint: a theme change now moves
    // the style rather than the theme the renderer reads, and the selection
    // revision has to notice.
    if (!TextRgbaEq(foreground, other.foreground) ||
        !TextRgbaEq(mutedForeground, other.mutedForeground) ||
        !TextRgbaEq(link, other.link) || hasLinkHover != other.hasLinkHover ||
        (hasLinkHover && !TextRgbaEq(linkHover, other.linkHover)) ||
        !TextRgbaEq(selection, other.selection) ||
        !TextRgbaEq(codeBackground, other.codeBackground) ||
        !TextRgbaEq(border, other.border)) {
        return false;
    }
    if (paragraphGap != other.paragraphGap ||
        codeBlockFields != other.codeBlockFields ||
        tableFields != other.tableFields ||
        tableHeadFields != other.tableHeadFields ||
        tableCellFields != other.tableCellFields ||
        inlineCodeFields != other.inlineCodeFields ||
        inlineCodeStyleFields != other.inlineCodeStyleFields ||
        listStyleFields != other.listStyleFields ||
        blockquoteStyleFields != other.blockquoteStyleFields ||
        isDark != other.isDark || !HighlightStyleEq(strong, other.strong) ||
        hasTableBackground != other.hasTableBackground ||
        (hasTableBackground &&
         !TextRgbaEq(tableBackground, other.tableBackground)) ||
        hasTableRowHover != other.hasTableRowHover ||
        (hasTableRowHover && !TextRgbaEq(tableRowHover, other.tableRowHover)) ||
        !StyleFieldsEqual(codeBlock, other.codeBlock, codeBlockFields) ||
        !StyleFieldsEqual(table, other.table, tableFields) ||
        !StyleFieldsEqual(tableHead, other.tableHead, tableHeadFields) ||
        !StyleFieldsEqual(tableCell, other.tableCell, tableCellFields) ||
        !StyleFieldsEqual(inlineCode, other.inlineCode, inlineCodeFields) ||
        !StyleFieldsEqual(inlineCodeStyle, other.inlineCodeStyle,
                          inlineCodeStyleFields) ||
        !StyleFieldsEqual(listStyle, other.listStyle, listStyleFields) ||
        !StyleFieldsEqual(blockquoteStyle, other.blockquoteStyle,
                          blockquoteStyleFields) ||
        blockStyleCount != other.blockStyleCount) {
        return false;
    }
    for (int i = 0; i < blockStyleCount; i++) {
        if (!StrEq(blockStyles[i].name, other.blockStyles[i].name) ||
            blockStyles[i].fields != other.blockStyles[i].fields ||
            !StyleFieldsEqual(blockStyles[i].style, other.blockStyles[i].style,
                              blockStyles[i].fields)) {
            return false;
        }
    }
    // The callback is compared by what it answers for every level, which is
    // Rust's fingerprint: two callbacks that agree are the same style. A
    // shared callback (the same function and the same data) is Arc::ptr_eq
    // and is not evaluated; layout compares a style to itself every frame.
    if (heading != other.heading || headingData != other.headingData) {
        for (uint8_t level = 1; level <= 6; level++) {
            gpui::Style mine;
            gpui::Style theirs;
            uint32_t fields = Heading(level, &mine);
            if (fields != other.Heading(level, &theirs) ||
                !StyleFieldsEqual(mine, theirs, fields)) {
                return false;
            }
        }
    }
    return true;
}

// state.rs STREAM_FADE_TICK: repaint a streamed fade at about 30 fps.
static const int kStreamFadeTickMs = 33;

void TextViewState::OnFadeTick(TextViewState* self, Ctx* cx, const TickEvent*) {
    self->fadeTick = 0;
    NotifyEntity(cx->app, self->self, cx->win);
}

// The parse pipeline's own, further down.
static void TextViewParseFree(TextViewParse* p);
static void TextViewParseDetach(TextViewParseJob* job);
static void TextViewBaselineDetach(TextViewState* s);

TextViewState::~TextViewState() {
    ArenaDelete(parserArena);
    StrFree(text);
    StrFree(linkHoverReported);
    RenderedIndexFree(renderedIndex);
    RangeHighlightFrameFree(rangeHighlights);
    // A parse in flight lands on nothing, and so does a baseline ack.
    TextViewParseDetach(parseFlight);
    TextViewBaselineDetach(this);
    TextViewParseFree(parsed);
    for (TextViewParse* p : retiredParses) {
        TextViewParseFree(p);
    }
}

static Entity<TextViewState> NewTextViewState(App* app, Str text,
                                              TextViewFormat format) {
    Entity<TextViewState> entity;
    if (!app) return entity;
    entity = EntityNewState<TextViewState>(app);
    if (TextViewState* state = entity.Get(app)) {
        state->self = entity.id;
        state->text = StrDup(text);
        state->format = format;
        state->updateRevision = 1;
        state->fullUpdateRevision = 1;
        state->StartParse(app, nullptr);
    }
    return entity;
}

Entity<TextViewState> TextViewState::Markdown(App* app, Str text) {
    return NewTextViewState(app, text, TextViewFormat::Markdown);
}

Entity<TextViewState> TextViewState::Html(App* app, Str text) {
    return NewTextViewState(app, text, TextViewFormat::Html);
}

static void ClearTextViewSelection(App* app, Window* window, EntityId owner) {
    WindowSelectionClear(window);
    if (!app) return;
    // Clearing may invoke listeners that open another window.
    int count = len(app->windows);
    for (int i = 0; i < count; i++) {
        Window* other = app->windows[i];
        if (other != window && !other->closed &&
            WindowSelectionHasEntity(other, owner)) {
            WindowSelectionClear(other);
        }
    }
}

void TextViewState::Changed(App* app, Window* window,
                            bool selectionCompatible) {
    revision++;
    if (!selectionCompatible) {
        selectionRevision++;
        ClearTextViewSelection(app, window, self);
    }
    if (app && self.IsValid()) NotifyEntity(app, self, window);
}

void TextViewState::SetText(Str value, App* app, Window* window) {
    if (base::StrEq(text, value)) return;
    // Markdown that extends the current non-empty text is appended like
    // PushStr, keeping the selection (and fading in when a stream fade is
    // on). HTML blocks carry no spans, so Rust parses an extension of them
    // again, as a replacement. Rust also parses again after a failed parse;
    // this state keeps no parse of its own to fall out of step.
    if (format == TextViewFormat::Markdown && len(text) > 0 &&
        StrStartsWith(value, text)) {
        PushStr(Str(value.s + len(text), len(value) - len(text)), app, window);
        return;
    }
    if (motion.streamFadeMs > 0) {
        streamFadePending = true;
        streamFadeReplace = true;
    }
    Str replacement = StrDup(value);
    StrFree(text);
    text = replacement;
    Changed(app, window, false);
    updateRevision++;
    fullUpdateRevision = updateRevision;
    StartParse(app, window);
}

void TextViewState::PushStr(Str value, App* app, Window* window) {
    if (len(value) <= 0) return;
    if (motion.streamFadeMs > 0) {
        streamFadePending = true;
        streamFadeReplace = false;
    }
    int oldLen = len(text);
    char* joined = (char*)Alloc(nullptr, oldLen + len(value) + 1);
    if (!joined) return;
    if (oldLen > 0) memcpy(joined, text.s, (size_t)oldLen);
    memcpy(joined + oldLen, value.s, (size_t)len(value));
    joined[oldLen + len(value)] = 0;
    StrFree(text);
    text = Str(joined, oldLen + len(value));
    Changed(app, window, true);
    updateRevision++;
    StartParse(app, window);
}

void TextViewState::SetSelectable(bool value, App* app, Window* window) {
    if (selectable == value) return;
    selectable = value;
    if (!value) ClearTextViewSelection(app, window, self);
    Changed(app, window, true);
}

void TextViewState::SetHitTestable(bool value, App* app, Window* window) {
    if (hitTestable == value) return;
    hitTestable = value;
    Changed(app, window, true);
}

void TextViewState::SetScrollable(bool value, App* app, Window* window) {
    if (scrollable == value) return;
    scrollable = value;
    Changed(app, window, true);
}

void TextViewState::SetMotion(TextViewMotion value, App* app, Window* window) {
    motion = value;
    if (motion.streamFadeMs <= 0) {
        streamFadePending = false;
        streamFadeReplace = false;
        VecClear(fadeSegments);
    }
    Changed(app, window, true);
}

void TextViewState::SetSelectionFormat(gpui::SelectionFormat value, App* app,
                                       Window* window) {
    if (selectionFormat == value) return;
    selectionFormat = value;
    Changed(app, window, true);
}

Str TextViewState::SelectAllText(gpui::SelectionFormat selection) const {
    if (!CopyDocumentReady()) return {};
    if (format == TextViewFormat::Markdown &&
        selection != SelectionFormat::Plain) {
        return Source();
    }
    return RenderedText().AsStr();
}

static int TextViewSelectedText(const TextViewState& view, Window* window,
                                char* out, int cap,
                                StrBuilder* builder = nullptr) {
    if (!view.CopyDocumentReady()) {
        if (out && cap > 0) {
            out[0] = 0;
        }
        return 0;
    }
    const WindowSelection* selection = window ? window->sel : nullptr;
    if (selection && selection->selectAllOwner == view.self) {
        Str text = view.SelectAllText(view.selectionFormat);
        if (builder) return builder->Append(text) ? len(text) : 0;
        return StrCopyCapped(out, cap, text);
    }
    bool plain = view.format == TextViewFormat::Html;
    return WindowSelectionTextForEntity(
        window, view.self, out, cap,
        plain ? gpui::SelectionFormat::Plain : view.selectionFormat, builder);
}

int TextViewState::SelectedText(Window* window, char* out, int cap) const {
    return TextViewSelectedText(*this, window, out, cap);
}

void TextViewSelectionReportsFinishFrame(Window* win) {
    const WindowSelection* selection = win->sel;
    if (!selection || !len(win->paint.textViewSelectionReports)) return;
    struct Report {
        Listener listener;
        TextViewSelection selection;
    };
    ArenaVec<Report> reports;
    for (EntityId owner : win->paint.textViewSelectionReports) {
        auto* view = Entity<TextViewState>{owner}.Get(win->app);
        if (!view || !view->onSelectionChange.IsValid()) continue;
        if (view->selectionReportAttached &&
            view->selectionReportRevision == selection->settledRevision &&
            (view->selectable || !view->reportedSelection))
            continue;
        view->selectionReportAttached = true;
        view->selectionReportRevision = selection->settledRevision;
        Report report;
        report.listener = view->onSelectionChange;
        if (view->selectable &&
            (!selection->gesture.selecting || selection->settledMultiClick)) {
            StrBuilder text(win->frameArena);
            TextViewSelectedText(*view, win, nullptr, 0, &text);
            report.selection.text = StrTrim(text.TakeStr());
            if (len(report.selection.text)) {
                report.selection.hasSourceRange = view->SelectedSourceRange(
                    win, &report.selection.sourceRange);
                report.selection.hasPosition = selection
                                                   ->selectAllOwner != owner;
                report.selection.position = selection->settledPosition;
            }
        }
        bool hadSelection = view->reportedSelection;
        view->reportedSelection = len(report.selection.text) > 0;
        if (view->reportedSelection || hadSelection)
            reports.Append(win->frameArena, report);
    }
    // Collect before calling app code, since a callback may select or clear.
    for (const Report& report : reports) {
        if (win->closed) break;
        ListenerCall(win->app, win, report.listener,
                     len(report.selection.text) ? &report.selection : nullptr);
    }
}

// ─── selected_source_range ────────────────────────────────────────────────

SourceRangeSelection SourceRangeSelection::MappedRange(int start, int end) {
    SourceRangeSelection out;
    out.kind = Mapped;
    out.range.start = start;
    out.range.end = end;
    return out;
}

void SourceRangeSelection::Merge(const SourceRangeSelection& other) {
    if (other.kind == Unselected) {
        return;
    }
    if (other.kind == Unmapped) {
        kind = Unmapped;
        return;
    }
    if (kind == Unselected) {
        *this = other;
    } else if (kind == Mapped) {
        range.start =
            range.start < other.range.start ? range.start : other.range.start;
        range.end = range.end > other.range.end ? range.end : other.range.end;
    }
}

bool SourceRangeSelection::IntoRange(Span* out) const {
    if (kind != Mapped) {
        return false;
    }
    *out = range;
    return true;
}

static bool SegmentIsLinear(const SourceSegment& s) {
    return s.linear;
}

static int MappedSourceStart(const SourceSegment& s, int renderedStart) {
    if (!SegmentIsLinear(s)) {
        return s.sourceStart;
    }
    int d = renderedStart - s.renderedStart;
    return s.sourceStart + (d > 0 ? d : 0);
}

static int MappedSourceEnd(const SourceSegment& s, int renderedEnd) {
    if (!SegmentIsLinear(s)) {
        return s.sourceEnd;
    }
    int e = renderedEnd < s.renderedEnd ? renderedEnd : s.renderedEnd;
    int d = e - s.renderedStart;
    return s.sourceStart + (d > 0 ? d : 0);
}

bool SourceRangeForSegments(const SourceSegment* segments, int count, int start,
                            int end, Span* out) {
    if (start >= end || !segments) {
        return false;
    }
    bool found = false;
    int renderedEnd = 0;
    int sourceStart = 0;
    int sourceEnd = 0;
    for (int i = 0; i < count; i++) {
        const SourceSegment& s = segments[i];
        if (!(s.renderedStart < end && s.renderedEnd > start)) {
            continue;
        }
        if (!found) {
            if (s.renderedStart > start) {
                return false;
            }
            found = true;
            renderedEnd = s.renderedEnd;
            sourceStart = MappedSourceStart(s, start);
            sourceEnd = MappedSourceEnd(s, end);
            continue;
        }
        if (s.renderedStart > renderedEnd) {
            return false;
        }
        renderedEnd = renderedEnd > s.renderedEnd ? renderedEnd : s.renderedEnd;
        sourceEnd = MappedSourceEnd(s, end);
    }
    if (!found || renderedEnd < end) {
        return false;
    }
    out->start = sourceStart;
    out->end = sourceEnd;
    return true;
}

// The whole of what an atomic piece covers — an image, an inline plugin node
// — or unmapped when the parse could not place it.
static SourceRangeSelection WholeOf(const SourceSegment* segments, int count) {
    if (!segments || count <= 0) {
        SourceRangeSelection out;
        out.kind = SourceRangeSelection::Unmapped;
        return out;
    }
    int start = segments[0].sourceStart;
    int end = segments[0].sourceEnd;
    for (int i = 1; i < count; i++) {
        start =
            segments[i].sourceStart < start ? segments[i].sourceStart : start;
        end = segments[i].sourceEnd > end ? segments[i].sourceEnd : end;
    }
    return SourceRangeSelection::MappedRange(start, end);
}

// The rendered bytes [start, end) of one run.
static SourceRangeSelection RunSourceRange(const SourceSegment* segments,
                                           int count, int start, int end) {
    Span span;
    if (SourceRangeForSegments(segments, count, start, end, &span)) {
        return SourceRangeSelection::MappedRange(span.start, span.end);
    }
    SourceRangeSelection out;
    out.kind = SourceRangeSelection::Unmapped;
    return out;
}

SourceRangeSelection MdSelectedSourceRange(const MdNode* n, int start,
                                           int end) {
    SourceRangeSelection selected;
    if (!n || start >= end) {
        return selected;
    }
    int off = 0;
    for (const MdRun* r = n->runFirst; r; r = r->next) {
        if (len(r->imgSrc) > 0) {
            // Paragraph::selected_source_range takes an image in when the
            // selection runs up to it from either side, and leaves it out
            // when the selection stops short of it.
            if (start <= off && end >= off) {
                SourceRangeSelection image;
                if (r->hasImgSpan) {
                    image = SourceRangeSelection::MappedRange(r->imgSpan.start,
                                                              r->imgSpan.end);
                } else {
                    image.kind = SourceRangeSelection::Unmapped;
                }
                selected.Merge(image);
            }
            continue;
        }
        int runLen = len(r->text);
        int lo = start > off ? start : off;
        int hi = end < off + runLen ? end : off + runLen;
        if (lo < hi) {
            if (r->hasCustom) {
                SourceRangeSelection custom;
                if (r->custom.hasSpan) {
                    custom = SourceRangeSelection::MappedRange(
                        r->custom.span.start, r->custom.span.end);
                } else {
                    custom.kind = SourceRangeSelection::Unmapped;
                }
                selected.Merge(custom);
            } else {
                selected.Merge(RunSourceRange(r->segments, r->segmentCount,
                                              lo - off, hi - off));
            }
        }
        off += runLen;
    }
    return selected;
}

SourceRangeSelection TextHitsSourceRange(const PaintCtx* ctx, int selA,
                                         int selB, int scope, EntityId owner,
                                         int containment) {
    SourceRangeSelection selected;
    if (!ctx) {
        return selected;
    }
    int a = selA < selB ? selA : selB;
    int b = selA < selB ? selB : selA;
    for (int i = 0; i < len(ctx->texts); i++) {
        const TextHit& hit = ctx->texts[i];
        // A run with no map is not Markdown content — a list marker, or a
        // plugin block that named no source span — and has no part in the
        // source range. A mapped plugin is decided below as a whole block.
        if (hit.owner != owner || hit.scope != scope ||
            (containment >= 0 && hit.containment != containment) || !hit.map) {
            continue;
        }
        const SelSourceMap* map = hit.map;
        if (hit.blockPlugin) {
            bool selectedPlugin = false;
            if (a != b && ctx->selPoints) {
                selectedPlugin =
                    CustomBlockIsSelected(hit.bounds, {ctx->selX0, ctx->selY0},
                                          {ctx->selX1, ctx->selY1});
            } else if (a != b) {
                selectedPlugin = a <= hit.docOff && b > hit.docOff;
            }
            if (selectedPlugin && hit.map) {
                selected.Merge(WholeOf(hit.map->segments, hit.map->count));
            }
            continue;
        }
        if (hit.atom) {
            // Images have no rendered bytes. They join the source range
            // when a selected text run reaches their boundary, even if the
            // window selection stops before the image's ordering slot.
            bool reached = false;
            for (int direction = -1; direction <= 1; direction += 2) {
                int at = i + direction;
                while (at >= 0 && at < len(ctx->texts)) {
                    const TextHit& adjacent = ctx->texts[at];
                    if (adjacent.owner != owner || adjacent.scope != scope ||
                        adjacent.containment != hit.containment || !hit.src ||
                        !adjacent.src || adjacent.src->block != hit.src->block)
                        break;
                    if (!adjacent.atom) {
                        int end = adjacent.docOff + len(adjacent.text);
                        reached |= direction < 0 ? a < end && b >= end
                                                 : a <= adjacent.docOff &&
                                                       b > adjacent.docOff;
                        break;
                    }
                    at += direction;
                }
            }
            if (reached) {
                selected.Merge(WholeOf(map->segments, map->count));
            }
            continue;
        }
        int n = len(hit.text);
        int lo = a > hit.docOff ? a : hit.docOff;
        int hi = b < hit.docOff + n ? b : hit.docOff + n;
        if (lo >= hi) {
            continue;
        }
        if (map->atomic) {
            selected.Merge(WholeOf(map->segments, map->count));
        } else {
            selected.Merge(RunSourceRange(map->segments, map->count,
                                          lo - hit.docOff + map->offset,
                                          hi - hit.docOff + map->offset));
        }
    }
    return selected;
}

static const PaintedTextSourceView* TextSourceView(const TextViewState& state,
                                                   const Window* window) {
    if (!window || !state.hitTestable ||
        state.format != TextViewFormat::Markdown ||
        Entity<TextViewState>{state.self}.Get(window->app) != &state ||
        !state.CopyDocumentReady()) {
        return nullptr;
    }
    const auto& views = window->paint.textSourceViews;
    for (int i = len(views) - 1; i >= 0; --i) {
        const auto& view = views[i];
        if (view.owner == state.self && view.revision == state.renderedRevision)
            return &view;
    }
    return nullptr;
}

static bool ContainsTextPoint(Bounds bounds, Point point) {
    return bounds.w > 0 && bounds.h > 0 && point.x >= bounds.x &&
           point.x <= bounds.Right() && point.y >= bounds.y &&
           point.y <= bounds.Bottom();
}

static Bounds TextSourceHitClip(const PaintedTextSourceView& view,
                                const TextHit& hit) {
    return BoundsIntersect(view.bounds, hit.contentMask);
}

static bool HitTextSourceOffset(const TextHit& hit, int local, bool upstream,
                                int* out) {
    const SelSourceMap& map = *hit.map;
    int start = map.offset;
    int end = start + len(hit.text);
    int rendered = start + local;
    int first = 0;
    int last = map.count;
    // Locate the segment next to the caret. Split words can share a run map.
    while (first < last) {
        int middle = first + (last - first) / 2;
        const SourceSegment& segment = map.segments[middle];
        if (upstream ? segment.renderedStart < rendered
                     : segment.renderedEnd <= rendered) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }
    int index = upstream ? first - 1 : first;
    if (index < 0 || index >= map.count) return false;
    const SourceSegment& segment = map.segments[index];
    if (segment.renderedEnd <= start || segment.renderedStart >= end)
        return false;
    if (segment.linear) {
        *out = segment.sourceStart +
               ClampI(rendered, segment.renderedStart, segment.renderedEnd) -
               segment.renderedStart;
    } else {
        *out = upstream ? segment.sourceEnd : segment.sourceStart;
    }
    return true;
}

bool TextViewState::SourceOffsetForPoint(const Window* window, Point point,
                                         SourceHit* out) const {
    const auto* view = TextSourceView(*this, window);
    if (!out || !view || !ContainsTextPoint(view->bounds, point)) return false;
    auto* paint = const_cast<PaintCtx*>(&window->paint);
    // Vertical distance dominates so between fragments we stay on the
    // nearest row. A directly hit object takes precedence in paint order.
    const TextHit* nearest = nullptr;
    float bestY = 0;
    float bestX = 0;
    bool onAtom = false;
    SourceHit result;
    for (int i = view->first; i < view->end; ++i) {
        const TextHit& hit = paint->textSourceHits[i];
        if (hit.owner != self) continue;
        Bounds bounds =
            BoundsIntersect(hit.bounds, TextSourceHitClip(*view, hit));
        if (bounds.w <= 0 || bounds.h <= 0) continue;
        if (hit.map->atomic && ContainsTextPoint(bounds, point)) {
            nearest = &hit;
            onAtom = true;
            continue;
        }
        float dy = std::max(bounds.y - point.y, point.y - bounds.Bottom());
        float dx = std::max(bounds.x - point.x, point.x - bounds.Right());
        dy = std::max(0.f, dy);
        dx = std::max(0.f, dx);
        if (onAtom || (nearest && (dy > bestY || (dy == bestY && dx >= bestX))))
            continue;
        if (!hit.map->atomic) {
            Point relative = {point.x - hit.bounds.x, point.y - hit.bounds.y};
            int local = TextHitLocal(paint, &hit, relative);
            while (local > 0 && !Utf8IsCharBoundary(hit.text, local)) --local;
            bool upstream = local == len(hit.text);
            if (local > 0 && local < len(hit.text)) {
                Bounds before = TextHitCaretBounds(paint, hit, local, true);
                Bounds after = TextHitCaretBounds(paint, hit, local, false);
                if (before.y != after.y) {
                    upstream =
                        point.y < (before.CenterY() + after.CenterY()) * 0.5f;
                } else {
                    upstream = point.x < after.x;
                }
            }
            if (!HitTextSourceOffset(hit, local, upstream, &result.offset)) {
                upstream = !upstream;
                if (!HitTextSourceOffset(hit, local, upstream, &result.offset))
                    continue;
            }
            result.affinity =
                upstream ? CaretAffinity::Upstream : CaretAffinity::Downstream;
        }
        nearest = &hit;
        bestY = dy;
        bestX = dx;
    }
    if (!nearest) return false;
    if (nearest->map->atomic) {
        const SourceSegment& atom = nearest->map->segments[0];
        bool upstream = point.x >= nearest->bounds.CenterX();
        result.offset = upstream ? atom.sourceEnd : atom.sourceStart;
        result.affinity =
            upstream ? CaretAffinity::Upstream : CaretAffinity::Downstream;
        result.hasAtom = onAtom;
        result.atom = {atom.sourceStart, atom.sourceEnd};
    }
    *out = result;
    return true;
}

static int TextSourceBoundary(const SourceSegment& segment, int offset,
                              bool upstream) {
    if (upstream) {
        if (segment.linear && segment.sourceStart < offset)
            return std::min(offset, segment.sourceEnd);
        if (!segment.linear && segment.sourceEnd <= offset)
            return segment.sourceEnd;
    } else {
        if (segment.linear && segment.sourceEnd > offset)
            return std::max(offset, segment.sourceStart);
        if (!segment.linear && segment.sourceStart >= offset)
            return segment.sourceStart;
    }
    return -1;
}

static bool TextSourceCaretVisible(Bounds bounds, Bounds clip) {
    return bounds.h > 0 && bounds.x >= clip.x && bounds.x <= clip.Right() &&
           bounds.Bottom() > clip.y && bounds.y < clip.Bottom();
}

bool TextViewState::BoundsForSourceOffset(const Window* window, int offset,
                                          CaretAffinity affinity,
                                          Bounds* out) const {
    const auto* view = TextSourceView(*this, window);
    if (!out || !view ||
        !Utf8IsCharBoundary(RenderedIndexSource(renderedIndex), offset)) {
        return false;
    }
    auto* paint = const_cast<PaintCtx*>(&window->paint);
    int count = 0;
    const SourceSegment* segments =
        RenderedIndexSourceMap(renderedIndex, &count);
    bool upstream = affinity == CaretAffinity::Upstream;
    int target = -1;
    const TextHit* atom = nullptr;
    // Choose the boundary from the document before querying geometry. This
    // prevents a source offset in a virtual row from jumping to a visible row.
    for (int attempt = 0; attempt < 2; ++attempt, upstream = !upstream) {
        auto nearer = [&](int boundary) {
            return boundary >= 0 &&
                   (target < 0 ||
                    (upstream ? boundary > target : boundary < target));
        };
        for (int i = 0; i < count; ++i) {
            int boundary = TextSourceBoundary(segments[i], offset, upstream);
            if (nearer(boundary)) target = boundary;
        }
        for (int i = view->first; i < view->end; ++i) {
            const TextHit& hit = paint->textSourceHits[i];
            if (hit.owner != self || !hit.map->atomic) continue;
            int boundary =
                TextSourceBoundary(hit.map->segments[0], offset, upstream);
            if (boundary >= 0 && (nearer(boundary) || boundary == target)) {
                target = boundary;
                atom = &hit;
            }
        }
        if (target >= 0) break;
    }
    if (target < 0) return false;
    if (atom) {
        Bounds bounds = atom->bounds;
        if (upstream) bounds.x = bounds.Right();
        bounds.w = 0;
        if (!TextSourceCaretVisible(bounds, TextSourceHitClip(*view, *atom)))
            return false;
        *out = bounds;
        return true;
    }
    for (int i = view->first; i < view->end; ++i) {
        const TextHit& hit = paint->textSourceHits[i];
        if (hit.owner != self || hit.map->atomic) continue;
        const SelSourceMap& map = *hit.map;
        int start = map.offset;
        int end = start + len(hit.text);
        int first = 0;
        int last = map.count;
        while (first < last) {
            int middle = first + (last - first) / 2;
            if (map.segments[middle].renderedEnd <= start)
                first = middle + 1;
            else
                last = middle;
        }
        for (int j = first; j < map.count; ++j) {
            const auto& segment = map.segments[j];
            if (segment.renderedStart >= end) break;
            if (TextSourceBoundary(segment, target, upstream) != target)
                continue;
            int rendered = segment.linear ? segment.renderedStart + target -
                                                segment.sourceStart
                           : upstream     ? segment.renderedEnd
                                          : segment.renderedStart;
            if (upstream ? (rendered <= start || rendered > end)
                         : (rendered < start || rendered >= end)) {
                continue;
            }
            Bounds bounds =
                TextHitCaretBounds(paint, hit, rendered - start, upstream);
            if (!TextSourceCaretVisible(bounds, TextSourceHitClip(*view, hit)))
                continue;
            *out = bounds;
            return true;
        }
    }
    return false;
}

bool TextViewState::SelectedSourceRange(const Window* window, Span* out) const {
    if (format != TextViewFormat::Markdown || !out) {
        return false;
    }
    if (!WindowSelectionHasEntity(window, self)) {
        return false;
    }
    const WindowSelection* s = window->sel;
    if (s->selectAllOwner == self) {
        out->start = 0;
        out->end = len(Source());
        return true;
    }
    if (s->pendingReflow.owner == self)
        return WindowSelectionRetainedSourceRange(window, self, out);
    return TextHitsSourceRange(&window->paint, s->anchor, s->cursor, s->scope,
                               self, s->containment)
        .IntoRange(out);
}

bool TextViewState::HasSelection(const Window* window) const {
    return WindowSelectionHasEntity(window, self);
}

void TextViewState::ClearSelection(Window* window, App*) {
    WindowSelectionClear(window);
}

void TextViewState::SelectAll(Window* window, App*) {
    WindowSelectionSelectAll(window, self);
}

void TextViewState::OnAction(TextViewState* state, Ctx* cx,
                             const ActionEvent* event) {
    if (!state || !state->selectable) {
        const_cast<ActionEvent*>(event)->propagate = true;
        return;
    }
    if (event->action == input::Copy()) {
        // The gesture may already cover the replacement. Copy nothing until
        // the parse that owns that text has committed.
        if (!state->CopyDocumentReady()) {
            return;
        }
        if (!WindowSelectionCopy(cx->win)) {
            const_cast<ActionEvent*>(event)->propagate = true;
        }
        return;
    }
    if (event->action == input::SelectAll()) {
        state->SelectAll(cx->win, cx->app);
        Notify(cx);
        return;
    }
    const_cast<ActionEvent*>(event)->propagate = true;
}

void TextViewState::OnScroll(TextViewState* state, Ctx* cx,
                             const ScrollEvent* event) {
    state->scrollY = event->offsetY;
    Notify(cx);
}

void TextViewState::OnLineClamp(TextViewState* state, Ctx* cx,
                                const LineClampEvent* event) {
    if (!state || !event || state->clamped == event->clamped) {
        return;
    }
    state->clamped = event->clamped;
    // Rust notifies on a transition so an observer gating an expand button on
    // is_clamped() gets one more frame with the now-settled answer.
    Notify(cx);
}

// What Word and Inline take to mean "name no colour at all", so the run
// inherits the one the container above the view pushed. A transparent text
// colour would draw nothing, so nothing else can want it.
static const Rgba kInheritFg = Rgba{0, 0, 0, 0};

// ─── parse ────────────────────────────────────────────────────────────────
//
// src/markdown is the `markdown` crate, ported: it hands back an mdast, the
// same tree Rust gets from `markdown::to_mdast`. This walk folds that tree
// into the MdNode tree below, which is what crates/ui/src/text/format/
// markdown.rs does with `ast_to_node` and `parse_paragraph`.

namespace md = markdown;

// A link reference definition, kept so `[text][id]` can find its URL.
// crates/ui/src/text/format/markdown.rs puts these in the NodeContext with
// `cx.add_ref`; there is one parse here, so they live with the builder.
struct MdDef {
    Str identifier;
    Str url;
    // Empty when the definition names no title.
    Str title;
};

struct MdFootnoteReference {
    Span source = {};
    MdFootnoteReference* next = nullptr;
    bool hasSource = false;
};

struct MdFootnote {
    Str identifier = {};
    const md::Node* definition = nullptr;
    MdNode* item = nullptr;
    MdFootnoteReference* first = nullptr;
    MdFootnoteReference* last = nullptr;
    int number = 0;
    int order = 0;
};

// Arena::Alloc takes an int byte count. Reject only a shape that cannot be
// represented by that allocator; this is an overflow guard, not a content
// limit like the old 32-column/8,192-cell tables.
template <typename T>
static T* TextArenaArray(Arena* a, int count) {
    if (count <= 0 || count > 0x7fffffff / (int)sizeof(T)) {
        return nullptr;
    }
    T* out = (T*)Alloc(a, count * (int)sizeof(T));
    if (out) {
        for (int i = 0; i < count; i++) {
            new (out + i) T();
        }
    }
    return out;
}

struct MdBuild {
    Arena* a = nullptr;
    Str source = {};
    const MarkdownExtensions* extensions = nullptr;
    // Where each mdast node sits in `source`, which is what the source
    // segments below are measured against.
    const md::NodePositions* positions = nullptr;
    // Added to every position `positions` reports: nonzero while the walk is
    // inside an unclaimed math span re-parsed as prose, whose own parse
    // measured from the start of the span (markdown.rs shift_positions).
    int32_t posShift = 0;
    // What `positions` measures from: `source` itself, or, for the tail an
    // append parses again, the part of it from where that starts. A plugin's
    // context reads node sources out of it.
    Str parsed = {};
    MdNode* cur = nullptr;
    // The marks in effect, from the enclosing inline nodes.
    uint8_t marks = 0;
    int quoteDepth = 0;
    TextScript script = TextScript::None;
    // The <mark> wash in effect with those marks. hasHighlight is the
    // Option: a default Rgba is opaque black.
    Rgba highlight = {};
    bool hasHighlight = false;
    Str href = {};
    Str linkTitle = {};
    ArenaVec<MdDef> defs{};
    Vec<MdFootnote> footnotes;
    Vec<int> numberedFootnotes;
};

// ─── source segments ──────────────────────────────────────────────────────
//
// markdown.rs pairs every rendered byte of a text node with the bytes of the
// Markdown it came from, so a selection of the rendered text can be mapped
// back to the one occurrence that was selected (selected_source_range).

// A node's span in the source: markdown.rs's `node.position()` as a Span.
static bool MdNodeSpan(MdBuild* b, const md::Node* n, Span* out) {
    int32_t start = 0;
    int32_t end = 0;
    if (!md::NodePosition(b->positions, n, &start, &end)) {
        return false;
    }
    out->start = start + b->posShift;
    out->end = end + b->posShift;
    return true;
}

// The TextLeafKey of `node`'s text: the source start of `n`, the mdast
// block it was made from — markdown.rs's `span: new_span(val.position, cx)`
// on the paragraph, heading or code block.
static void MdSetLeaf(MdBuild* b, MdNode* node, const md::Node* n) {
    Span span;
    if (node && n && MdNodeSpan(b, n, &span)) {
        node->leafStart = span.start;
        node->leafOrdinal = 0;
    }
}

// `str::find` for a byte string: where `needle` first starts in `hay`.
static int FindBytes(Str hay, const char* needle, int n) {
    for (int i = 0; i + n <= len(hay); i++) {
        if (memcmp(hay.s + i, needle, (size_t)n) == 0) {
            return i;
        }
    }
    return -1;
}

static bool StartsWithBytes(Str s, const char* prefix, int n) {
    return len(s) >= n && memcmp(s.s, prefix, (size_t)n) == 0;
}

// push_source_segment: merges `s` into the previous segment when both are
// linear and adjacent, so that a merged run still maps byte for byte. Any
// other segment is kept whole on its own.
static void PushSegment(Vec<SourceSegment>& out, SourceSegment s) {
    if (len(out) > 0) {
        SourceSegment& prev = out[len(out) - 1];
        if (prev.linear && s.linear && prev.renderedEnd == s.renderedStart &&
            prev.sourceEnd == s.sourceStart) {
            prev.renderedEnd = s.renderedEnd;
            prev.sourceEnd = s.sourceEnd;
            return;
        }
    }
    VecAppend(out, s);
}

// A code point as UTF-8, or 0 bytes for one `char::from_u32` refuses.
static int EncodeUtf8(uint32_t cp, char* out) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
    return Utf8Encode(out, cp);
}

// `u32::from_str_radix`: every byte a digit, at least one, no overflow.
static bool ParseU32(Str s, int radix, uint32_t* out) {
    if (len(s) <= 0) return false;
    uint64_t v = 0;
    for (int i = 0; i < len(s); i++) {
        int d = HexDigitValue(s.s[i]);
        if (d < 0 || d >= radix) return false;
        v = v * (uint64_t)radix + (uint64_t)d;
        if (v > 0xFFFFFFFFull) return false;
    }
    *out = (uint32_t)v;
    return true;
}

// markdown.rs decoded_number: a numeric character reference as the parser
// renders it. A code point that cannot stand in text (NUL, other C0 and C1
// controls, a surrogate, or one past U+10FFFF) becomes U+FFFD.
static bool DecodedNumber(Arena* a, Str number, int radix, Str* decoded) {
    uint32_t cp = 0;
    if (!ParseU32(number, radix, &cp)) return false;
    if (cp <= 0x08 || cp == 0x0B || (cp >= 0x0E && cp <= 0x1F) ||
        (cp >= 0x7F && cp <= 0x9F)) {
        cp = 0xFFFD;
    }
    char buf[4];
    int n = EncodeUtf8(cp, buf);
    if (n <= 0) n = EncodeUtf8(0xFFFD, buf);
    *decoded = StrDup(a, Str(buf, n));
    return true;
}

// markdown.rs decoded_entity: a character reference at the start of
// `source`, as what it decodes to and how many source bytes it takes. Rust
// looks a named one up in html5ever's table; the markdown crate's own
// (DecodeNamed) holds the same HTML5 names.
static bool DecodedEntity(Arena* a, Str source, Str* decoded, int* sourceLen) {
    if (len(source) < 1 || source.s[0] != '&') return false;
    int end = -1;
    for (int i = 1; i < len(source); i++) {
        char c = source.s[i];
        bool alnum = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                     (c >= 'A' && c <= 'Z');
        if (c == ';' || !(alnum || c == '#')) {
            end = i;
            break;
        }
    }
    if (end < 0 || source.s[end] != ';') return false;
    // The name between `&` and `;`.
    Str name((char*)source.s + 1, end - 1);
    if (len(name) >= 2 && name.s[0] == '#' &&
        (name.s[1] == 'x' || name.s[1] == 'X')) {
        if (!DecodedNumber(a, Str((char*)name.s + 2, len(name) - 2), 16,
                           decoded))
            return false;
    } else if (len(name) >= 1 && name.s[0] == '#') {
        if (!DecodedNumber(a, Str((char*)name.s + 1, len(name) - 1), 10,
                           decoded))
            return false;
    } else {
        Str value = md::DecodeNamed(a, name);
        if (!value.s) return false;
        *decoded = value;
    }
    *sourceLen = end + 1;
    return true;
}

// markdown.rs decode_entities: `source` with the character references in it
// decoded. One without its semicolon stays as it is.
static Str DecodeEntities(Arena* a, Str source) {
    if (!StrContains(source, StrL("&"))) return source;
    StrBuilder out(a);
    int at = 0;
    while (at < len(source)) {
        Str decoded;
        int used = 0;
        if (source.s[at] == '&' &&
            DecodedEntity(a, Str(source.s + at, len(source) - at), &decoded,
                          &used)) {
            out.Append(decoded);
            at += used;
        } else {
            out.AppendChar(source.s[at++]);
        }
    }
    return out.TakeStr();
}

// A UTF-8 character's bytes packed into one key. The lead byte fixes the
// length, so two different characters never share a key.
static uint32_t SourceCharKey(const char* ch, int cl) {
    uint32_t key = 0;
    for (int i = 0; i < cl; i++) {
        key = (key << 8) | (uint8_t)ch[i];
    }
    return key;
}

static int CompareSourceCharPos(const void* x, const void* y) {
    const SourceCharPos* a = (const SourceCharPos*)x;
    const SourceCharPos* b = (const SourceCharPos*)y;
    if (a->key != b->key) {
        return a->key < b->key ? -1 : 1;
    }
    return a->offset < b->offset ? -1 : (a->offset > b->offset ? 1 : 0);
}

// markdown.rs source_char_offset. Successful searches advance the cursor, so
// their scans do not overlap; a miss does not, so the first miss indexes the
// rest of the source and every later lookup is a binary search. Rust's
// BTreeMap<char, Vec<usize>> is one array sorted by (character, offset).
int SourceCharOffset(Str raw, int rawCursor, const char* ch, int cl,
                     SourceCharIndex* positions) {
    uint32_t key = SourceCharKey(ch, cl);
    if (positions->built) {
        int lo = 0;
        int hi = len(positions->pos);
        while (lo < hi) {
            int mid = lo + (hi - lo) / 2;
            const SourceCharPos& p = positions->pos[mid];
            if (p.key < key || (p.key == key && p.offset < rawCursor)) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        if (lo < len(positions->pos) && positions->pos[lo].key == key) {
            return positions->pos[lo].offset;
        }
        return -1;
    }
    int rel =
        FindBytes(Str((char*)raw.s + rawCursor, len(raw) - rawCursor), ch, cl);
    if (rel >= 0) {
        return rawCursor + rel;
    }
    for (int i = rawCursor; i < len(raw);) {
        int n = Utf8LeadLen((uint8_t)raw.s[i]);
        if (i + n > len(raw)) n = len(raw) - i;
        SourceCharPos p;
        p.key = SourceCharKey(raw.s + i, n);
        p.offset = i;
        VecAppend(positions->pos, p);
        i += n;
    }
    if (len(positions->pos) > 1) {
        qsort(positions->pos.els, (size_t)len(positions->pos),
              sizeof(SourceCharPos), CompareSourceCharPos);
    }
    positions->built = true;
    return -1;
}

// markdown.rs aligned_source_segments: walk the rendered text a character at
// a time and find each one in `raw`, the node's slice of the source. Every
// lookup is linear in what it consumes: the entity at a cursor is decoded
// once, a run of blanks is measured once, only the final line may absorb the
// rest, and a character missing from the source indexes it for the next.
void AlignedSourceSegments(Arena* a, Str raw, Str rendered, int sourceOffset,
                           bool decodeEntities, bool decodeEscapes,
                           Vec<SourceSegment>& out) {
    int rawCursor = 0;
    int r = 0;
    int whitespaceEnd = 0;
    SourceCharIndex positions;
    int entityCursor = -1;
    bool entity = false;
    Str decoded = {};
    int entityLen = 0;
    // Only the final LF may absorb source-only text before it. Find the
    // preceding line boundary once instead of recounting the suffix per LF.
    int finalLineStart = 0;
    if (len(raw) > 0 && raw.s[len(raw) - 1] == '\n') {
        for (int i = len(raw) - 2; i >= 0; i--) {
            if (raw.s[i] == '\n') {
                finalLineStart = i + 1;
                break;
            }
        }
    }
    while (r < len(rendered)) {
        Str rendRest((char*)rendered.s + r, len(rendered) - r);
        Str remainder((char*)raw.s + rawCursor, len(raw) - rawCursor);
        if (decodeEntities && entityCursor != rawCursor) {
            entity = DecodedEntity(a, remainder, &decoded, &entityLen);
            entityCursor = rawCursor;
        }
        if (entity && StartsWithBytes(rendRest, decoded.s, len(decoded))) {
            SourceSegment s;
            s.renderedStart = r;
            s.renderedEnd = r + len(decoded);
            s.sourceStart = sourceOffset + rawCursor;
            s.sourceEnd = sourceOffset + rawCursor + entityLen;
            // Even when the decoded characters take as many bytes as the
            // entity, as `∾̳` and `&acE;` do, they are not one for one.
            s.linear = false;
            PushSegment(out, s);
            r += len(decoded);
            rawCursor += entityLen;
            continue;
        }
        int cl = Utf8LeadLen((uint8_t)rendered.s[r]);
        if (r + cl > len(rendered)) cl = len(rendered) - r;
        const char* ch = rendered.s + r;
        int rendEnd = r + cl;
        int relStart = -1;
        int sourceLen = 0;
        bool space = cl == 1 && ch[0] == ' ';
        if (space && rawCursor >= whitespaceEnd) {
            // Reuse this boundary while consuming a run of literal spaces.
            // Otherwise a long horizontal-whitespace run also costs O(n^2).
            whitespaceEnd = rawCursor;
            while (whitespaceEnd < len(raw) && (raw.s[whitespaceEnd] == ' ' ||
                                                raw.s[whitespaceEnd] == '\t')) {
                whitespaceEnd++;
            }
        }
        if (space && whitespaceEnd < len(raw) &&
            (raw.s[whitespaceEnd] == '\n' || raw.s[whitespaceEnd] == '\r')) {
            // A soft break rendered as a space: the line ending it stood for.
            relStart = whitespaceEnd - rawCursor;
            sourceLen =
                (whitespaceEnd + 1 < len(raw) && raw.s[whitespaceEnd] == '\r' &&
                 raw.s[whitespaceEnd + 1] == '\n')
                    ? 2
                    : 1;
        } else if (cl == 1 && ch[0] == '\n' && len(remainder) > 0 &&
                   remainder.s[len(remainder) - 1] == '\n' &&
                   rawCursor >= finalLineStart) {
            // A hard break is the whole of its syntax.
            relStart = 0;
            sourceLen = len(remainder);
        } else if (decodeEscapes && len(remainder) > cl &&
                   remainder.s[0] == '\\' &&
                   memcmp(remainder.s + 1, ch, (size_t)cl) == 0) {
            // An escape maps whole.
            relStart = 0;
            sourceLen = 1 + cl;
        } else if (StartsWithBytes(remainder, ch, cl)) {
            relStart = 0;
            sourceLen = cl;
        } else {
            int found = SourceCharOffset(raw, rawCursor, ch, cl, &positions);
            if (found < 0) {
                // Decoded entities and other source-only syntax have no exact
                // rendered-byte mapping. Leave a rendered gap for this
                // character, but keep aligning later characters in the node.
                r = rendEnd;
                continue;
            }
            relStart = found - rawCursor;
            sourceLen = cl;
        }
        int sourceStart = rawCursor + relStart;
        int sourceEnd = sourceStart + sourceLen;
        SourceSegment s;
        s.renderedStart = r;
        s.renderedEnd = rendEnd;
        s.sourceStart = sourceOffset + sourceStart;
        s.sourceEnd = sourceOffset + sourceEnd;
        s.linear = sourceLen == cl;
        PushSegment(out, s);
        rawCursor = sourceEnd;
        r = rendEnd;
    }
}

// The node's slice of the source, when the span is inside it.
static bool MdSourceSlice(MdBuild* b, Span span, Str* raw) {
    if (span.start < 0 || span.end < span.start || span.end > len(b->source)) {
        return false;
    }
    *raw = Str((char*)b->source.s + span.start, span.end - span.start);
    return true;
}

// markdown.rs source_segments / mapped_inline: the segments of a text-like
// node rendered as `rendered`. A text node's span starts after an escape's
// backslash, which is part of what was rendered, so it is taken back in.
static void MdSourceSegments(MdBuild* b, const md::Node* n, Str rendered,
                             bool includePrecedingEscape,
                             Vec<SourceSegment>& out) {
    Span span;
    Str raw;
    if (!MdNodeSpan(b, n, &span) || !MdSourceSlice(b, span, &raw)) {
        return;
    }
    AlignedSourceSegments(b->a, raw, rendered, span.start, true, true, out);
    // The text node of an escaped character starts after its backslash. The
    // backslash and the character map as a whole; the rest of the run stays
    // linear.
    if (includePrecedingEscape && span.start >= 1 &&
        b->source.s[span.start - 1] == '\\' && len(out) > 0) {
        int at = out[0].renderedStart;
        int firstCharLen = 0;
        if (at < len(rendered)) {
            firstCharLen = Utf8LeadLen((uint8_t)rendered.s[at]);
            if (at + firstCharLen > len(rendered)) {
                firstCharLen = len(rendered) - at;
            }
        }
        if (out[0].linear &&
            out[0].renderedEnd - out[0].renderedStart > firstCharLen) {
            SourceSegment rest;
            rest.renderedStart = out[0].renderedStart + firstCharLen;
            rest.renderedEnd = out[0].renderedEnd;
            rest.sourceStart = out[0].sourceStart + firstCharLen;
            rest.sourceEnd = out[0].sourceEnd;
            rest.linear = true;
            out[0].renderedEnd = rest.renderedStart;
            out[0].sourceEnd = rest.sourceStart;
            VecInsertAt(out, 1, rest);
        }
        out[0].sourceStart -= 1;
        out[0].linear = false;
    }
}

// markdown.rs code_source_segments: a code node's value against the body of
// its source — past an opening fence's line, and short of a closing fence
// that really closes it.
static void MdCodeSourceSegments(MdBuild* b, const md::Node* n, Str code,
                                 Vec<SourceSegment>& out) {
    Span span;
    Str raw;
    if (!MdNodeSpan(b, n, &span) || !MdSourceSlice(b, span, &raw)) {
        return;
    }
    int lead = 0;
    while (lead < len(raw) && (raw.s[lead] == ' ' || raw.s[lead] == '\t' ||
                               raw.s[lead] == '\n' || raw.s[lead] == '\r')) {
        lead++;
    }
    char fence = 0;
    int fenceLen = 0;
    if (lead < len(raw) && (raw.s[lead] == '`' || raw.s[lead] == '~')) {
        fence = raw.s[lead];
        while (lead + fenceLen < len(raw) && raw.s[lead + fenceLen] == fence) {
            fenceLen++;
        }
        if (fenceLen < 3) {
            fence = 0;
        }
    }
    int bodyStart = 0;
    int bodyEnd = len(raw);
    if (fence) {
        int firstNewline = -1;
        int lastNewline = -1;
        for (int i = 0; i < len(raw); i++) {
            if (raw.s[i] == '\n') {
                if (firstNewline < 0) firstNewline = i;
                lastNewline = i;
            }
        }
        bodyStart = firstNewline < 0 ? len(raw) : firstNewline + 1;
        int lastLine = lastNewline < 0 ? bodyStart : lastNewline + 1;
        int cs = lastLine;
        int ce = len(raw);
        while (cs < ce && (raw.s[cs] == ' ' || raw.s[cs] == '\t' ||
                           raw.s[cs] == '\r' || raw.s[cs] == '\n')) {
            cs++;
        }
        while (ce > cs && (raw.s[ce - 1] == ' ' || raw.s[ce - 1] == '\t' ||
                           raw.s[ce - 1] == '\r' || raw.s[ce - 1] == '\n')) {
            ce--;
        }
        bool closing = ce - cs >= fenceLen;
        for (int i = cs; closing && i < ce; i++) {
            closing = raw.s[i] == fence;
        }
        bodyEnd = closing ? lastLine : len(raw);
    }
    AlignedSourceSegments(b->a,
                          Str((char*)raw.s + bodyStart, bodyEnd - bodyStart),
                          code, span.start + bodyStart, false, false, out);
}

// A node's strings are ArenaStr — an offset into the arena the tree was
// parsed into, which is the builder's own. This reads one back.
// One of a node's strings, or an empty Str when it does not carry that one.
static Str V(MdBuild* b, const md::Node* n, md::NodeStrKind k) {
    return md::NodeGetStr(b->a, n, k);
}

static MdNode* Push(MdBuild* b, MdKind k) {
    MdNode* n = ArenaNew<MdNode>(b->a);
    n->kind = k;
    n->parent = b->cur;
    if (b->cur->last) {
        b->cur->last->next = n;
    } else {
        b->cur->first = n;
    }
    b->cur->last = n;
    b->cur = n;
    return n;
}

static void Pop(MdBuild* b) {
    if (b->cur->parent) {
        b->cur = b->cur->parent;
    }
}

// A new run at the end of the current block, carrying the marks, the wash and
// the link in force.
static MdRun* NewRun(MdBuild* b) {
    MdNode* n = b->cur;
    MdRun* r = ArenaNew<MdRun>(b->a);
    r->marks = b->marks;
    r->script = b->script;
    r->highlight = b->highlight;
    r->hasHighlight = b->hasHighlight;
    r->href = b->href;
    r->linkTitle = b->linkTitle;
    if (n->runLast) {
        n->runLast->next = r;
    } else {
        n->runFirst = r;
    }
    n->runLast = r;
    return r;
}

static void AddMdSoftBreakRanges(Arena* a, MdRun* run, const Vec<Span>* ranges,
                                 int offset) {
    if (!ranges || !len(*ranges)) return;
    int existing = run->softBreakRangeCount;
    int total = existing + len(*ranges);
    auto* all = TextArenaArray<Span>(a, total);
    if (!all) return;
    for (int i = 0; i < existing; ++i) all[i] = run->softBreakRanges[i];
    for (int i = 0; i < len(*ranges); ++i) {
        Span range = (*ranges)[i];
        all[existing + i] = {range.start + offset, range.end + offset};
    }
    run->softBreakRanges = all;
    run->softBreakRangeCount = total;
}

// Appends to the run being built when the marks match and the text is the
// next byte of the source; otherwise starts a new run. Most of a paragraph is
// one uninterrupted stretch of source, so this usually collapses to one run
// pointing straight at the tree's text with nothing copied.
//
// `segments` are the piece's source segments in its own offsets. A run that
// grows keeps the ones it had and takes the new piece's after them, shifted
// by what it already held — merge_children_with_mark's
// `merged_source_segments`.
static void AddText(MdBuild* b, Str s,
                    const Vec<SourceSegment>* segments = nullptr,
                    const Vec<Span>* softBreakRanges = nullptr) {
    if (len(s) <= 0) {
        return;
    }
    int added = segments ? len(segments) : 0;
    MdNode* n = b->cur;
    MdRun* r = n->runLast;
    // A different wash is a different run, or two adjacent <mark>s would
    // paint as one.
    bool sameWash = r && r->hasHighlight == b->hasHighlight &&
                    (!r->hasHighlight || RgbaEq(r->highlight, b->highlight));
    if (r && !r->imgSrc.s && !r->hasCustom && r->marks == b->marks &&
        r->script == b->script && sameWash && r->href.s == b->href.s &&
        r->text.s + len(r->text) == s.s) {
        if (added > 0) {
            int total = r->segmentCount + added;
            SourceSegment* merged = TextArenaArray<SourceSegment>(b->a, total);
            if (merged) {
                for (int i = 0; i < r->segmentCount; i++) {
                    merged[i] = r->segments[i];
                }
                for (int i = 0; i < added; i++) {
                    SourceSegment seg = (*segments)[i];
                    seg.renderedStart += len(r->text);
                    seg.renderedEnd += len(r->text);
                    merged[r->segmentCount + i] = seg;
                }
                r->segments = merged;
                r->segmentCount = total;
            }
        }
        AddMdSoftBreakRanges(b->a, r, softBreakRanges, len(r->text));
        r->text.len += len(s);
        return;
    }
    r = NewRun(b);
    r->text = s;
    AddMdSoftBreakRanges(b->a, r, softBreakRanges, 0);
    if (added > 0) {
        SourceSegment* copy = TextArenaArray<SourceSegment>(b->a, added);
        if (copy) {
            for (int i = 0; i < added; i++) {
                copy[i] = (*segments)[i];
            }
            r->segments = copy;
            r->segmentCount = added;
        }
    }
}

// node.rs InlineNode::image: an image sits in the flow beside the words,
// carrying the marks in force — an image inside a link is a link.
static void AddImage(MdBuild* b, Str src, Str alt, float w, float h,
                     const md::Node* node = nullptr, Str title = {},
                     VerticalAlign align = VerticalAlign::Baseline,
                     float wFrac = 0, float hFrac = 0) {
    if (len(src) <= 0) {
        return;
    }
    MdRun* r = NewRun(b);
    // ImageNode::span, which selected_source_range takes in whole.
    r->hasImgSpan = node && MdNodeSpan(b, node, &r->imgSpan);
    r->imgSrc = src;
    r->imgTitle = title;
    r->text = alt;
    r->imgW = w;
    r->imgH = h;
    r->imgWFrac = wFrac;
    r->imgHFrac = hFrac;
    r->imgAlign = align;
}

static void AddCustomInline(MdBuild* b, const MarkdownNode& custom,
                            const md::Node* node) {
    MdRun* r = NewRun(b);
    r->custom = custom;
    // parse_paragraph: `custom.set_span(span)`, the claimed node's position.
    r->custom.hasSpan = MdNodeSpan(b, node, &r->custom.span);
    r->custom.name = StrDup(b->a, custom.name);
    r->custom.text = StrDup(b->a, custom.text);
    r->custom.markdown = StrDup(b->a, custom.markdown);
    // with_inline_source: an object that names no text or Markdown of its
    // own stands for the source it was parsed from — what as_markdown and
    // the copy answer, `$x^2$` for a formula that only set its text.
    Span span = r->custom.span;
    if (r->custom.hasSpan && span.start >= 0 && span.start <= span.end &&
        span.end <= len(b->source)) {
        Str source = Str(b->source.s + span.start, span.end - span.start);
        // An explicit empty text copies nothing. Only a plugin that never
        // called Text() takes the source.
        if (!r->custom.textSet && len(r->custom.text) == 0) {
            r->custom.text = StrDup(b->a, source);
        }
        if (len(r->custom.markdown) == 0) {
            r->custom.markdown = StrDup(b->a, source);
        }
    }
    // Paragraph::text includes an inline object's atomic plain-text value.
    // Keeping it on the run also makes table sizing, dumping and accessibility
    // see the same content as the renderer.
    r->text = r->custom.text;
    r->hasCustom = true;
}

// "&amp;" -> "&". Returns the entity unchanged when it is not one the crate's
// table knows. Kept as the public compatibility helper; both parsers decode
// character references before their trees reach the GPUI projection.
Str MdDecodeEntity(Arena* a, Str e) {
    if (len(e) < 3 || e.s[0] != '&' || e.s[len(e) - 1] != ';') {
        return e;
    }
    Str body((char*)e.s + 1, len(e) - 2);
    Str value;
    if (len(body) > 1 && body.s[0] == '#') {
        if (body.s[1] == 'x' || body.s[1] == 'X') {
            value =
                md::DecodeNumeric(a, Str((char*)body.s + 2, len(body) - 2), 16);
        } else {
            value =
                md::DecodeNumeric(a, Str((char*)body.s + 1, len(body) - 1), 10);
        }
    } else {
        value = md::DecodeNamed(a, body);
    }
    return value.s ? value : e;
}

// markdown.rs inline_html_tag: whether a raw inline tag closes, its
// lower-cased name, and the attribute tail after that name. False for
// anything that is not one plain tag, a self-closing one included.
static bool MdInlineHtmlTag(Str v, bool* closing, char* name, int cap,
                            Str* attrs, bool allowSelfClosing = false) {
    int s = 0;
    int e = len(v);
    auto space = [](char c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r';
    };
    while (s < e && space(v.s[s])) {
        s++;
    }
    while (e > s && space(v.s[e - 1])) {
        e--;
    }
    if (attrs) *attrs = {};
    if (e - s < 2 || v.s[s] != '<' || v.s[e - 1] != '>') {
        return false;
    }
    s++;
    e--;
    if (e > s && v.s[e - 1] == '/') {
        if (!allowSelfClosing) return false;
        e--;
    }
    *closing = s < e && v.s[s] == '/';
    if (*closing) {
        s++;
    }
    int n = 0;
    while (s < e && n < cap - 1) {
        char c = v.s[s];
        bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                     (c >= '0' && c <= '9');
        if (!alnum) {
            break;
        }
        name[n++] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
        s++;
    }
    name[n] = 0;
    if (attrs && n > 0) {
        int as = s;
        int ae = e;
        while (as < ae && space(v.s[as])) as++;
        while (ae > as && space(v.s[ae - 1])) ae--;
        *attrs = Str((char*)v.s + as, ae - as);
    }
    return n > 0;
}

// markdown.rs inline_html_mark: the formatting tags this renderer pairs.
// `<mark>` carries its wash separately; the bit is what the pairing sees.
static uint8_t MdInlineHtmlMark(const char* name) {
    if (!strcmp(name, "strong") || !strcmp(name, "b")) return MdBold;
    if (!strcmp(name, "em") || !strcmp(name, "i") || !strcmp(name, "var"))
        return MdItalic;
    if (!strcmp(name, "u") || !strcmp(name, "ins")) return MdUnderline;
    if (!strcmp(name, "code") || !strcmp(name, "kbd") ||
        !strcmp(name, "samp") || !strcmp(name, "tt")) {
        return MdCode;
    }
    if (!strcmp(name, "a")) return MdLink;
    if (!strcmp(name, "s") || !strcmp(name, "del") || !strcmp(name, "strike"))
        return MdDel;
    if (!strcmp(name, "mark")) return MdHighlight;
    return 0;
}

// markdown.rs inline_html_attr. False when a quoted value runs off the end
// of the tag, which aborts the scan the way `?` does. *value stays empty
// when `name` is absent.
static bool MdInlineHtmlAttr(Str attrs, const char* name, Str* value) {
    if (value) *value = {};
    if (!name || !value) return false;
    if (!attrs.s || len(attrs) <= 0) return true;
    int i = 0;
    int n = len(attrs);
    int nameLen = (int)strlen(name);
    auto space = [](char c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r';
    };
    while (i < n) {
        while (i < n && space(attrs.s[i])) i++;
        if (i >= n) break;
        int keyStart = i;
        while (i < n && !space(attrs.s[i]) && attrs.s[i] != '=' &&
               attrs.s[i] != '/' && attrs.s[i] != '>') {
            i++;
        }
        if (i == keyStart) break;
        Str key(attrs.s + keyStart, i - keyStart);
        while (i < n && space(attrs.s[i])) i++;
        Str val(attrs.s + i, 0);
        if (i < n && attrs.s[i] == '=') {
            i++;
            while (i < n && space(attrs.s[i])) i++;
            if (i < n && (attrs.s[i] == '"' || attrs.s[i] == '\'')) {
                char q = attrs.s[i++];
                int vs = i;
                while (i < n && attrs.s[i] != q) i++;
                if (i >= n) return false;
                val = Str(attrs.s + vs, i - vs);
                i++;
            } else {
                int vs = i;
                while (i < n && !space(attrs.s[i])) i++;
                val = Str(attrs.s + vs, i - vs);
            }
        }
        if (len(key) == nameLen && StrEqI(key, Str(name, nameLen))) {
            *value = val;
            return true;
        }
    }
    return true;
}

// One inline tag inside a paragraph. The markdown parser hands `<b>` over as
// an mdast Html node and leaves the meaning to us; Rust reaches the same tags
// through html5ever, since markdown.rs sends the node to format::html. A raw
// HTML *block* is a node of its own and is parsed whole, below.
static void MdInlineHtml(MdBuild* b, Str tag) {
    if (b->cur->kind == MdKind::Html) {
        // Inside a raw HTML block every byte is source, tags included.
        AddText(b, tag);
        return;
    }
    // A formatting tag with its partner among the siblings was paired by
    // MdInlineItems and never reaches here. One without a partner is parsed
    // alone in Rust, which yields an empty element that is dropped.
    bool closing = false;
    char name[16];
    if (MdInlineHtmlTag(tag, &closing, name, (int)sizeof name, nullptr, true) &&
        MdInlineHtmlMark(name)) {
        return;
    }
    HtmlInlineTag t = HtmlParseInlineTag(b->a, tag);
    if (!t.known) {
        // An unknown tag is dropped, the way Rust drops what its own
        // vocabulary does not cover.
        return;
    }
    if (t.isBreak) {
        AddText(b, StrL("\n"));
        return;
    }
    if (t.isImage) {
        AddImage(b, t.src, t.alt, t.width, t.height, nullptr, {}, t.imgAlign,
                 t.widthFrac, t.heightFrac);
        return;
    }
    if (t.close) {
        b->marks = (uint8_t)(b->marks & ~t.mark);
        if (t.mark & MdLink) {
            b->href = {};
            b->linkTitle = {};
        }
        return;
    }
    b->marks = (uint8_t)(b->marks | t.mark);
    if (t.mark & MdLink) {
        b->href = t.href;
        b->linkTitle = t.linkTitle;
    }
}

// ─── the mdast walk ───────────────────────────────────────────────────────

static void MdInlineNode(MdBuild* b, const md::Node* n);
static bool MdClaimedInline(MdBuild* b, const md::Node* n, MarkdownNode* out);

// One inline sibling, and the position table its span is read from: the
// document's, or that of an unclaimed math span re-parsed as prose.
struct MdInlineItem {
    const md::Node* node = nullptr;
    const md::NodePositions* positions = nullptr;
    int32_t shift = 0;
};

static bool MdItemTag(MdBuild* b, const MdInlineItem& item, bool* closing,
                      char* name, int cap, Str* attrs = nullptr) {
    return item.node->kind == md::NodeKind::Html &&
           MdInlineHtmlTag(V(b, item.node, md::NodeStrKind::Value), closing,
                           name, cap, attrs);
}

static void AddMdQuoteMark(MdBuild* b, const MdInlineItem& item, Str mark) {
    b->positions = item.positions;
    b->posShift = item.shift;
    Vec<SourceSegment> map;
    Span span;
    if (MdNodeSpan(b, item.node, &span)) {
        VecAppend(map,
                  SourceSegment{0, len(mark), span.start, span.end, false});
    }
    AddText(b, mark, &map);
}

// markdown.rs matching_close_tag: the sibling that closes the tag opened at
// `open`, counting nested tags of the same name. -1 when none does.
static int MdMatchingCloseTag(MdBuild* b, const MdInlineItem* items, int count,
                              int open, const char* name) {
    int depth = 0;
    for (int i = open + 1; i < count; i++) {
        bool closing = false;
        char tag[16];
        if (!MdItemTag(b, items[i], &closing, tag, (int)sizeof tag) ||
            strcmp(tag, name) != 0) {
            continue;
        }
        if (!closing) {
            depth++;
        } else if (depth == 0) {
            return i;
        } else {
            depth--;
        }
    }
    return -1;
}

// markdown.rs inline_groups / parse_inline_children. CommonMark hands each
// raw inline tag over as its own Html node, so `<strong>x</strong>` arrives
// as three siblings; a formatting tag with its closing tag among them marks
// what lies between, the way `**x**` does.
static void MdInlineItems(MdBuild* b, const MdInlineItem* items, int count) {
    const md::NodePositions* savedPositions = b->positions;
    int32_t savedShift = b->posShift;
    for (int i = 0; i < count; i++) {
        b->positions = items[i].positions;
        b->posShift = items[i].shift;
        bool closing = false;
        char name[16];
        Str attrs = {};
        if (b->cur->kind != MdKind::Html &&
            MdItemTag(b, items[i], &closing, name, (int)sizeof name, &attrs) &&
            !closing) {
            uint8_t mark = MdInlineHtmlMark(name);
            TextScript script = HtmlScriptTag(Str(name));
            Str href;
            if ((mark & MdLink) &&
                (!MdInlineHtmlAttr(attrs, "href", &href) || len(href) == 0)) {
                mark = 0;
            }
            bool quote = strcmp(name, "q") == 0;
            int close = mark || script != TextScript::None || quote
                            ? MdMatchingCloseTag(b, items, count, i, name)
                            : -1;
            if (close >= 0 && quote) {
                HtmlQuoteMarks marks = HtmlQuotesForDepth(b->quoteDepth);
                AddMdQuoteMark(b, items[i], marks.open);
                ++b->quoteDepth;
                MdInlineItems(b, items + i + 1, close - i - 1);
                --b->quoteDepth;
                AddMdQuoteMark(b, items[close], marks.close);
                i = close;
                continue;
            }
            if (close >= 0) {
                uint8_t saved = b->marks;
                TextScript savedScript = b->script;
                Str savedHref = b->href;
                Str savedLinkTitle = b->linkTitle;
                Rgba savedHighlight = b->highlight;
                bool savedHasHighlight = b->hasHighlight;
                b->marks = (uint8_t)(b->marks | mark);
                if (script != TextScript::None) b->script = script;
                if (mark & MdLink) {
                    b->href = DecodeEntities(b->a, href);
                    MdInlineHtmlAttr(attrs, "title", &b->linkTitle);
                    b->linkTitle = DecodeEntities(b->a, b->linkTitle);
                }
                if (mark & MdHighlight) {
                    Str colorAttr;
                    Str styleAttr;
                    bool colorOk = MdInlineHtmlAttr(attrs, "color", &colorAttr);
                    bool styleOk = MdInlineHtmlAttr(attrs, "style", &styleAttr);
                    b->highlight =
                        MarkColorFromValues(colorOk ? colorAttr : Str{},
                                            styleOk ? styleAttr : Str{});
                    b->hasHighlight = true;
                }
                MdInlineItems(b, items + i + 1, close - i - 1);
                b->marks = saved;
                b->script = savedScript;
                b->href = savedHref;
                b->linkTitle = savedLinkTitle;
                b->highlight = savedHighlight;
                b->hasHighlight = savedHasHighlight;
                i = close;
                continue;
            }
        }
        MdInlineNode(b, items[i].node);
    }
    b->positions = savedPositions;
    b->posShift = savedShift;
}

// markdown.rs may_hold_inline_markup: a cheap gate before re-parsing. Every
// inline construct starts with one of these bytes or is a GFM autolink
// literal.
static bool MdMayHoldInlineMarkup(Str literal) {
    for (int i = 0; i < len(literal); i++) {
        switch (literal.s[i]) {
            case '<':
            case '*':
            case '_':
            case '[':
            case '`':
            case '~':
            case '\\':
            case '!':
            case '&':
                return true;
            default:
                break;
        }
    }
    return FindBytes(literal, "://", 3) >= 0 ||
           FindBytes(literal, "www.", 4) >= 0;
}

// markdown.rs flatten_unclaimed_math / reparse_as_prose. Math parsing is on
// by default, so prose that merely holds two dollar signs parses as inline
// math. An unclaimed span whose source holds markup is re-parsed without the
// math constructs, and its inline children take its place among the
// siblings, measured from where the span starts. Plain prose keeps the
// literal node. Answers the re-parse's position table, which the caller
// frees, or null.
static md::NodePositions* MdReparseAsProse(MdBuild* b, const md::Node* n,
                                           Vec<MdInlineItem>& out) {
    Span span;
    Str literal;
    if (!MdNodeSpan(b, n, &span) || !MdSourceSlice(b, span, &literal) ||
        !MdMayHoldInlineMarkup(literal)) {
        return nullptr;
    }
    md::ParseOptions options = md::ParseOptions::Gfm();
    options.constructs.mathText = false;
    options.constructs.mathFlow = false;
    if (b->extensions && b->extensions->disableRawHtml) {
        options.constructs.htmlFlow = options.constructs.htmlText = false;
    }
    md::NodePositions* positions = new md::NodePositions();
    md::Node* root = md::ToMdast(b->a, literal, options, positions);
    if (!root) {
        delete positions;
        return nullptr;
    }
    const md::Node* paragraph = nullptr;
    int blocks = 0;
    for (const md::Node* child : md::NodeKids(b->a, root)) {
        paragraph = child;
        blocks++;
    }
    bool allText = true;
    if (blocks == 1 && paragraph->kind == md::NodeKind::Paragraph) {
        for (const md::Node* child : md::NodeKids(b->a, paragraph)) {
            allText = allText && child->kind == md::NodeKind::Text;
        }
    }
    if (blocks != 1 || paragraph->kind != md::NodeKind::Paragraph || allText) {
        delete positions;
        return nullptr;
    }
    for (const md::Node* child : md::NodeKids(b->a, paragraph)) {
        MdInlineItem item;
        item.node = child;
        item.positions = positions;
        item.shift = span.start;
        VecAppend(out, item);
    }
    return positions;
}

static void MdInlineChildren(MdBuild* b, const md::Node* n) {
    Vec<MdInlineItem> items;
    Vec<md::NodePositions*> reparsed;
    for (const md::Node* child : md::NodeKids(b->a, n)) {
        MarkdownNode claimed;
        if (child->kind == md::NodeKind::InlineMath &&
            !MdClaimedInline(b, child, &claimed)) {
            if (md::NodePositions* p = MdReparseAsProse(b, child, items)) {
                VecAppend(reparsed, p);
                continue;
            }
        }
        MdInlineItem item;
        item.node = child;
        item.positions = b->positions;
        item.shift = b->posShift;
        VecAppend(items, item);
    }
    MdInlineItems(b, items.els, len(items));
    for (int i = 0; i < len(reparsed); i++) {
        delete reparsed[i];
    }
    VecReset(reparsed);
    VecReset(items);
}

// The children of `n` with `mark` added to whatever is already in force,
// which is markdown.rs's merge_children_with_mark.
static void MdMarked(MdBuild* b, const md::Node* n, uint8_t mark) {
    uint8_t saved = b->marks;
    b->marks = (uint8_t)(b->marks | mark);
    MdInlineChildren(b, n);
    b->marks = saved;
}

// The first `[id]: url` for this identifier. Definitions are collected
// before any inline is folded, so a reference may precede its definition,
// and a later duplicate does not replace the first.
static const MdDef* MdDefFind(MdBuild* b, Str identifier) {
    for (const MdDef& def : b->defs) {
        if (StrEq(def.identifier, identifier)) {
            return &def;
        }
    }
    return nullptr;
}

static MdFootnote* MdFootnoteFind(MdBuild* b, Str identifier) {
    int lo = 0;
    int hi = len(b->footnotes);
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (StrCmp(b->footnotes[mid].identifier, identifier) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < len(b->footnotes) &&
                   StrEq(b->footnotes[lo].identifier, identifier)
               ? &b->footnotes[lo]
               : nullptr;
}

static Str MdFootnoteLink(Arena* a, int number, int reference = 0) {
    if (reference == 0) return StrDup(a, fmt("#fn-%d", number));
    if (reference == 1) return StrDup(a, fmt("#fnref-%d", number));
    return StrDup(a, fmt("#fnref-%d-%d", number, reference));
}

static void MdFootnoteCall(MdBuild* b, const md::Node* n) {
    Str identifier = V(b, n, md::NodeStrKind::Identifier);
    MdFootnote* note = MdFootnoteFind(b, identifier);
    Span span;
    bool hasSpan = MdNodeSpan(b, n, &span);
    if (!note) {
        Str literal;
        if (!hasSpan || !MdSourceSlice(b, span, &literal))
            literal = StrDup(b->a, fmt("[^%s]", identifier));
        Vec<SourceSegment> segments;
        MdSourceSegments(b, n, literal, false, segments);
        AddText(b, literal, &segments);
        return;
    }
    if (!note->number) {
        VecAppend(b->numberedFootnotes, (int)(note - b->footnotes.els));
        note->number = len(b->numberedFootnotes);
    }
    auto* ref = ArenaNew<MdFootnoteReference>(b->a);
    ref->source = span;
    ref->hasSource = hasSpan;
    if (note->last)
        note->last->next = ref;
    else
        note->first = ref;
    note->last = ref;
    Str label = StrDup(b->a, fmt("%d", note->number));
    Vec<SourceSegment> segments;
    if (hasSpan)
        VecAppend(segments,
                  SourceSegment{0, len(label), span.start, span.end, false});
    uint8_t marks = b->marks;
    TextScript script = b->script;
    Str href = b->href;
    Str title = b->linkTitle;
    b->marks |= MdLink;
    b->script = TextScript::Super;
    b->href = MdFootnoteLink(b->a, note->number);
    b->linkTitle = {};
    AddText(b, label, &segments);
    b->marks = marks;
    b->script = script;
    b->href = href;
    b->linkTitle = title;
}

// Whether an inline plugin claims `n`, and what it made of it.
static bool MdClaimedInline(MdBuild* b, const md::Node* n, MarkdownNode* out) {
    if (!b->extensions) {
        return false;
    }
    MarkdownParseContext context;
    context.arena = b->a;
    context.source = b->parsed;
    context.positions = b->positions;
    for (int i = 0; i < len(b->extensions->inlineParsers); i++) {
        const MarkdownBlockParser& parser = b->extensions->inlineParsers[i];
        if (parser.fn && parser.fn(n, &context, parser.data, out)) {
            return true;
        }
    }
    return false;
}

// markdown.rs is_east_asian_wide. Hangul keeps the inter-word space.
static bool MarkdownEastAsianWide(uint32_t c) {
    return (c >= 0x2E80 && c <= 0x2FFF) || (c >= 0x3000 && c <= 0x303E) ||
           (c >= 0x3041 && c <= 0x312F) || (c >= 0x3190 && c <= 0x33FF) ||
           (c >= 0x3400 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0xA4CF) ||
           (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFE30 && c <= 0xFE4F) ||
           (c >= 0xFF01 && c <= 0xFF9F) || (c >= 0xFFE0 && c <= 0xFFE6) ||
           (c >= 0x1AFF0 && c <= 0x1B2FF) || (c >= 0x20000 && c <= 0x3FFFD);
}

// Fold prose whitespace after mdast has separated hard breaks and code
// nodes. A soft break between wide East Asian characters joins them.
static Str CollapseMarkdownSpace(Arena* a, Str value, Vec<Span>* softBreaks) {
    bool spaced = false;
    int changed = 0;
    for (; changed < len(value); changed++) {
        char c = value.s[changed];
        if ((c == ' ' && spaced) || c == '\t' || c == '\n' || c == '\r') {
            break;
        }
        spaced = c == ' ';
    }
    if (changed == len(value)) return value;
    StrBuilder text(a);
    text.Reserve(len(value));
    auto isSpace = [](char c) { return c == ' ' || c == '\t'; };
    auto append = [&](int start, int end) {
        for (int i = start; i < end; ++i) {
            if (!isSpace(value.s[i]))
                text.AppendChar(value.s[i]);
            else if (text.LastChar() != ' ')
                text.AppendChar(' ');
        }
    };
    int start = 0;
    for (int i = 0; i < len(value); ++i) {
        char c = value.s[i];
        if (c != '\n' && c != '\r') continue;
        append(start, i);
        if (c == '\r' && i + 1 < len(value) && value.s[i + 1] == '\n') ++i;
        start = i + 1;
        int next = start;
        while (next < len(value) && isSpace(value.s[next])) ++next;
        int end = len(text);
        if (end > 0 && text.LastChar() == ' ') --end;
        uint32_t before = 0;
        uint32_t after = 0;
        Str line(text.els, end);
        if (end > 0) Utf8At(line, Utf8Prev(line, end), &before);
        if (next < len(value)) Utf8At(value, next, &after);
        if (MarkdownEastAsianWide(before) && MarkdownEastAsianWide(after)) {
            if (end < len(text)) text.RemoveLast();
            for (int j = len(*softBreaks) - 1;
                 j >= 0 && (*softBreaks)[j].end > end; --j)
                (*softBreaks)[j] = {end, end};
            VecAppend(*softBreaks, Span{end, end});
            i = next - 1;
            start = next;
        } else {
            if (text.LastChar() != ' ') text.AppendChar(' ');
            VecAppend(*softBreaks, Span{len(text) - 1, len(text)});
        }
    }
    append(start, len(value));
    return text.TakeStr();
}

static void MdInlineNode(MdBuild* b, const md::Node* n) {
    MarkdownNode custom;
    if (MdClaimedInline(b, n, &custom)) {
        AddCustomInline(b, custom, n);
        return;
    }
    switch (n->kind) {
        case md::NodeKind::Text: {
            Vec<Span> softBreaks;
            Str rendered = CollapseMarkdownSpace(
                b->a, V(b, n, md::NodeStrKind::Value), &softBreaks);
            Vec<SourceSegment> segments;
            MdSourceSegments(b, n, rendered, true, segments);
            AddText(b, rendered, &segments, &softBreaks);
            break;
        }
        case md::NodeKind::Emphasis:
            MdMarked(b, n, MdItalic);
            break;
        case md::NodeKind::Strong:
            MdMarked(b, n, MdBold);
            break;
        case md::NodeKind::Delete:
            MdMarked(b, n, MdDel);
            break;
        case md::NodeKind::InlineCode:
        case md::NodeKind::InlineMath: {
            uint8_t saved = b->marks;
            if (n->kind == md::NodeKind::InlineCode) {
                b->marks = (uint8_t)(b->marks | MdCode);
                Str value = V(b, n, md::NodeStrKind::Value);
                Vec<SourceSegment> segments;
                MdCodeSourceSegments(b, n, value, segments);
                AddText(b, value, &segments);
            } else {
                // Math parsing is on by default. An unclaimed node remains
                // literal prose rather than silently losing its delimiters
                // or changing to inline-code styling: its own source, or
                // `$value$` when the parse kept no position.
                Span span;
                Str literal;
                if (!MdNodeSpan(b, n, &span) ||
                    !MdSourceSlice(b, span, &literal)) {
                    Str value = V(b, n, md::NodeStrKind::Value);
                    StrBuilder built(b->a);
                    built.AppendChar('$');
                    built.Append(value);
                    built.AppendChar('$');
                    literal = built.TakeStr();
                } else {
                    literal = StrDup(b->a, literal);
                }
                Vec<SourceSegment> segments;
                MdSourceSegments(b, n, literal, false, segments);
                AddText(b, literal, &segments);
            }
            b->marks = saved;
            break;
        }
        case md::NodeKind::Break: {
            // CommonMark hard breaks start a new row of the inline flow.
            Vec<SourceSegment> segments;
            MdSourceSegments(b, n, StrL("\n"), false, segments);
            AddText(b, StrL("\n"), &segments);
            break;
        }
        case md::NodeKind::Link:
        case md::NodeKind::LinkReference: {
            Str saved = b->href;
            Str savedTitle = b->linkTitle;
            if (n->kind == md::NodeKind::Link) {
                b->href = V(b, n, md::NodeStrKind::Url);
                b->linkTitle = V(b, n, md::NodeStrKind::Title);
            } else {
                const MdDef* definition =
                    MdDefFind(b, V(b, n, md::NodeStrKind::Identifier));
                b->href = definition ? definition->url : Str{};
                b->linkTitle = definition ? definition->title : Str{};
            }
            MdMarked(b, n, MdLink);
            b->href = saved;
            b->linkTitle = savedTitle;
            break;
        }
        case md::NodeKind::Image:
            AddImage(b, V(b, n, md::NodeStrKind::Url),
                     V(b, n, md::NodeStrKind::Alt), 0, 0, n,
                     V(b, n, md::NodeStrKind::Title));
            break;
        case md::NodeKind::ImageReference: {
            // markdown.rs parse_paragraph ImageReference: a definition
            // resolves to the image. The parser emits the reference even
            // when nothing defines it, so a miss stays the source the
            // author wrote. paragraph.text() is that source.
            const MdDef* def =
                MdDefFind(b, V(b, n, md::NodeStrKind::Identifier));
            if (def) {
                AddImage(b, def->url, V(b, n, md::NodeStrKind::Alt), 0, 0, n,
                         def->title);
            } else {
                Span span;
                Str raw;
                if (MdNodeSpan(b, n, &span) && MdSourceSlice(b, span, &raw)) {
                    Vec<SourceSegment> segments;
                    MdSourceSegments(b, n, raw, false, segments);
                    AddText(b, raw, &segments);
                }
            }
            break;
        }
        case md::NodeKind::FootnoteReference:
            MdFootnoteCall(b, n);
            break;
        case md::NodeKind::Html:
            MdInlineHtml(b, V(b, n, md::NodeStrKind::Value));
            break;
        default:
            // Anything else is not inline content; Rust warns and drops it.
            break;
    }
}

static void TrimMarkdownRunStart(Arena* a, MdRun* run, int count) {
    run->text = Str(run->text.s + count, len(run->text) - count);
    for (int i = 0; i < run->softBreakRangeCount; ++i) {
        Span& range = run->softBreakRanges[i];
        range.start = std::max(0, range.start - count);
        range.end = std::max(0, range.end - count);
    }
    if (!run->segmentCount) return;
    auto* kept = TextArenaArray<SourceSegment>(a, run->segmentCount);
    int keptCount = 0;
    for (int i = 0; kept && i < run->segmentCount; i++) {
        SourceSegment segment = run->segments[i];
        if (segment.renderedEnd <= count) continue;
        if (segment.renderedStart < count) {
            if (!segment.linear) continue;
            segment.sourceStart += count - segment.renderedStart;
            segment.renderedStart = count;
        }
        segment.renderedStart -= count;
        segment.renderedEnd -= count;
        if (segment.sourceStart < segment.sourceEnd) {
            kept[keptCount++] = segment;
        }
    }
    run->segments = kept;
    run->segmentCount = keptCount;
}

// Fold boundaries between runs, for example around a dropped HTML comment
// or after a hard break. Images and custom nodes keep the space around them.
static void NormalizeMarkdownInlineRuns(Arena* a, MdNode* block) {
    bool dropLeading = true;
    MdRun** next = &block->runFirst;
    block->runLast = nullptr;
    while (MdRun* run = *next) {
        if (run->imgSrc.s || run->hasCustom) {
            dropLeading = false;
        } else if (StrEq(run->text, StrL("\n"))) {
            // A rendered line break, marked or not. A newline has no
            // glyphs, and the run after it is trimmed either way.
            dropLeading = true;
        } else {
            int count = 0;
            // This port stores each mark group in its own run, so a
            // code mark starts at byte zero of its run.
            if (dropLeading && !(run->marks & MdCode)) {
                while (count < len(run->text) && (run->text.s[count] == ' ' ||
                                                  run->text.s[count] == '\t')) {
                    count++;
                }
            }
            if (count == len(run->text)) {
                *next = run->next;
                continue;
            }
            if (count > 0) TrimMarkdownRunStart(a, run, count);
            char last = run->text.s[len(run->text) - 1];
            dropLeading = last == ' ' || last == '\t';
        }
        block->runLast = run;
        next = &run->next;
    }
}

// The inline children of n as the runs of the current block.
static void MdInline(MdBuild* b, const md::Node* n) {
    MdInlineChildren(b, n);
    NormalizeMarkdownInlineRuns(b->a, b->cur);
}

static void MdBlockNode(MdBuild* b, const md::Node* n);

enum class HtmlBlockDiv : uint8_t {
    None,
    Open,
    Close
};

static HtmlBlockDiv MdHtmlBlockDiv(MdBuild* b, const md::Node* n,
                                   uint8_t* align) {
    if (n->kind != md::NodeKind::Html) return HtmlBlockDiv::None;
    Str value = StrTrim(V(b, n, md::NodeStrKind::Value));
    if (StrEqI(value, "</div>")) return HtmlBlockDiv::Close;
    if (!StrStartsWithI(value, "<div") || StrFindI(value, "</div") >= 0) {
        return HtmlBlockDiv::None;
    }
    int tagEnd = StrFind(value, ">");
    if (tagEnd < 4) return HtmlBlockDiv::None;
    if (tagEnd > 4 && value.s[tagEnd - 1] == '/') tagEnd--;
    Str attrs(value.s + 4, tagEnd - 4);
    if (len(attrs)) {
        uint32_t first = 0;
        Utf8At(attrs, 0, &first);
        if (!IsUnicodeWhitespace(first)) return HtmlBlockDiv::None;
    }
    *align = HtmlBlockAlignValue(HtmlAttrValue(b->a, attrs, "align"));
    return HtmlBlockDiv::Open;
}

static void MdBlockChildren(MdBuild* b, const md::Node* n) {
    // A top-level block remembers where its source starts, which is what an
    // append parses again from (BlockNode::span on the document's blocks).
    MdNode* parent = b->cur;
    bool top = parent && parent->kind == MdKind::Doc;
    ArenaVec<uint8_t> divAligns;
    for (const md::Node* child : md::NodeKids(b->a, n)) {
        if (child->kind == md::NodeKind::FootnoteDefinition) continue;
        MdNode* before = top ? parent->last : nullptr;
        uint8_t inherited = len(divAligns) ? divAligns[len(divAligns) - 1]
                                           : (uint8_t)MdAlignDefault;
        uint8_t own = MdAlignDefault;
        HtmlBlockDiv div =
            top ? MdHtmlBlockDiv(b, child, &own) : HtmlBlockDiv::None;
        MdBlockNode(b, child);
        if (!top) continue;
        if (div == HtmlBlockDiv::Open) {
            divAligns.Append(b->a, own ? own : inherited);
        } else if (div == HtmlBlockDiv::Close && len(divAligns)) {
            divAligns.Truncate(len(divAligns) - 1);
        }
        parent->needsBlockAlignContext =
            inherited != MdAlignDefault ||
            (div == HtmlBlockDiv::Open && own != MdAlignDefault);
        MdNode* first = before ? before->next : parent->first;
        if (div == HtmlBlockDiv::None && inherited != MdAlignDefault) {
            for (MdNode* c = first; c; c = c->next) {
                if (c->align == MdAlignDefault) c->align = inherited;
            }
        }
        Span span;
        if (MdNodeSpan(b, child, &span)) {
            for (MdNode* c = first; c; c = c->next) {
                c->blockStart = span.start;
            }
            if (first && first == parent->last) first->blockEnd = span.end;
        }
    }
}

// A code block, however the source spelled it: a fence, an indent, math, or
// the document's frontmatter.
//
// `node` is the mdast node for a fence, an indent or math, whose body the
// source segments are measured against; frontmatter has none (markdown.rs
// gives its CodeBlock no segments either).
static void MdCodeBlock(MdBuild* b, Str value, Str lang,
                        const md::Node* node = nullptr) {
    MdNode* n = Push(b, MdKind::Code);
    n->lang = lang;
    if (node) {
        n->meta = V(b, node, md::NodeStrKind::Meta);
    }
    MdSetLeaf(b, n, node);
    Vec<SourceSegment> segments;
    if (node) {
        MdCodeSourceSegments(b, node, value, segments);
    }
    AddText(b, value, &segments);
    Pop(b);
}

// One cell of a GFM table. `source` is the mdast cell; a pad has none, and
// takes no leaf key, because it is not in the document.
static void MdTableCell(MdBuild* b, md::ArenaAlign align, int32_t column,
                        const md::Node* source, bool hasTableSpan,
                        int32_t tableStart, int* ordinal) {
    MdNode* c = Push(b, MdKind::Cell);
    if (source && hasTableSpan) {
        c->leafStart = tableStart;
        c->leafOrdinal = *ordinal + 1;
        (*ordinal)++;
    }
    if (column < md::ArenaAlignCount(b->a, align)) {
        switch (md::ArenaAlignAt(b->a, align, column)) {
            case md::AlignKind::Left:
                c->align = MdAlignLeft;
                break;
            case md::AlignKind::Center:
                c->align = MdAlignCenter;
                break;
            case md::AlignKind::Right:
                c->align = MdAlignRight;
                break;
            case md::AlignKind::None:
                c->align = MdAlignDefault;
                break;
        }
    }
    if (source) {
        MdInline(b, source);
    }
    Pop(b);
}

static void MdTable(MdBuild* b, const md::Node* n) {
    MdNode* table = Push(b, MdKind::Table);
    (void)table;
    // TextLeafKey::table_cell: every cell is known by the table's source
    // start and its place among all the table's cells.
    Span tableSpan;
    bool hasTableSpan = MdNodeSpan(b, n, &tableSpan);
    int ordinal = 0;
    // GFM fixes the column count with the header delimiter. Leave missing
    // cells implicit; AppendTableCells places them on the shared column
    // grid. Excess cells are still dropped.
    md::ArenaAlign align = md::NodePerKind(b->a, n);
    int32_t nCols = md::ArenaAlignCount(b->a, align);
    int32_t rowIndex = 0;
    for (const md::Node* row : md::NodeKids(b->a, n)) {
        int32_t at = rowIndex++;
        if (row->kind != md::NodeKind::TableRow) {
            continue;
        }
        MdNode* r = Push(b, MdKind::Row);
        // mdast has no thead: the first row is the head.
        r->head = at == 0;
        int32_t cellIndex = 0;
        for (const md::Node* cell : md::NodeKids(b->a, row)) {
            if (cell->kind != md::NodeKind::TableCell) {
                continue;
            }
            if (cellIndex >= nCols) {
                break;
            }
            MdTableCell(b, align, cellIndex, cell, hasTableSpan,
                        tableSpan.start, &ordinal);
            cellIndex++;
        }
        Pop(b);
    }
    Pop(b);
}

// Drop the first `count` children of `parent` by rebuilding the sibling
// ring. mdast has no unlink; the dropped nodes stay allocated.
static void MdDropFirstChildren(Arena* a, md::Node* parent, int count) {
    if (!a || !parent || count <= 0 || !parent->lastKid.IsSet()) {
        return;
    }
    md::Node* last = md::NodeLastChild(a, parent);
    md::Node* at = md::NodeFirstChild(a, parent);
    for (int i = 0; i < count; i++) {
        if (!at) {
            parent->lastKid = {};
            return;
        }
        if (at == last) {
            parent->lastKid = {};
            return;
        }
        at = md::ArenaPtrGet(a, at->sibling);
    }
    if (!at) {
        parent->lastKid = {};
        return;
    }
    last->sibling = ArenaPtrOf(a, at);
}

static void MdSetSpanStart(MdBuild* b, const md::Node* n, int32_t start) {
    if (!b->positions || !n) {
        return;
    }
    // The fold owns this table for the duration of the parse. The marker
    // line is not text, so the remainder's span has to start after it or
    // MdSourceSegments maps the marker.
    md::NodePositions* positions = const_cast<md::NodePositions*>(b->positions);
    for (int i = 0; i < len(positions->spans); i++) {
        if (positions->spans[i].node == n) {
            positions->spans[i].start = start;
            return;
        }
    }
}

static Str MdTrimStartSpace(Str s) {
    int i = 0;
    while (i < len(s) && (s.s[i] == ' ' || s.s[i] == '\t')) {
        i++;
    }
    return Str((char*)s.s + i, len(s) - i);
}

// format/markdown.rs take_surface_marker. Only a top-level blockquote, and
// only when a surface is registered. Mutates the mdast paragraph so the
// existing inline fold sees the text after the marker. Returns the stored
// lowercase name, or empty when this quote is not a surface.
static Str TakeSurfaceMarker(MdBuild* b, md::Node* quote) {
    if (!b->extensions || !b->extensions->HasBlockSurfaces() || !b->cur ||
        b->cur->kind != MdKind::Doc) {
        return {};
    }
    md::Node* paragraph = md::NodeFirstChild(b->a, quote);
    if (!paragraph || paragraph->kind != md::NodeKind::Paragraph) {
        return {};
    }
    md::Node* text = md::NodeFirstChild(b->a, paragraph);
    if (!text || text->kind != md::NodeKind::Text) {
        return {};
    }
    Str value = md::NodeGetStr(b->a, text, md::NodeStrKind::Value);
    int nl = -1;
    for (int i = 0; i < len(value); i++) {
        if (value.s[i] == '\n') {
            nl = i;
            break;
        }
    }
    Str line = value;
    bool hasRest = false;
    Str rest = {};
    if (nl >= 0) {
        int lineEnd = nl;
        if (lineEnd > 0 && value.s[lineEnd - 1] == '\r') {
            lineEnd--;
        }
        line = Str((char*)value.s, lineEnd);
        hasRest = true;
        rest = Str((char*)value.s + nl + 1, len(value) - nl - 1);
    }
    int32_t start = 0;
    int32_t end = 0;
    if (!md::NodePosition(b->positions, text, &start, &end)) {
        return {};
    }
    Str parsed = b->parsed;
    if (start < 0 || start > len(parsed)) {
        return {};
    }
    if (start > 0 && parsed.s[start - 1] == '\\') {
        return {};
    }
    if (len(line) > len(parsed) - start ||
        memcmp(parsed.s + start, line.s, (size_t)len(line)) != 0) {
        return {};
    }
    if (len(line) < 4 || line.s[0] != '[' || line.s[1] != '!' ||
        line.s[len(line) - 1] != ']') {
        return {};
    }
    Str written((char*)line.s + 2, len(line) - 3);
    Str name = b->extensions->BlockSurfaceName(written);
    if (len(name) == 0) {
        return {};
    }
    if (hasRest) {
        int nlAt = -1;
        for (int i = start; i < len(parsed); i++) {
            if (parsed.s[i] == '\n') {
                nlAt = i;
                break;
            }
        }
        if (nlAt < 0) {
            return {};
        }
        Str tail((char*)parsed.s + nlAt + 1, len(parsed) - (nlAt + 1));
        Str content = MdTrimStartSpace(tail);
        if (len(content) > 0 && content.s[0] == '>') {
            content = Str((char*)content.s + 1, len(content) - 1);
            content = MdTrimStartSpace(content);
        }
        MdSetSpanStart(b, text, len(parsed) - len(content));
        md::NodeSetStr(b->a, text, md::NodeStrKind::Value, rest);
        if (len(rest) == 0) {
            MdDropFirstChildren(b->a, paragraph, 1);
        }
    } else {
        md::Node* second = md::NodeChild(b->a, paragraph, 1);
        if (!second) {
            MdDropFirstChildren(b->a, paragraph,
                                md::NodeChildCount(b->a, paragraph));
        } else if (second->kind == md::NodeKind::Break) {
            MdDropFirstChildren(b->a, paragraph, 2);
        } else {
            return {};
        }
    }
    md::Node* first = md::NodeFirstChild(b->a, paragraph);
    if (first) {
        int32_t childStart = 0;
        int32_t childEnd = 0;
        if (md::NodePosition(b->positions, first, &childStart, &childEnd)) {
            MdSetSpanStart(b, paragraph, childStart);
        }
    } else {
        MdDropFirstChildren(b->a, quote, 1);
    }
    return name;
}

static void MdBlockNode(MdBuild* b, const md::Node* n) {
    if (b->extensions) {
        MarkdownParseContext context;
        context.arena = b->a;
        context.source = b->parsed;
        context.positions = b->positions;
        for (int i = 0; i < len(b->extensions->blockParsers); i++) {
            const MarkdownBlockParser& parser = b->extensions->blockParsers[i];
            MarkdownNode custom;
            if (!parser.fn || !parser.fn(n, &context, parser.data, &custom)) {
                continue;
            }
            MdNode* node = Push(b, MdKind::Custom);
            node->custom = custom;
            // ast_to_node: `node.set_span(span)`.
            node->custom.hasSpan = MdNodeSpan(b, n, &node->custom.span);
            node->custom.name = StrDup(b->a, custom.name);
            node->custom.text = StrDup(b->a, custom.text);
            node->custom.markdown = StrDup(b->a, custom.markdown);
            Pop(b);
            return;
        }
    }
    switch (n->kind) {
        case md::NodeKind::Paragraph:
            MdSetLeaf(b, Push(b, MdKind::Paragraph), n);
            MdInline(b, n);
            Pop(b);
            break;
        case md::NodeKind::Heading: {
            MdNode* h = Push(b, MdKind::Heading);
            MdSetLeaf(b, h, n);
            uint32_t depth = md::NodePerKind(b->a, n);
            h->level = depth == 0 ? 1 : (uint8_t)depth;
            MdInline(b, n);
            Pop(b);
            break;
        }
        case md::NodeKind::Blockquote: {
            // The tree is ours for this parse. take_surface_marker rewrites
            // the marker paragraph before the children are folded.
            Str surface = TakeSurfaceMarker(b, const_cast<md::Node*>(n));
            if (len(surface) > 0) {
                MdNode* node = Push(b, MdKind::Surface);
                node->surfaceName = StrDup(b->a, surface);
                MdBlockChildren(b, n);
                Pop(b);
                break;
            }
            Push(b, MdKind::Quote);
            MdBlockChildren(b, n);
            Pop(b);
            break;
        }
        case md::NodeKind::List: {
            MdNode* l = Push(b, MdKind::List);
            l->ordered = n->Has(md::NodeOrdered);
            l->start =
                n->Has(md::NodeHasStart) ? (int)md::NodePerKind(b->a, n) : 1;
            MdBlockChildren(b, n);
            Pop(b);
            break;
        }
        case md::NodeKind::ListItem: {
            MdNode* item = Push(b, MdKind::Item);
            // markdown.rs carries mdast's `checked` straight onto the
            // BlockNode. to_mdast has already taken the `[x] ` off the front
            // of the item's first paragraph, so nothing here has to.
            item->hasCheck = n->Has(md::NodeHasChecked);
            item->checked = n->Has(md::NodeChecked);
            // task_marker_span: mdast does not keep the `[ ]` / `[x]`. It
            // opens the item's first paragraph. Before it come only the
            // list marker, whitespace and link reference definitions, so
            // it is the first `[` after those definitions.
            Span itemSpan;
            if (MdNodeSpan(b, n, &itemSpan)) {
                item->itemStart = itemSpan.start;
                item->itemEnd = itemSpan.end;
                if (item->hasCheck) {
                    int from = itemSpan.start - b->posShift;
                    bool marker = true;
                    for (const md::Node* child : md::NodeKids(b->a, n)) {
                        if (child->kind == md::NodeKind::Paragraph) {
                            break;
                        }
                        Span childSpan;
                        if (!MdNodeSpan(b, child, &childSpan)) {
                            marker = false;
                            break;
                        }
                        from = childSpan.end - b->posShift;
                    }
                    Str bytes = b->parsed;
                    int open = -1;
                    int close = -1;
                    if (marker && from >= 0 && from <= len(bytes)) {
                        for (int i = from; i < len(bytes); i++) {
                            if ((unsigned char)bytes.s[i] == '[') {
                                open = i;
                                break;
                            }
                        }
                        if (open >= 0) {
                            for (int i = open; i < len(bytes); i++) {
                                if ((unsigned char)bytes.s[i] == ']') {
                                    close = i;
                                    break;
                                }
                            }
                        }
                    }
                    if (open >= 0 && close >= open) {
                        item->markerStart = b->posShift + open;
                        item->markerEnd = b->posShift + close + 1;
                    }
                }
            }
            MdBlockChildren(b, n);
            Pop(b);
            break;
        }
        case md::NodeKind::ThematicBreak:
            Push(b, MdKind::Rule);
            Pop(b);
            break;
        case md::NodeKind::Code:
            MdCodeBlock(b, V(b, n, md::NodeStrKind::Value),
                        V(b, n, md::NodeStrKind::Lang), n);
            break;
        case md::NodeKind::Math:
            MdCodeBlock(b, V(b, n, md::NodeStrKind::Value), {}, n);
            break;
        case md::NodeKind::Yaml:
            MdCodeBlock(b, V(b, n, md::NodeStrKind::Value), StrL("yml"));
            MdSetLeaf(b, b->cur->last, n);
            break;
        case md::NodeKind::Toml:
            MdCodeBlock(b, V(b, n, md::NodeStrKind::Value), StrL("toml"));
            MdSetLeaf(b, b->cur->last, n);
            break;
        case md::NodeKind::Table:
            MdTable(b, n);
            break;
        case md::NodeKind::Html: {
            // The raw source of the block; MdExpandHtml below turns it into
            // children, and the node keeps the source for a plugin that
            // matches on the tag.
            Push(b, MdKind::Html);
            Str raw = V(b, n, md::NodeStrKind::Value);
            b->cur->raw = raw;
            AddText(b, raw);
            Pop(b);
            break;
        }
        case md::NodeKind::Break:
            Push(b, MdKind::Paragraph);
            AddText(b, StrL("\n"));
            Pop(b);
            break;
        case md::NodeKind::Definition: {
            // Still collected for reference links. The node stays in the
            // block list (BlockNode::Definition) and renders nothing.
            MdNode* d = Push(b, MdKind::Definition);
            d->raw = V(b, n, md::NodeStrKind::Identifier);
            Pop(b);
            break;
        }
        default:
            break;
    }
}

static void MdAppendFootnotes(MdBuild* b, MdNode* doc) {
    if (len(b->footnotes) == 0) return;
    doc->footnotes = ArenaNew<MdFootnotes>(b->a);
    if (len(b->numberedFootnotes) == 0) return;
    Vec<MdFootnoteTarget> targets;
    MdNode* list = Push(b, MdKind::List);
    list->ordered = true;
    // Converting an item can discover another numbered footnote.
    for (int i = 0; i < len(b->numberedFootnotes); i++) {
        MdFootnote& note = b->footnotes[b->numberedFootnotes[i]];
        note.item = Push(b, MdKind::Item);
        Span span;
        if (MdNodeSpan(b, note.definition, &span)) {
            note.item->itemStart = span.start;
            note.item->itemEnd = span.end;
            VecAppend(targets, MdFootnoteTarget{
                                   MdFootnoteLink(b->a, note.number), span});
        }
        MdBlockChildren(b, note.definition);
        Pop(b);
    }
    // Later definitions can add backlinks to earlier items.
    for (int index : b->numberedFootnotes) {
        const MdFootnote& note = b->footnotes[index];
        b->cur = note.item;
        bool append = b->cur->last && b->cur->last->kind == MdKind::Paragraph;
        b->cur = append ? b->cur->last : Push(b, MdKind::Paragraph);
        int nth = 0;
        for (auto* ref = note.first; ref; ref = ref->next) {
            if (append || nth > 0) AddText(b, StrL(" "));
            nth++;
            b->href = MdFootnoteLink(b->a, note.number, nth);
            if (ref->hasSource)
                VecAppend(targets, MdFootnoteTarget{b->href, ref->source});
            b->marks = MdLink;
            AddText(b, StrL("\xE2\x86\xA9"));
            if (nth > 1) {
                b->script = TextScript::Super;
                AddText(b, StrDup(b->a, fmt("%d", nth)));
                b->script = TextScript::None;
            }
            b->marks = 0;
            b->href = {};
        }
    }
    b->cur = doc;
    if (len(targets) > 1) {
        qsort(targets.els, (size_t)len(targets), sizeof(MdFootnoteTarget),
              [](const void* a, const void* b) {
                  return StrCmp(((const MdFootnoteTarget*)a)->href,
                                ((const MdFootnoteTarget*)b)->href);
              });
    }
    MdFootnoteTarget* copy =
        TextArenaArray<MdFootnoteTarget>(b->a, len(targets));
    if (copy) {
        memcpy(copy, targets.els, len(targets) * sizeof(*copy));
        doc->footnotes->targets = copy;
        doc->footnotes->count = len(targets);
    }
}

static const MdFootnoteTarget* MdFindFootnoteTarget(const MdNode* doc,
                                                    Str href) {
    if (!doc || !doc->footnotes || len(href) == 0 || href.s[0] != '#')
        return nullptr;
    const MdFootnotes& notes = *doc->footnotes;
    int lo = 0;
    int hi = notes.count;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (StrCmp(notes.targets[mid].href, href) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < notes.count && StrEq(notes.targets[lo].href, href)
               ? &notes.targets[lo]
               : nullptr;
}

// Every link reference definition in the tree, wherever it sits.
static void MdCollectDefs(MdBuild* b, const md::Node* n) {
    if (n->kind == md::NodeKind::Definition) {
        // CommonMark keeps the first definition. A later one, including
        // one that follows a reference, does not replace it.
        Str id = V(b, n, md::NodeStrKind::Identifier);
        if (!MdDefFind(b, id)) {
            MdDef def;
            def.identifier = id;
            def.url = V(b, n, md::NodeStrKind::Url);
            def.title = V(b, n, md::NodeStrKind::Title);
            b->defs.Append(b->a, def);
        }
    } else if (n->kind == md::NodeKind::FootnoteDefinition) {
        MdFootnote note;
        note.identifier = V(b, n, md::NodeStrKind::Identifier);
        note.definition = n;
        note.order = len(b->footnotes);
        VecAppend(b->footnotes, note);
    }
    for (const md::Node* child : md::NodeKids(b->a, n)) {
        MdCollectDefs(b, child);
    }
}

// A raw HTML block arrives as source text on an MdKind::Html node. Turning
// it into children here rather than at render time means the parse cache
// holds the finished tree, and it is the same hand-off Rust makes when
// markdown.rs gives an mdast::Html node to format::html.
static void MdExpandHtml(Arena* a, MdNode* n) {
    for (MdNode* c = n->first; c; c = c->next) {
        MdExpandHtml(a, c);
    }
    if (n->kind != MdKind::Html || !n->runFirst) {
        return;
    }
    int nbytes = 0;
    for (MdRun* r = n->runFirst; r; r = r->next) {
        nbytes += len(r->text);
    }
    char* buf = (char*)Alloc(a, nbytes + 1);
    if (!buf) {
        return;
    }
    int at = 0;
    for (MdRun* r = n->runFirst; r; r = r->next) {
        memcpy(buf + at, r->text.s, (size_t)len(r->text));
        at += len(r->text);
    }
    buf[at] = 0;
    n->runFirst = nullptr;
    n->runLast = nullptr;
    HtmlParseInto(a, n, Str(buf, at));
}

// markdown.rs MAX_NESTING_DEPTH. Every mdast node and every pair of inline
// HTML tags counts, text included. Conversion, layout and a recursive drop
// each walk one level at a time, so a block past this is shown as its source.
static const int kMaxNestingDepth = 32;

static void MdSortPositions(md::NodePositions* positions) {
    if (positions && len(positions->spans) > 1) {
        qsort(positions->spans.els, (size_t)len(positions->spans),
              sizeof(md::NodeSpan), [](const void* l, const void* r) -> int {
                  uintptr_t a = (uintptr_t)((const md::NodeSpan*)l)->node;
                  uintptr_t b = (uintptr_t)((const md::NodeSpan*)r)->node;
                  return a < b ? -1 : (a > b ? 1 : 0);
              });
    }
}

static void MdRecordPosition(md::NodePositions* positions, const md::Node* n,
                             int32_t start, int32_t end) {
    if (!positions || !n) {
        return;
    }
    for (int i = 0; i < len(positions->spans); i++) {
        if (positions->spans[i].node == n) {
            positions->spans[i].start = start;
            positions->spans[i].end = end;
            return;
        }
    }
    md::NodeSpan span;
    span.node = n;
    span.start = start;
    span.end = end;
    VecAppend(positions->spans, span);
}

static int MdKids(Arena* a, const md::Node* n, const md::Node* const** out) {
    int count = n ? md::NodeChildCount(a, n) : 0;
    if (count <= 0) {
        *out = nullptr;
        return 0;
    }
    const md::Node** kids =
        (const md::Node**)Alloc(a, count * (int)sizeof(md::Node*));
    int i = 0;
    if (kids) {
        for (const md::Node* child : md::NodeKids(a, n)) {
            kids[i++] = child;
        }
    }
    *out = kids;
    return kids ? count : 0;
}

// The tags conversion pairs, which is what nests_too_deep groups: a known
// mark, a script tag, or `<q>`. `<a>` without an href is left unpaired.
static bool MdInlineHtmlPairs(Arena* a, const md::Node* n, char* name,
                              int cap) {
    bool closing = false;
    Str attrs = {};
    if (!n || n->kind != md::NodeKind::Html ||
        !MdInlineHtmlTag(md::NodeGetStr(a, n, md::NodeStrKind::Value), &closing,
                         name, cap, &attrs) ||
        closing) {
        return false;
    }
    if (strcmp(name, "q") == 0) {
        return true;
    }
    if (HtmlScriptTag(Str(name)) != TextScript::None) {
        return true;
    }
    uint8_t mark = MdInlineHtmlMark(name);
    if (!mark) {
        return false;
    }
    if (mark & MdLink) {
        Str href;
        if (!MdInlineHtmlAttr(attrs, "href", &href) || len(href) == 0) {
            return false;
        }
    }
    return true;
}

static int MdMatchingCloseIn(Arena* a, const md::Node* const* nodes, int count,
                             int open, const char* name) {
    int depth = 0;
    for (int i = open + 1; i < count; i++) {
        bool closing = false;
        char tag[16];
        if (nodes[i]->kind != md::NodeKind::Html ||
            !MdInlineHtmlTag(
                md::NodeGetStr(a, nodes[i], md::NodeStrKind::Value), &closing,
                tag, (int)sizeof tag, nullptr) ||
            strcmp(tag, name) != 0) {
            continue;
        }
        if (!closing) {
            depth++;
        } else if (depth == 0) {
            return i;
        } else {
            depth--;
        }
    }
    return -1;
}

// markdown.rs scan_shallow_block. 1 when the block holds inline math, 0 when
// it does not, -1 when it may nest deeper than kMaxNestingDepth. Recurses at
// most that many times. Closing HTML tags are counted; only a pair with no
// tag between them is taken back.
static int MdScanShallow(Arena* a, const md::Node* const* nodes, int count,
                         int depth) {
    if (depth > kMaxNestingDepth) {
        return -1;
    }
    int hasMath = 0;
    Str nextClose = {};
    for (int i = count - 1; i >= 0; i--) {
        const md::Node* node = nodes[i];
        if (node->kind == md::NodeKind::Text) {
            continue;
        }
        if (node->kind == md::NodeKind::InlineMath) {
            hasMath = 1;
            continue;
        }
        if (node->kind == md::NodeKind::Html) {
            Str tag = StrTrim(md::NodeGetStr(a, node, md::NodeStrKind::Value));
            if (len(tag) >= 2 && tag.s[0] == '<' && tag.s[1] == '/') {
                if (tag.s[len(tag) - 1] == '>') {
                    nextClose = Str(tag.s + 2, len(tag) - 3);
                } else {
                    nextClose = {};
                }
                depth++;
                if (depth > kMaxNestingDepth) {
                    return -1;
                }
            } else if (nextClose.s) {
                Str name = nextClose;
                nextClose = {};
                if (len(tag) >= 2 && tag.s[0] == '<' &&
                    tag.s[len(tag) - 1] == '>' && tag.s[len(tag) - 2] != '/' &&
                    len(tag) >= 1 + len(name) + 1 &&
                    memcmp(tag.s + 1, name.s, (size_t)len(name)) == 0) {
                    char after = tag.s[1 + len(name)];
                    if (after == '>' || after == ' ') {
                        depth--;
                    }
                }
            }
            continue;
        }
        const md::Node* const* kids = nullptr;
        int nKids = MdKids(a, node, &kids);
        if (nKids == 1 && kids[0]->kind == md::NodeKind::Text &&
            depth < kMaxNestingDepth) {
            continue;
        }
        if (nKids > 0) {
            int nested = MdScanShallow(a, kids, nKids, depth + 1);
            if (nested < 0) {
                return -1;
            }
            hasMath |= nested;
        }
    }
    return hasMath;
}

static int MdScanShallowBlock(Arena* a, const md::Node* block) {
    const md::Node* const* kids = nullptr;
    int count = MdKids(a, block, &kids);
    if (count <= 0) {
        return 0;
    }
    return MdScanShallow(a, kids, count, 2);
}

struct MdNestFrame {
    const md::Node* const* nodes = nullptr;
    int count = 0;
    int depth = 0;
};

// markdown.rs nests_too_deep. Groups inline HTML the way conversion does,
// which recurses into each pair although the tags are siblings.
static bool MdNestsTooDeep(Arena* a, const md::Node* block) {
    Vec<MdNestFrame> pending;
    const md::Node** one = (const md::Node**)Alloc(a, (int)sizeof(md::Node*));
    if (!one) {
        return true;
    }
    one[0] = block;
    MdNestFrame start;
    start.nodes = one;
    start.count = 1;
    start.depth = 1;
    VecAppend(pending, start);
    while (len(pending) > 0) {
        MdNestFrame frame = pending[len(pending) - 1];
        pending.len--;
        if (frame.depth > kMaxNestingDepth) {
            VecReset(pending);
            return true;
        }
        int ix = 0;
        while (ix < frame.count) {
            const md::Node* node = frame.nodes[ix];
            int open = ix;
            ix++;
            char name[16];
            const md::Node* const* children = nullptr;
            int childCount = 0;
            if (MdInlineHtmlPairs(a, node, name, (int)sizeof name)) {
                int close =
                    MdMatchingCloseIn(a, frame.nodes, frame.count, open, name);
                if (close >= 0) {
                    ix = close + 1;
                    childCount = close - open - 1;
                    if (childCount > 0) {
                        children = frame.nodes + open + 1;
                    }
                }
            }
            if (!children) {
                childCount = MdKids(a, node, &children);
            }
            if (childCount > 0 && children) {
                MdNestFrame next;
                next.nodes = children;
                next.count = childCount;
                next.depth = frame.depth + 1;
                VecAppend(pending, next);
            }
        }
    }
    VecReset(pending);
    return false;
}

// A paragraph of `source` as plain text, keeping its line breaks.
static void MdPlainTextInto(Arena* a, md::Node* paragraph, Str source,
                            md::NodePositions* positions, int32_t origin) {
    paragraph->kind = md::NodeKind::Paragraph;
    paragraph->lastKid = {};
    paragraph->flags = 0;
    int offset = 0;
    int start = 0;
    for (int i = 0; i <= len(source); i++) {
        if (i < len(source) && source.s[i] != '\n') {
            continue;
        }
        if (offset > 0) {
            md::Node* br = md::NodeNew(a, md::NodeKind::Break);
            md::NodeAddChild(a, paragraph, br);
            MdRecordPosition(positions, br, origin + offset - 1,
                             origin + offset);
        }
        int lineLen = i - start;
        if (lineLen > 0) {
            md::Node* text = md::NodeNew(a, md::NodeKind::Text);
            md::NodeSetStr(a, text, md::NodeStrKind::Value,
                           Str(source.s + start, lineLen));
            md::NodeAddChild(a, paragraph, text);
            MdRecordPosition(positions, text, origin + start, origin + i);
        }
        offset = i + 1;
        start = i + 1;
    }
    MdRecordPosition(positions, paragraph, origin, origin + len(source));
}

// Iterative, because the tree being replaced may nest without bound.
// markdown-mini keeps no positions, so a too-deep block there is shown as
// the text its nodes hold rather than as the Markdown source.
static Str MdNodeTextIter(Arena* a, const md::Node* root) {
    Vec<const md::Node*> pending;
    VecAppend(pending, root);
    StrBuilder text(a);
    while (len(pending) > 0) {
        const md::Node* node = pending[len(pending) - 1];
        pending.len--;
        const md::Node* const* kids = nullptr;
        int count = MdKids(a, node, &kids);
        if (count > 0) {
            for (int i = count - 1; i >= 0; i--) {
                VecAppend(pending, kids[i]);
            }
            continue;
        }
        Str value = md::NodeGetStr(a, node, md::NodeStrKind::Value);
        if (len(value) > 0) {
            text.Append(value);
        }
    }
    VecReset(pending);
    return text.TakeStr();
}

// markdown.rs flatten_too_deep_block. Returns whether the block may hold
// inline math. A flattened block cannot.
static bool MdFlattenTooDeepBlock(Arena* a, md::Node* block, Str source,
                                  md::NodePositions* positions) {
    int scan = MdScanShallowBlock(a, block);
    if (scan >= 0) {
        return scan == 1;
    }
    if (!MdNestsTooDeep(a, block)) {
        return true;
    }
    Str literal = {};
    int32_t start = 0;
    int32_t end = 0;
    if (positions && md::NodePosition(positions, block, &start, &end) &&
        start >= 0 && end >= start && end <= len(source)) {
        literal = Str(source.s + start, end - start);
    } else {
        // No source span: keep the node's text so the view still shows
        // something, without walking the deep tree recursively.
        literal = MdNodeTextIter(a, block);
        start = 0;
    }
    MdPlainTextInto(a, block, literal, positions, start);
    return false;
}

static void MdAdoptPositions(Arena* a, md::NodePositions* dest,
                             const md::NodePositions* src, const md::Node* n,
                             int32_t shift) {
    int32_t start = 0;
    int32_t end = 0;
    if (md::NodePosition(src, n, &start, &end)) {
        MdRecordPosition(dest, n, start + shift, end + shift);
    }
    for (const md::Node* child : md::NodeKids(a, n)) {
        MdAdoptPositions(a, dest, src, child, shift);
    }
}

// markdown.rs reparse_as_prose. The returned nodes are the paragraph's
// children, already shifted into `source`. Null when the span stays math.
static md::Node* MdReparseMathChildren(MdBuild* b, const md::Node* n,
                                       md::NodePositions* positions) {
    int32_t start = 0;
    int32_t end = 0;
    if (!positions || !md::NodePosition(positions, n, &start, &end) ||
        start < 0 || end < start || end > len(b->parsed)) {
        return nullptr;
    }
    Str literal = Str(b->parsed.s + start, end - start);
    if (!MdMayHoldInlineMarkup(literal)) {
        return nullptr;
    }
    md::ParseOptions options = md::ParseOptions::Gfm();
    options.constructs.mathText = false;
    options.constructs.mathFlow = false;
    if (b->extensions && b->extensions->disableRawHtml) {
        options.constructs.htmlFlow = options.constructs.htmlText = false;
    }
    md::NodePositions local;
    md::Node* root = md::ToMdast(b->a, literal, options, &local);
    if (!root) {
        return nullptr;
    }
    md::Node* paragraph = nullptr;
    int blocks = 0;
    for (md::Node* child : md::NodeKids(b->a, root)) {
        paragraph = child;
        blocks++;
    }
    bool allText = true;
    if (blocks == 1 && paragraph &&
        paragraph->kind == md::NodeKind::Paragraph) {
        for (const md::Node* child : md::NodeKids(b->a, paragraph)) {
            allText = allText && child->kind == md::NodeKind::Text;
        }
    }
    if (blocks != 1 || !paragraph ||
        paragraph->kind != md::NodeKind::Paragraph || allText) {
        return nullptr;
    }
    // Every level but one takes a byte, so shorter math can't nest too deep.
    if (len(literal) >= kMaxNestingDepth) {
        for (md::Node* block : md::NodeKids(b->a, root)) {
            MdFlattenTooDeepBlock(b->a, block, literal, &local);
        }
        paragraph = nullptr;
        blocks = 0;
        for (md::Node* child : md::NodeKids(b->a, root)) {
            paragraph = child;
            blocks++;
        }
        if (blocks != 1 || !paragraph ||
            paragraph->kind != md::NodeKind::Paragraph) {
            return nullptr;
        }
    }
    MdAdoptPositions(b->a, positions, &local, paragraph, start);
    return paragraph;
}

static void MdSetKids(Arena* a, md::Node* parent, md::Node** kids, int count) {
    parent->lastKid = {};
    for (int i = 0; i < count; i++) {
        md::NodeAddChild(a, parent, kids[i]);
    }
}

// markdown.rs flatten_unclaimed_math. After the first flatten the tree is at
// most kMaxNestingDepth deep, and a reparsed span is flattened on its own
// before it is spliced, so this walk can recurse.
static bool MdFlattenUnclaimedMath(MdBuild* b, md::Node* n,
                                   md::NodePositions* positions) {
    const md::Node* const* kids = nullptr;
    int count = MdKids(b->a, n, &kids);
    if (count <= 0) {
        return false;
    }
    Vec<md::Node*> next;
    bool spliced = false;
    for (int i = 0; i < count; i++) {
        md::Node* child = (md::Node*)kids[i];
        MarkdownNode claimed;
        if (child->kind == md::NodeKind::InlineMath &&
            !MdClaimedInline(b, child, &claimed)) {
            if (md::Node* paragraph =
                    MdReparseMathChildren(b, child, positions)) {
                for (md::Node* piece : md::NodeKids(b->a, paragraph)) {
                    VecAppend(next, piece);
                }
                spliced = true;
                continue;
            }
        }
        if (md::NodeHasChildren(child->kind)) {
            spliced |= MdFlattenUnclaimedMath(b, child, positions);
        }
        VecAppend(next, child);
    }
    MdSetKids(b->a, n, next.els, len(next));
    VecReset(next);
    return spliced;
}

// Check every top-level block before conversion recurses, then splice
// unclaimed math and check again the blocks that grew.
static void MdBoundNesting(MdBuild* b, md::Node* root,
                           md::NodePositions* positions) {
    const md::Node* const* kids = nullptr;
    int count = MdKids(b->a, root, &kids);
    Vec<int> withMath;
    for (int i = 0; i < count; i++) {
        if (MdFlattenTooDeepBlock(b->a, (md::Node*)kids[i], b->parsed,
                                  positions)) {
            VecAppend(withMath, i);
        }
    }
    for (int i = 0; i < len(withMath); i++) {
        md::Node* block = (md::Node*)kids[withMath[i]];
        if (MdFlattenUnclaimedMath(b, block, positions)) {
            MdFlattenTooDeepBlock(b->a, block, b->parsed, positions);
        }
    }
    VecReset(withMath);
    MdSortPositions(positions);
}

// `source` from byte `from` on, with every span measured in all of
// `source`: what an append parses again (parse_content's `node_cx.offset`).
static MdNode* MdParseWithExtensions(Arena* a, Str source,
                                     const MarkdownExtensions* extensions,
                                     int from = 0) {
    MdNode* doc = ArenaNew<MdNode>(a);
    doc->kind = MdKind::Doc;
    if (from < 0 || from > len(source)) {
        from = 0;
    }
    Str parsed = Str(source.s + from, len(source) - from);
    if (!source.s || len(parsed) <= 0) {
        return doc;
    }

    // The GFM dialect, which is what TextView renders: tables, strikethrough,
    // task lists, footnotes and bare-URL autolinks. `parse_options` in
    // crates/ui/src/text/markdown_ext.rs asks for the same.
    md::ParseOptions options = md::ParseOptions::Gfm();
    // markdown_ext.rs enables both halves together. Inline plugins can claim
    // InlineMath, block plugins can claim Math, and unclaimed nodes take the
    // literal/code-block fallbacks above and below.
    options.constructs.mathText = true;
    options.constructs.mathFlow = true;
    if (extensions && extensions->disableRawHtml) {
        options.constructs.htmlFlow = options.constructs.htmlText = false;
    }
    options.constructs.frontmatter = extensions && extensions
                                                       ->enableFrontmatter;
    // The positions are what the runs' source segments are measured from;
    // the table is the parse's own and is gone once the tree is folded.
    md::NodePositions positions;
    md::Node* root = md::ToMdast(a, parsed, options, &positions);

    MdBuild b;
    b.a = a;
    b.source = source;
    b.parsed = parsed;
    b.posShift = from;
    b.extensions = extensions;
    b.positions = &positions;
    b.cur = doc;
    if (!root) {
        // A parser failure still leaves a selectable literal paragraph. Its
        // newlines and byte offsets are the ones in the original source.
        Push(&b, MdKind::Paragraph);
        Vec<SourceSegment> segments;
        VecAppend(segments,
                  SourceSegment{0, len(parsed), from, len(source), true});
        AddText(&b, parsed, &segments);
        return doc;
    }
    // Bound nesting before definitions are collected or the tree is folded:
    // both of those walks recurse, and a definition inside a block shown as
    // text no longer resolves.
    MdBoundNesting(&b, root, &positions);
    MdCollectDefs(&b, root);
    doc->definesLink = len(b.defs) > 0;
    if (len(b.footnotes) > 1) {
        qsort(b.footnotes.els, (size_t)len(b.footnotes), sizeof(MdFootnote),
              [](const void* a, const void* b) {
                  const auto& left = *(const MdFootnote*)a;
                  const auto& right = *(const MdFootnote*)b;
                  int diff = StrCmp(left.identifier, right.identifier);
                  return diff ? diff : left.order - right.order;
              });
    }
    MdBlockChildren(&b, root);
    MdAppendFootnotes(&b, doc);
    MdExpandHtml(a, doc);
    return doc;
}

MdNode* MdParse(Arena* a, Str source) {
    return MdParseWithExtensions(a, source, nullptr);
}

// ─── parse cache ──────────────────────────────────────────────────────────
//
// The element tree is rebuilt from the frame arena every frame, but the
// markdown behind it hardly ever changes. Re-parsing the story's 13 KB README
// on every render cost 52us and 44 KB of frame arena for a tree identical to
// the last one, so each window keeps a few parsed documents around, keyed on
// the source text.
//
// A slot owns a copy of the source as well as the nodes, because the tree
// points into the source instead of copying it (see AddText). That way a
// caller may hand us a string that only lives for this frame, and comparing
// the copy is what tells us the cached tree is still the right answer.

struct MdCacheSlot {
    Arena* a = nullptr; // owns `source` and `doc`
    Str source = {};
    MdNode* doc = nullptr;
    uint64_t used = 0; // lookup stamp for LRU; 0 == empty
    // Which parser made `doc`. The same bytes are a different tree read as
    // HTML than read as markdown, so it is part of the key.
    bool html = false;
    uint64_t extensionsRevision = 0;
};

// One story page is on screen at a time and a page holds a handful of these.
constexpr int kMdCacheSlots = 8;

struct MdCache {
    MdCacheSlot slots[kMdCacheSlots] = {};
    uint64_t clock = 0;

    ~MdCache() {
        for (int i = 0; i < kMdCacheSlots; i++) {
            if (slots[i].a) {
                ArenaDelete(slots[i].a);
            }
        }
    }
};

// The whole point is to be much cheaper than a parse. StrEq of the story's
// 13 KB README costs 0.2us against 52us to parse it, so there is no hash to
// reject with first: the length check throws out most misses and StrEq stops
// at the first byte that differs.
// The tree for `source`, parsed only when it isn't cached already. Falls back
// to the frame arena when there is no window to hang a cache off, which is
// what the tests and any headless measuring pass see.
static MdNode* MdParseCached(Ctx* cx, Arena* frame, Str source, bool html,
                             const MarkdownExtensions* extensions) {
    // Keyed on the parser's *shape*, not on the revision every rebuilt
    // closure bumps: a render method that builds its plugins again each frame
    // has to reuse the cached document, or the parse notifies, the notify
    // renders and the document never settles.
    uint64_t extensionRevision =
        extensions ? extensions->ParserFingerprint() : 0;
    MdCache* c = nullptr;
    if (cx && cx->win) {
        auto* slot = KeyedState<Entity<MdCache>>(
            cx, (uint32_t)HashClickId(StrL("gpui-md-parse-cache")));
        if (slot) {
            if (!slot->IsValid()) {
                *slot = EntityNewState<MdCache>(cx->app);
            }
            c = slot->Get(cx);
        }
    }
    if (!c) {
        return html ? HtmlParse(frame, source)
                    : MdParseWithExtensions(frame, source, extensions);
    }

    c->clock++;
    MdCacheSlot* lru = &c->slots[0];
    for (int i = 0; i < kMdCacheSlots; i++) {
        MdCacheSlot* s = &c->slots[i];
        if (s->used != 0 && s->html == html &&
            s->extensionsRevision == extensionRevision &&
            base::StrEq(s->source, source)) {
            s->used = c->clock;
            return s->doc;
        }
        if (s->used < lru->used) {
            lru = s;
        }
    }
    // Evict the least recently looked up slot and reuse its arena.
    if (!lru->a) {
        lru->a = ArenaNew();
    } else {
        lru->a->Reset();
    }
    lru->source = StrDup(lru->a, source);
    lru->html = html;
    lru->extensionsRevision = extensionRevision;
    lru->doc = html ? HtmlParse(lru->a, lru->source)
                    : MdParseWithExtensions(lru->a, lru->source, extensions);
    lru->used = c->clock;
    return lru->doc;
}

MdNode* MdParseCachedForTest(Ctx* cx, Arena* frame, Str source,
                             const MarkdownExtensions* extensions) {
    return MdParseCached(cx, frame, source, false, extensions);
}

static bool MdIsTrimSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static Str MdTrimCopy(Arena* a, Str s) {
    int b = 0;
    int e = len(s);
    while (b < e && MdIsTrimSpace(s.s[b])) {
        b++;
    }
    while (e > b && MdIsTrimSpace(s.s[e - 1])) {
        e--;
    }
    if (b == 0 && e == len(s)) {
        return s;
    }
    return StrDup(a, Str((char*)s.s + b, e - b));
}

static Str ScriptTag(TextScript script, bool close) {
    if (script == TextScript::Super)
        return close ? StrL("</sup>") : StrL("<sup>");
    if (script == TextScript::Sub)
        return close ? StrL("</sub>") : StrL("<sub>");
    return {};
}

// node.rs image_markdown: `![alt](url "title")`.
static Str ImageMarkdown(Arena* a, const MdRun* r) {
    StrBuilder out(a);
    out.Append(StrL("!["));
    out.Append(r->text);
    out.Append(StrL("]("));
    out.Append(r->imgSrc);
    if (len(r->imgTitle) > 0) {
        out.Append(StrL(" \""));
        out.Append(r->imgTitle);
        out.AppendChar('"');
    }
    out.AppendChar(')');
    return out.TakeStr();
}

// Paragraph::to_markdown, by the writer a selection is copied with.
static void MdAppendRuns(Arena* a, const MdNode* n, StrBuilder& out) {
    int count = 0;
    for (const MdRun* r = n->runFirst; r; r = r->next) count++;
    if (count == 0) return;
    MarkLayerPiece* pieces = TextArenaArray<MarkLayerPiece>(a, count);
    if (!pieces) return;
    int at = 0;
    for (const MdRun* r = n->runFirst; r; r = r->next) {
        MarkLayerPiece& piece = pieces[at++];
        if (len(r->imgSrc) > 0) {
            piece.text = ImageMarkdown(a, r);
            continue;
        }
        piece.text = r->hasCustom ? r->custom.ToMarkdown() : r->text;
        piece.marks = r->marks;
        piece.script = (uint8_t)r->script;
        piece.href = r->href;
        piece.linkTitle = r->linkTitle;
        if (len(r->href) == 0) piece.marks &= (uint8_t)~MdLink;
    }
    out.Append(MarkLayersSource(a, pieces, count));
}

// `bareEmpty`: a block surface's blank line is `>`, a blockquote's is `> `.
static void MdAppendQuoteLines(StrBuilder& out, Str content, bool bareEmpty) {
    if (len(content) == 0) {
        return;
    }
    int i = 0;
    bool first = true;
    while (i <= len(content)) {
        if (!first) {
            out.AppendChar('\n');
        }
        first = false;
        int start = i;
        while (i < len(content) && content.s[i] != '\n') {
            i++;
        }
        int n = i - start;
        if (n > 0 && content.s[start + n - 1] == '\r') {
            n--;
        }
        if (n == 0 && bareEmpty) {
            out.AppendChar('>');
        } else {
            out.Append(StrL("> "));
            if (n > 0) {
                out.Append(Str((char*)content.s + start, n));
            }
        }
        if (i >= len(content)) {
            break;
        }
        i++;
    }
}

// The fence of a code block: longer than any run of backticks inside it.
static Str CodeFence(Arena* a, const MdNode* n) {
    int ticks = 3;
    for (const MdRun* r = n->runFirst; r; r = r->next) {
        ticks = std::max(ticks, LongestBacktickRun(r->text) + 1);
    }
    StrBuilder out(a);
    for (int i = 0; i < ticks; i++) out.AppendChar('`');
    return out.TakeStr();
}

static void MdAppendRaw(Arena* a, const MdNode* n, StrBuilder& out);

Str MdToMarkdown(Arena* a, const MdNode* n) {
    StrBuilder raw(a);
    MdAppendRaw(a, n, raw);
    return MdTrimCopy(a, raw.TakeStr());
}

static void MdAppendJoined(Arena* a, const MdNode* n, StrBuilder& out,
                           const char* sep) {
    bool any = false;
    for (const MdNode* c = n ? n->first : nullptr; c; c = c->next) {
        if (any) {
            out.Append(Str(sep));
        }
        out.Append(MdToMarkdown(a, c));
        any = true;
    }
}

static void MdAppendRaw(Arena* a, const MdNode* n, StrBuilder& out) {
    if (!n) {
        return;
    }
    switch (n->kind) {
        case MdKind::Doc:
        case MdKind::Group:
        case MdKind::Html:
            MdAppendJoined(a, n, out, "\n\n");
            break;
        case MdKind::Paragraph:
            MdAppendRuns(a, n, out);
            out.Append(StrL("\n\n"));
            break;
        case MdKind::Heading: {
            int level = n->level > 0 && n->level < 8 ? n->level : 1;
            for (int i = 0; i < level; i++) {
                out.AppendChar('#');
            }
            out.AppendChar(' ');
            MdAppendRuns(a, n, out);
            break;
        }
        case MdKind::Quote: {
            StrBuilder inner(a);
            MdAppendJoined(a, n, inner, "\n\n");
            MdAppendQuoteLines(out, inner.TakeStr(), false);
            break;
        }
        case MdKind::Surface: {
            StrBuilder inner(a);
            MdAppendJoined(a, n, inner, "\n\n");
            Str content = inner.TakeStr();
            StrBuilder logical(a);
            logical.Append(StrL("[!"));
            logical.Append(n->surfaceName);
            logical.AppendChar(']');
            if (len(content) > 0) {
                logical.AppendChar('\n');
                logical.Append(content);
            }
            MdAppendQuoteLines(out, logical.TakeStr(), true);
            break;
        }
        case MdKind::List: {
            int ix = 0;
            // HTML can put text between the items; it takes a number too.
            for (const MdNode* c = n->first; c; c = c->next) {
                if (ix > 0) {
                    out.AppendChar('\n');
                }
                if (n->ordered) {
                    out.Append(StrDup(
                        a, fmt("%u. ", OrderedListOrdinal((uint32_t)n->start,
                                                          (uint32_t)ix))));
                } else {
                    out.Append(StrL("- "));
                }
                out.Append(MdToMarkdown(a, c));
                ix++;
            }
            break;
        }
        case MdKind::Item: {
            if (n->hasCheck) {
                out.Append(n->checked ? StrL("[x] ") : StrL("[ ] "));
            }
            // The text of an HTML item stands on the item itself.
            MdAppendRuns(a, n, out);
            if (n->runFirst && n->first) out.AppendChar('\n');
            MdAppendJoined(a, n, out, "\n");
            break;
        }
        case MdKind::Code:
            out.Append(CodeFence(a, n));
            out.Append(n->lang);
            out.AppendChar('\n');
            MdAppendRuns(a, n, out);
            out.AppendChar('\n');
            out.Append(CodeFence(a, n));
            break;
        case MdKind::Rule:
            out.Append(StrL("---"));
            break;
        case MdKind::Definition:
            out.AppendChar('[');
            out.Append(n->raw);
            out.Append(StrL("]:"));
            break;
        case MdKind::Table:
        case MdKind::Row:
        case MdKind::Cell:
        case MdKind::Custom:
            break;
    }
}

// ─── render ───────────────────────────────────────────────────────────────

// The fallback handle_link_click takes when no handler was given: cx.open_url.
static void MdOpenHref(char* href) {
    if (href) {
        OpenUrl(Str(href));
    }
}

Listener TextView::LinkListener(Str href) {
    if (!onLinkHasContext) {
        return ListenerArg(onLink, (int64_t)href.s);
    }
    TextViewLinkBinding* binding = ArenaNew<TextViewLinkBinding>(a);
    binding->context = onLinkContext;
    binding->href = href.s;
    return ListenerArg(onLink, (int64_t)binding);
}

// heading_metrics: size scale, line height, section gap. Every level is
// semibold; the size is relative to the body.
static void HeadingMetrics(int level, float* scale, float* line,
                           float* section) {
    switch (level) {
        case 1:
            *scale = 1.8f;
            *line = 1.25f;
            *section = 1.1f;
            break;
        case 2:
            *scale = 4.f / 3.f;
            *line = 1.35f;
            *section = 1.6f;
            break;
        case 3:
            *scale = 17.f / 15.f;
            *line = 1.35f;
            *section = 1.4f;
            break;
        case 4:
            *scale = 1.f;
            *line = 1.35f;
            *section = 1.4f;
            break;
        case 5:
            *scale = 14.f / 15.f;
            *line = 1.35f;
            *section = 1.4f;
            break;
        default:
            *scale = 13.f / 15.f;
            *line = 1.35f;
            *section = 1.4f;
            break;
    }
}

static const float kHeadingBottomGap = 0.35f;

static El* ApplyWeight(El* t, int weight) {
    if (weight >= 3) {
        return t->Bold();
    }
    if (weight == 2) {
        return t->Semibold();
    }
    if (weight == 1) {
        return t->Medium();
    }
    return t;
}

// text/utils.rs BULLETS, one per nesting depth.
static Str Bullet(int depth) {
    switch (depth) {
        case 0:
            return StrL("\xE2\x80\xA2 ");
        case 1:
            return StrL("\xE2\x97\xA6 ");
        case 2:
            return StrL("\xE2\x96\xAA ");
        case 3:
            return StrL("\xE2\x80\xA3 ");
        default:
            return StrL("\xE2\x81\x83 ");
    }
}

uint32_t OrderedListOrdinal(uint32_t start, uint32_t ix) {
    if (ix > 0xffffffffu - start) {
        return 0xffffffffu;
    }
    return start + ix;
}

// text/utils.rs list_item_prefix: base-26, 1 = A, 26 = Z, 27 = AA. The
// longest label u32::MAX produces is seven letters.
static Str AlphaListPrefix(Arena* a, uint32_t ordinal, char first) {
    char rev[8];
    int n = 0;
    uint32_t remaining = ordinal;
    while (remaining > 0 && n < 7) {
        remaining -= 1;
        rev[n++] = (char)(first + (remaining % 26));
        remaining /= 26;
    }
    char letters[12];
    for (int i = 0; i < n; i++) {
        letters[i] = rev[n - 1 - i];
    }
    letters[n] = '.';
    letters[n + 1] = ' ';
    letters[n + 2] = 0;
    return StrDup(a, Str(letters));
}

Str ListItemPrefix(Arena* a, uint32_t ix, uint32_t start, bool ordered,
                   int depth) {
    if (!ordered) {
        return Bullet(depth);
    }
    uint32_t ordinal = OrderedListOrdinal(start, ix);
    if (depth == 0 || start == 0) {
        return StrDup(a, fmt("%u. ", ordinal));
    }
    return AlphaListPrefix(a, ordinal, depth == 1 ? 'A' : 'a');
}

// âââ SelectionFormat::Source âââ
//
// node.rs reconstructs the Markdown of a selection by walking the BlockNode
// tree it rendered from. The window's selection here knows only the flat list
// of painted runs, so the walk happens as the tree is built: each block hands
// its runs a gpui::SelBlock naming what opens and closes it, and each run a
// gpui::SelSource naming the marks around it. gpui.cpp's CopyTextHitsIn puts
// the pieces back together in document order.

// Several short pieces as one arena string. The affixes are three or four
// parts and none of them wants a builder.
static Str SrcCat(Arena* a, Str p0, Str p1 = {}, Str p2 = {}, Str p3 = {},
                  Str p4 = {}) {
    Str parts[5] = {p0, p1, p2, p3, p4};
    int n = 0;
    for (const Str& p : parts) {
        n += len(p) > 0 ? len(p) : 0;
    }
    if (n <= 0) {
        return Str{};
    }
    char* buf = (char*)Alloc(a, n + 1);
    if (!buf) {
        return Str{};
    }
    int at = 0;
    for (const Str& p : parts) {
        if (len(p) <= 0 || !p.s) {
            continue;
        }
        memcpy(buf + at, p.s, (size_t)len(p));
        at += len(p);
    }
    buf[at] = 0;
    return Str(buf, at);
}

// As many spaces as `s` is bytes wide, which is the indent Rust's
// list_selected_source puts under a marker so an item's later lines line up
// with its text.
static Str SrcIndent(Arena* a, Str s) {
    if (len(s) <= 0) {
        return Str{};
    }
    char* buf = (char*)Alloc(a, len(s) + 1);
    if (!buf) {
        return Str{};
    }
    memset(buf, ' ', (size_t)len(s));
    buf[len(s)] = 0;
    return Str(buf, len(s));
}

// node.rs wrap_with_mark, split into the two halves a run is emitted between.
// The nesting is that function's: code innermost, then italic, bold,
// strikethrough, underline, highlight, and the link outermost.
static Str SrcMarkPre(Arena* a, uint8_t marks, TextScript script) {
    StrBuilder out(a);
    auto put = [&](const char* text) { out.Append(Str(text)); };
    if (marks & MdLink) {
        put("[");
    }
    if (marks & MdHighlight) {
        put("==");
    }
    if (marks & MdUnderline) {
        put("<u>");
    }
    out.Append(ScriptTag(script, false));
    if (marks & MdDel) {
        put("~~");
    }
    if (marks & MdBold) {
        put("**");
    }
    if (marks & MdItalic) {
        put("*");
    }
    if (marks & MdCode) {
        put("`");
    }
    return out.TakeStr();
}

static Str SrcMarkPost(Arena* a, uint8_t marks, Str href, Str title,
                       TextScript script) {
    StrBuilder out(a);
    auto put = [&](const char* text) { out.Append(Str(text)); };
    if (marks & MdCode) {
        put("`");
    }
    if (marks & MdItalic) {
        put("*");
    }
    if (marks & MdBold) {
        put("**");
    }
    if (marks & MdDel) {
        put("~~");
    }
    out.Append(ScriptTag(script, true));
    if (marks & MdUnderline) {
        put("</u>");
    }
    if (marks & MdHighlight) {
        put("==");
    }
    Str tail = out.TakeStr();
    if (marks & MdLink) {
        Str link = SrcCat(a, tail, StrL("]("), href);
        return len(title) > 0 ? SrcCat(a, link, StrL(" \""), title, StrL("\")"))
                              : SrcCat(a, link, StrL(")"));
    }
    return tail;
}

const SelBlock* TextView::SrcOpen(Str marker, Str post, bool join) {
    if (!selectable) {
        return nullptr;
    }
    SelBlock* b = ArenaNew<SelBlock>(a);
    if (!b) {
        return nullptr;
    }
    // The marker a list item left for its first block is spent here; every
    // later block of the item takes the plain line prefix instead. A block
    // that continues the previous one's line opens no line and so takes
    // neither.
    Str head = {};
    if (!join) {
        head = len(srcMarker) > 0 ? srcMarker : srcLinePre;
        srcMarker = Str{};
    }
    b->pre = SrcCat(a, head, marker);
    b->post = post;
    b->linePre = srcLinePre;
    b->join = join;
    b->surfacePre = srcSurfacePre;
    b->quote = srcQuote;
    b->tableCell = false;
    srcBlock = b;
    srcLineStart = true;
    srcRunLast = nullptr;
    return b;
}

void TextView::SrcCell(MdNode* row, MdNode* c, int nCols,
                       const uint8_t* colAlign) {
    if (!selectable) {
        return;
    }
    // table_selected_source pipes each row — `| a | b |` — and puts the
    // alignment row after the header, so the first cell of a row opens the
    // line, every other cell continues it, and the last cell closes it.
    bool first = c == row->first;
    bool last = c->next == nullptr;
    Str post = last ? StrL(" |") : StrL(" ");
    if (last && row->head) {
        // The delimiter row carries the column alignments and has to follow
        // the header row. Rust's ColumnAlign has no default arm: a column
        // that named no alignment is Left, which is `:--`.
        Str line = SrcCat(a, StrL(" |"), StrL("\n"), srcLinePre, StrL("|"));
        int cells = 0;
        for (MdNode* q = row->first; q; q = q->next) {
            cells++;
        }
        for (int i = 0; i < cells; i++) {
            uint8_t al = i < nCols ? colAlign[i] : (uint8_t)MdAlignDefault;
            Str d = al == MdAlignCenter  ? StrL(" :-: |")
                    : al == MdAlignRight ? StrL(" --: |")
                                         : StrL(" :-- |");
            line = SrcCat(a, line, d);
        }
        post = line;
    }
    const SelBlock* opened = SrcOpen(StrL("| "), post, !first);
    if (opened) {
        const_cast<SelBlock*>(opened)->tableCell = true;
    }
}

El* TextView::SrcMark(El* t, uint8_t marks, Str href, TextScript script,
                      Str linkTitle) {
    if (!selectable || !t) {
        return t;
    }
    t->SelectionOwner(BaseTextViewStateCurrent(cx->app));
    t->SelSrc(SrcMarkGroup(marks, href, script, linkTitle), !srcLineStart);
    srcLineStart = false;
    return t;
}

const SelSource* TextView::SrcMarkGroup(uint8_t marks, Str href,
                                        TextScript script, Str linkTitle) {
    // One record per mark group: an adjacent run with the same marks and the
    // same href reuses it, and the copier closes a group only when the record
    // changes — so a bold phrase split into word elements copies as
    // `**one two three**` rather than as three wrapped words, which is what
    // reconstruct_markdown gets from walking mark ranges instead of words.
    bool same = srcRunLast && srcRunLast->block == srcBlock &&
                srcRunMarks == marks && srcRunScript == script &&
                len(srcRunHref) == len(href) &&
                (len(href) == 0 || srcRunHref.s == href.s);
    if (!same) {
        SelSource* s = ArenaNew<SelSource>(a);
        if (!s) {
            return nullptr;
        }
        s->pre = SrcMarkPre(a, marks, script);
        s->post = SrcMarkPost(a, marks, href, linkTitle, script);
        s->block = srcBlock;
        s->marks = marks;
        s->script = (uint8_t)script;
        s->href = href;
        s->linkTitle = linkTitle;
        s->layered = true;
        srcRunLast = s;
        srcRunMarks = marks;
        srcRunScript = script;
        srcRunHref = href;
    }
    return srcRunLast;
}

void TextView::SrcBreak() {
    srcLineStart = true;
}

El* TextView::SrcMap(El* t, const SourceSegment* segments, int count,
                     int offset, bool atomic, const SelSourceSpan* spans,
                     int spanCount) {
    if ((!selectable && !hitTestable) || !t) {
        return t;
    }
    SelSourceMap* m = ArenaNew<SelSourceMap>(a);
    if (!m) {
        return t;
    }
    m->segments = segments;
    m->count = count;
    m->offset = offset;
    m->atomic = atomic;
    m->spans = spans;
    m->spanCount = spanCount;
    if (hitTestable) t->SelectionOwner(BaseTextViewStateCurrent(cx->app));
    return t->SelMap(m);
}

El* TextView::SrcAtom(El* e, Span span, int renderedLength) {
    if (!selectable && !hitTestable) return e;
    auto* whole = ArenaNew<SourceSegment>(a);
    if (!whole) return e;
    whole->renderedEnd = renderedLength;
    whole->sourceStart = span.start;
    whole->sourceEnd = span.end;
    return SrcMap(e, whole, 1, 0, true);
}

El* TextView::SrcImage(El* e, MdRun* r) {
    if (!e) return e;
    if (selectable) {
        SelSource* s = ArenaNew<SelSource>(a);
        if (!s) return e;
        s->pre = ImageMarkdown(a, r);
        s->block = srcBlock;
        e->Selectable()
            ->SelectionOwner(BaseTextViewStateCurrent(cx->app))
            ->SelSrc(s, !srcLineStart);
        srcLineStart = false;
        // A picture breaks the surrounding group of text marks.
        srcRunLast = nullptr;
    }
    return r->hasImgSpan ? SrcAtom(e, r->imgSpan, 1)
                         : SrcMap(e, nullptr, 0, 0, true);
}

// html.rs default_mark_color.
static const Rgba kMarkBg = {0xfe, 0xf0, 0x8a, 0xff};

static float MarkSrgbChannel(float value) {
    return value <= 0.04045f ? value / 12.92f
                             : powf((value + 0.055f) / 1.055f, 2.4f);
}

Rgba MarkTextColor(Rgba highlight, Rgba background) {
    Rgba rgb = RgbaBlend(background, highlight);
    float lum = 0.2126f * MarkSrgbChannel((float)rgb.r / 255.f) +
                0.7152f * MarkSrgbChannel((float)rgb.g / 255.f) +
                0.0722f * MarkSrgbChannel((float)rgb.b / 255.f);
    // Contrast with black is (L + 0.05) / 0.05 and with white
    // 1.05 / (L + 0.05). They meet where (L + 0.05)^2 = 0.0525.
    if ((lum + 0.05f) * (lum + 0.05f) > 0.0525f) {
        return Rgba{0, 0, 0, 255};
    }
    return Rgba{255, 255, 255, 255};
}

// The ink a marked run draws with. The wash is composited on the theme
// surface each time the run is built, which is what
// translucent_mark_cache_tracks_theme_background asks of the paragraph
// cache: a later theme background picks a new ink. A link keeps its color.
static Rgba MarkedRunColor(const TextView* view, Rgba color, uint8_t marks,
                           Rgba highlight, bool hasHighlight) {
    Rgba c = color;
    if (marks & MdHighlight) {
        Rgba markBg = hasHighlight ? highlight : kMarkBg;
        if (markBg.a > 0) {
            App* app = view->cx ? view->cx->app : nullptr;
            Rgba surface = base_theme::Theme::Global(app)
                               .tokens.colors.background;
            c = MarkTextColor(markBg, surface);
        }
    }
    if (marks & MdLink) {
        c = view->textViewStyle.link;
    }
    return c;
}

// A length measured off a font size: font sizes here are written at a 16 px
// rem and layout scales them by the window's rem, so a line height or a box
// taken from one has to scale the same way to stay in step with the text.
static float FontLen(const Ctx* cx, float v) {
    return Rems(cx, v / 16.f);
}

// inline_flow.rs: a landscape in a crossed-out frame, in the flow's ink.
static void PaintBrokenImageIcon(PaintCtx* ctx, El* icon, void*) {
    float side = std::min(icon->w, icon->h);
    float inset = side * 0.125f;
    float inner = side - 2 * inset;
    auto at = [&](float x, float y) {
        return Point{icon->x + inset + inner * x, icon->y + inset + inner * y};
    };
    Path* path = PathNew(ctx, true);
    if (!path) {
        return;
    }
    auto move = [&](float x, float y) {
        Point p = at(x, y);
        PathMoveTo(path, p.x, p.y);
    };
    auto line = [&](float x, float y) {
        Point p = at(x, y);
        PathLineTo(path, p.x, p.y);
    };
    move(0, 0);
    line(1, 0);
    line(1, 1);
    line(0, 1);
    PathClose(path);
    move(0, 0.8f);
    line(0.35f, 0.45f);
    line(0.6f, 0.7f);
    line(1, 0.4f);
    move(-0.1f, -0.1f);
    line(1.1f, 1.1f);
    PathStroke(ctx, path, std::max(1.f, side / 12.f),
               RgbaOpacity(icon->style.color, 0.75f));
    PathFree(path);
}

// PrepareEl mounts the fallback only after the load fails. Size the image
// with its resolved typography before the tree enters layout, including when
// the table uses the same element to measure intrinsic column widths.
static void PrepareBrokenImage(PaintCtx* ctx, El* fallback, Rgba, void* user) {
    auto* image = static_cast<El*>(user);
    float font = image->laidFont;
    float icon = std::max(1.f, font);
    float gap = font * 0.25f;
    float lineRatio = fallback->style.lineHeight;
    float lineH = font * (lineRatio > 0 ? lineRatio : kLineHeight);
    float width = image->style.width;
    float height = image->style.height;
    fallback->first->W(icon)->H(icon);
    fallback->Gap(gap);
    bool sized = image->style.widthFrac > 0 || image->style.heightFrac > 0;
    if (image->imageUnsized || (!sized && width == kAuto && height == kAuto)) {
        width = icon;
        if (len(image->text)) {
            width += gap + MeasureText(ctx, image->text, font, 0, false,
                                       ElTextWeight(fallback), lineRatio)
                               .w;
        }
        height = std::max(lineH, icon);
        image->W(ceilf(width))->H(height);
    } else if (height == kAuto) {
        image->H(lineH);
    } else if (width == kAuto) {
        image->W(height);
    }
    if (!image->style.hasAlignSelf) image->SelfCenter();
}

// node.rs puts an img() element in the flow beside the words: its own size
// unless the document gave one, never wider than the space it has, and — for
// an image inside a link — the hand and the click the link's words get.
static El* InlineImageElement(TextView* view, const MdRun* r, float font,
                              Rgba color, bool inFlow, int weight = 0) {
    // node.rs NodeContext::image_source: the view's override when it has
    // one, the document's own URL otherwise.
    gpui::ImageSource imgSource =
        view->imageSource ? view->imageSource(r->imgSrc, view->imageSourceData)
                          : gpui::ImageSource::FromResource(r->imgSrc);
    El* e = ImageEl(view->a, imgSource, r->text)->Font(font);
    if (!inFlow || color.a) {
        e->Fg(color);
    }
    Arena* a = view->a;
    El* fallback =
        Div(a)->FlexRow()->ItemsCenter()->SizeFull()->ClipX()->ClipY();
    fallback->Child(CanvasEl(a, &PaintBrokenImageIcon, nullptr)->Shrink0());
    if (len(r->text)) {
        fallback->Child(TextEl(a, r->text)->Shrink0());
    }
    ApplyWeight(fallback, weight);
    fallback->lifecycle = ArenaNew<ElLifecycle>(a);
    fallback->lifecycle->prepareStyle = &PrepareBrokenImage;
    fallback->lifecycle->user = e;
    e->WithFallback(fallback);

    float w = r->imgW;
    float h = r->imgH;
    // inline_flow.rs image_size: a picture in a run of words that names
    // neither dimension is drawn at its own size. Until that size exists it
    // holds a square three quarters of the line, so the line does not
    // collapse. Wider than the wrap, it narrows in ratio.
    if (inFlow && w <= 0 && h <= 0 && r->imgWFrac <= 0 && r->imgHFrac <= 0) {
        e->imageUnsized = true;
        // The row stretches an auto cross size to the line. The picture's
        // height is its own, the way the flow sets h() on the fragment.
        e->SelfStart();
    }
    // A vector picture knows its own shape, so a document that gave only one
    // dimension gets the other rather than a run of text's line height. A
    // bitmap cannot answer that without being decoded, so this is the SVG
    // case only — the shipped asset, or one fetched, once it has arrived.
    bool hasW = w > 0 || r->imgWFrac > 0;
    bool hasH = h > 0 || r->imgHFrac > 0;
    if (hasW != hasH && r->imgWFrac <= 0 && r->imgHFrac <= 0) {
        Size vb = {};
        int opsLen = 0;
        const uint8_t* ops =
            ImageVectorForSource(ImageLookup{}, imgSource, &opsLen);
        if (ops && DrawOpsViewBox(ops, opsLen, &vb) && vb.w > 0 && vb.h > 0) {
            if (w > 0) {
                h = w * (vb.h / vb.w);
            } else {
                w = h * (vb.w / vb.h);
            }
        }
    }
    if (w > 0) {
        e->W(w);
    } else if (r->imgWFrac > 0) {
        // Width in percent is of the text wrap, settled at measure. The
        // image sits in a shrink-wrapped group, so taffy must not take this
        // fraction of that group.
        e->style.widthFrac = r->imgWFrac;
    }
    if (h > 0) {
        e->H(h);
    } else if (r->imgHFrac > 0) {
        e->style.heightFrac = r->imgHFrac;
    }
    // `img(..).object_fit(Contain).max_w(relative(1.))`: the limit is present
    // even when HTML supplied a width. The README's showcase image says
    // width=1763, for example, but Rust scales it to the text column.
    e->MaxW(kFill);
    return e;
}

static void ApplyInlineCodeStyle(Ctx* cx, El* text, const TextViewStyle& style,
                                 float font) {
    gpui::Style code;
    code.pad = Edges::New(4.f, 4.f, 0.f, 0.f);
    code.fontMono = true;
    code.radius = base_theme::Theme::Global(cx->app).tokens.radius.sm;
    uint32_t fields = style.inlineCodeFields | style.inlineCodeStyleFields;
    StyleApplyFields(&code, style.inlineCode, style.inlineCodeFields);
    StyleApplyFields(&code, style.inlineCodeStyle, style.inlineCodeStyleFields);
    text->Mono()
        ->PadL(code.pad.left)
        ->PadR(code.pad.right)
        ->PadT(code.pad.top)
        ->PadB(code.pad.bottom)
        ->Radius(code.radius)
        ->Bg(style.InlineCodeBackground());
    StyleApplyFields(&text->style, code, fields & ~StyleFieldFontSize);
    // A named size is already in DIPs. Layout scales the font by the rem.
    float rem = cx->win ? WindowRemSize(cx->win) : 16.f;
    bool named = (fields & StyleFieldFontSize) && code.fontSize > 0;
    text->Font(named ? code.fontSize * 16.f / rem : font * 0.875f);
}

// One styled word. Everything a TextMark can say about a run, applied to the
// element that carries it — node.rs builds the same HighlightStyle.
El* TextView::Word(Str w, float font, Rgba color, uint8_t marks, int weight,
                   Str href, Rgba highlight, bool hasHighlight,
                   const HighlightStyle* strong) {
    if (strong && strong->hasColor) color = strong->color;
    // node.rs sets the link color after the mark's ink, so a link drawn on
    // a highlight stays the link color. MarkedRunColor does that.
    Rgba c = MarkedRunColor(this, color, marks, highlight, hasHighlight);
    if (strong && strong->fade > 0)
        c = TextFadeColor(c.a ? c : textViewStyle.foreground, strong->fade);
    Rgba markBg = hasHighlight ? highlight : kMarkBg;
    bool code = (marks & MdCode) != 0;
    bool marked = (marks & MdHighlight) != 0;
    El* t = TextEl(a, w)->Font(font);
    if (c.a) {
        t->Fg(c);
    }
    ApplyWeight(t, (marks & MdBold) ? 3 : weight);
    if (marks & MdItalic) {
        t->Italic();
    }
    if (marks & MdDel) {
        t->Strikethrough();
    }
    if (strong && (marks & MdBold) && strong->weight != FontWeight{})
        t->style.fontWeight = (uint16_t)strong->weight;
    if (strong) {
        if (strong->fontStyle == HighlightFontStyle::Italic ||
            strong->fontStyle == HighlightFontStyle::Oblique)
            t->Italic();
        if (strong->strike.thickness > 0) t->Strikethrough();
        if (strong->background.a) t->Bg(strong->background);
    }
    if (code) {
        ApplyInlineCodeStyle(cx, t, textViewStyle, font);
        // A mark replaces the code highlight's background and ink. The
        // explicit code box background and the link's ink keep priority.
        if (marked && !(textViewStyle.inlineCodeStyleFields & StyleFieldBg)) {
            t->Bg(markBg);
        }
        if (((marks & MdLink) || (marked && markBg.a)) && c.a) {
            t->Fg(c);
        }
    } else if (marked) {
        t->Bg(markBg);
    }
    // A link is always underlined. The rule does not remove the marks the
    // word already carries — bold stays bold.
    bool explicitCodeUnderline =
        code && ((textViewStyle.inlineCodeFields | textViewStyle
                                                       .inlineCodeStyleFields) &
                 StyleFieldUnderline);
    bool strongUnderline = strong && strong->underline.thickness > 0;
    if ((marks & MdLink) || (!explicitCodeUnderline &&
                             ((marks & MdUnderline) || strongUnderline))) {
        // Rust hands the run an `UnderlineStyle { thickness: px(1.) }`, which
        // GPUI draws as a quad under the whole run — the spaces inside it as
        // well. A shaper's own underline stops at the last glyph, so a word
        // that carries a trailing space would leave a gap before the next
        // one and a multi-word link would be underlined word by word. The
        // rule goes on as a span instead, which is the same 1-DIP quad over
        // the run's full advance.
        TextSpan* sp = ArenaNew<TextSpan>(a);
        sp->lo = 0;
        sp->hi = len(w);
        // The rule takes the colour the glyphs will: a run that named none
        // draws in the theme's own foreground, and a span with no alpha is
        // not drawn at all.
        sp->color =
            t->style.hasColor ? t->style.color : textViewStyle.foreground;
        // link_underline: the rule is the link colour at 40% opacity.
        if (marks & MdLink) {
            sp->color.a = (uint8_t)((float)sp->color.a * 0.4f + 0.5f);
            t->style.underline = false;
        } else if (!(marks & MdUnderline) && strongUnderline &&
                   strong->underline.hasColor) {
            sp->color = strong->underline.color;
        }
        sp->underline = true;
        t->Underlines(sp, 1);
    }
    if (selectable) {
        t->Selectable()->GlyphSelection();
    }
    // The fallback word layout gives each word its own link hit region.
    BindViewLink(t, href, true);
    return t;
}

static bool IsPlainRun(MdRun* r) {
    if (!r || r->next || r->marks != 0 || r->script != TextScript::None ||
        len(r->imgSrc) > 0 || r->hasCustom) {
        return false;
    }
    for (int i = 0; i < len(r->text); i++) {
        if (r->text.s[i] == '\n') {
            return false;
        }
    }
    return true;
}

// node.rs Paragraph::should_render_inline_flow: a custom node, an image, or
// a code or script mark takes the flow, which places its own lines.
static bool ShouldRenderInlineFlow(const MdNode* node) {
    if (!node) {
        return false;
    }
    for (const MdRun* r = node->runFirst; r; r = r->next) {
        if (r->hasCustom || len(r->imgSrc) > 0 || (r->marks & MdCode) ||
            r->script != TextScript::None) {
            return true;
        }
    }
    return false;
}

static bool InlineImageFlow(const MdNode* node) {
    bool hasImage = false;
    for (const MdRun* r = node->runFirst; r; r = r->next) {
        if (len(r->imgSrc) > 0) {
            if (hasImage || node->hasEditorKey) return true;
            hasImage = true;
        } else if (r->hasCustom || len(r->text) > 0) {
            return true;
        }
    }
    return false;
}

static uint8_t InheritedBlockAlign(const MdNode* node) {
    for (const MdNode* n = node; n; n = n->parent) {
        if (n->kind == MdKind::Cell) break;
        if (n->align != MdAlignDefault) return n->align;
    }
    return MdAlignDefault;
}

static void AlignBlockText(El* text, uint8_t align) {
    if (align == MdAlignCenter) {
        text->W(kFill)->TextCenter();
    } else if (align == MdAlignRight) {
        text->W(kFill)->TextRight();
    } else if (align == MdAlignLeft) {
        text->TextLeft();
    }
}

// The frame-local editor_host sink. UI layout runs on the main thread.
// A scope owns the leaves reported while it is the innermost one. Nested
// Begin/End pairs restore the outer scope. There is no panic path: this
// tree does not use exceptions, so editor_seam's Drop-on-unwind is the
// nest itself.
struct EditorHostScope {
    int leafBegin = 0;
    const editor_host::LeafDecoration* decorations = nullptr;
    int decorationCount = 0;
};

static Vec<EditorHostScope> gEditorHostScopes;
static Vec<LeafGeometry> gEditorLeaves;

static bool EditorHostOn() {
    return len(gEditorHostScopes) > 0;
}

static void EditorHostFreeRange(int begin, int end) {
    for (int i = begin; i < end; i++) {
        StrFree(gEditorLeaves[i].text);
        gEditorLeaves[i].text = {};
        for (int j = 0; j < gEditorLeaves[i].pieceCount; j++) {
            if (auto* layout = gEditorLeaves[i].pieces[j].layout)
                TextLayoutRelease(layout);
        }
        Free(nullptr, gEditorLeaves[i].pieces);
        gEditorLeaves[i].pieces = nullptr;
    }
}

void EditorHostBegin(const editor_host::LeafDecoration* decorations,
                     int count) {
    if (!EditorHostOn()) {
        EditorHostFreeRange(0, len(gEditorLeaves));
        VecReset(gEditorLeaves);
    }
    EditorHostScope scope;
    scope.leafBegin = len(gEditorLeaves);
    scope.decorations = decorations;
    scope.decorationCount = decorations ? count : 0;
    VecAppend(gEditorHostScopes, scope);
}

void EditorHostEnd() {
    if (!EditorHostOn()) {
        return;
    }
    int begin = gEditorHostScopes[len(gEditorHostScopes) - 1].leafBegin;
    EditorHostFreeRange(begin, len(gEditorLeaves));
    if (begin < len(gEditorLeaves)) {
        VecRemoveAtN(gEditorLeaves, begin, len(gEditorLeaves) - begin);
    }
    VecPop(gEditorHostScopes);
}

bool EditorHostActive() {
    return EditorHostOn();
}

static int EditorHostLeafBegin() {
    if (!EditorHostOn()) {
        return 0;
    }
    return gEditorHostScopes[len(gEditorHostScopes) - 1].leafBegin;
}

const LeafGeometry* EditorHostLeaf(uint64_t key) {
    for (int i = EditorHostLeafBegin(); i < len(gEditorLeaves); i++) {
        if (gEditorLeaves[i].key == key) {
            return &gEditorLeaves[i];
        }
    }
    return nullptr;
}

int EditorHostLeafCount() {
    return len(gEditorLeaves) - EditorHostLeafBegin();
}

void MdSetLeafKey(MdNode* n, uint64_t key) {
    if (!n) {
        return;
    }
    n->hasEditorKey = true;
    n->editorKey = key;
}

MdNode* ParseMarkdown(Arena* a, Str source) {
    return MdParse(a, source);
}

using editor_host::Caret;
using editor_host::CaretAffinity;
using editor_host::LeafPiece;

static Str LeafPieceText(const LeafGeometry& leaf, const LeafPiece& piece) {
    return Str(leaf.text.s + piece.start, piece.end - piece.start);
}

static Point LeafPositionInPiece(const LeafGeometry& leaf,
                                 const LeafPiece& piece, int index) {
    Bounds bounds = piece.bounds;
    if (piece.start == piece.end) return {bounds.x, bounds.y};
    if (piece.atom) {
        float x = index >= piece.end ? bounds.Right() : bounds.x;
        return {x, std::max(bounds.y, bounds.Bottom() - leaf.lineHeight)};
    }
    float x = 0;
    float y = 0;
    float h = 0;
    Str text = LeafPieceText(leaf, piece);
    if (piece.layout)
        TextLayoutPointAt(piece.layout, text, piece.wrap, index - piece.start,
                          &x, &y, &h, true);
    else
        TextPointAt(leaf.paint, text, piece.font, piece.maxW, piece.wrap,
                    index - piece.start, &x, &y, &h, piece.weight, piece.lineH);
    return {bounds.x + x, bounds.y + y};
}

static const LeafPiece* LeafHitPiece(const LeafGeometry& leaf, Point at) {
    const LeafPiece* best = nullptr;
    float nearestY = 0;
    float nearestX = 0;
    for (int i = 0; i < leaf.pieceCount; i++) {
        const LeafPiece& piece = leaf.pieces[i];
        Bounds b = piece.bounds;
        float dy = std::max(0.f, std::max(b.y - at.y, at.y - b.Bottom()));
        float dx = std::max(0.f, std::max(b.x - at.x, at.x - b.Right()));
        if (!best || dy < nearestY || (dy == nearestY && dx < nearestX)) {
            best = &piece;
            nearestY = dy;
            nearestX = dx;
        }
    }
    return best;
}

static int LeafIndexInPiece(const LeafGeometry& leaf, const LeafPiece& piece,
                            Point at) {
    if (piece.start == piece.end) return piece.start;
    if (piece.atom) {
        return at.x < piece.bounds.CenterX() ? piece.start : piece.end;
    }
    Str text = LeafPieceText(leaf, piece);
    float x = at.x - piece.bounds.x;
    float y = at.y - piece.bounds.y;
    int off = piece.layout
                  ? TextLayoutHitPoint(piece.layout, text, x, y)
                  : TextIndexAt(leaf.paint, text, piece.font, piece.maxW,
                                piece.wrap, x, y, piece.weight, piece.lineH);
    return ClampI(piece.start + off, piece.start, piece.end);
}

static Point LeafWholePosition(const LeafGeometry& leaf, int index,
                               bool lineEndAffinity) {
    Point origin = {leaf.originX, leaf.originY};
    if (index > 0 && leaf.text.s[index - 1] == '\n') {
        Str text = leaf.text;
        int end = index;
        while (end < len(text) &&
               (text.s[end] == '\n' ||
                (text.s[end] == '\r' && end + 1 < len(text) &&
                 text.s[end + 1] == '\n'))) {
            end += text.s[end] == '\r' ? 2 : 1;
        }
        if (end == len(text)) {
            // A trailing empty line has a caret but no glyph range to query.
            int prefix = index;
            int rows = 0;
            while (prefix > 0 && text.s[prefix - 1] == '\n') {
                --prefix;
                if (prefix > 0 && text.s[prefix - 1] == '\r') --prefix;
                ++rows;
            }
            float firstEmptyY =
                prefix > 0
                    ? MeasureText(leaf.paint, Str(text.s, prefix), leaf.font,
                                  leaf.maxW, leaf.wrap, leaf.weight, leaf.lineH)
                          .h
                    : leaf.lineHeight;
            return {origin.x,
                    origin.y + firstEmptyY + (rows - 1) * leaf.lineHeight};
        }
    }
    float x = 0;
    float y = 0;
    float h = 0;
    if (!TextPointAt(leaf.paint, leaf.text, leaf.font, leaf.maxW, leaf.wrap,
                     index, &x, &y, &h, leaf.weight, leaf.lineH,
                     lineEndAffinity)) {
        return origin;
    }
    return {origin.x + x, origin.y + y};
}

Point LeafGeometry::PositionForIndex(int index) const {
    if (mixed) {
        index = ClampI(index, 0, textLen);
        const LeafPiece* trailing = nullptr;
        for (int i = 0; i < pieceCount; i++) {
            const LeafPiece& piece = pieces[i];
            if (piece.start == index ||
                (piece.start < index && index < piece.end)) {
                return LeafPositionInPiece(*this, piece, index);
            }
            if (piece.end <= index) {
                trailing = &piece;
            }
        }
        return trailing ? LeafPositionInPiece(*this, *trailing, trailing->end)
                        : Point{originX, originY};
    }
    if (!paint || !text.s) {
        return {originX, originY};
    }
    if (index < 0) {
        index = 0;
    }
    if (index > textLen) {
        index = textLen;
    }
    return LeafWholePosition(*this, index, true);
}

int LeafGeometry::IndexForPosition(Point at) const {
    if (mixed) {
        const LeafPiece* piece = LeafHitPiece(*this, at);
        return piece ? LeafIndexInPiece(*this, *piece, at) : 0;
    }
    if (!paint || textLen <= 0) {
        return 0;
    }
    if (at.y < bounds.y && at.x < bounds.x) {
        return 0;
    }
    if (at.y > bounds.Bottom() && at.x > bounds.Right()) {
        return textLen;
    }
    float relX = at.x - originX;
    float relY = at.y - originY;
    if (relX < 0) {
        relX = 0;
    }
    if (relY < 0) {
        relY = 0;
    }
    int hit = TextIndexAt(paint, text, font, maxW, wrap, relX, relY, weight,
                          lineH, TextAlign::Left);
    if (hit < 0) {
        return 0;
    }
    if (hit > textLen) {
        return textLen;
    }
    return hit;
}

Point LeafGeometry::PositionForCaret(Caret caret) const {
    int index = ClampI(caret.index, 0, textLen);
    if (mixed) {
        for (int i = 0; i < pieceCount; i++) {
            const LeafPiece& piece = pieces[i];
            bool upstream = caret.affinity == CaretAffinity::Upstream;
            if (piece.start == index && piece.end == index) {
                return LeafPositionInPiece(*this, piece, index);
            }
            if (piece.start < piece.end &&
                (upstream ? piece.end == index : piece.start == index)) {
                return LeafPositionInPiece(*this, piece, index);
            }
        }
        return PositionForIndex(index);
    }
    bool lineEnd = caret.affinity == CaretAffinity::Upstream;
    if (index > 0 && text.s[index - 1] == '\n') {
        lineEnd = false;
    }
    return LeafWholePosition(*this, index, lineEnd);
}

Caret LeafGeometry::CaretForPosition(Point at) const {
    if (mixed) {
        const LeafPiece* piece = LeafHitPiece(*this, at);
        if (!piece) {
            return Caret::New(0);
        }
        int index = LeafIndexInPiece(*this, *piece, at);
        return index == piece->end && piece->start < piece->end
                   ? Caret::Upstream(index)
                   : Caret::New(index);
    }
    int index = IndexForPosition(at);
    Caret downstream = Caret::New(index);
    if (!wrap || index == 0 || index == textLen) {
        return downstream;
    }
    Caret upstream = Caret::Upstream(index);
    Point before = PositionForCaret(upstream);
    Point after = PositionForCaret(downstream);
    return before.y < after.y && at.y < after.y ? upstream : downstream;
}

const LeafPiece* LeafGeometry::AtomAt(Point at) const {
    for (int i = 0; i < pieceCount; i++) {
        const LeafPiece& piece = pieces[i];
        if (piece.atom && piece.bounds.Contains(at)) {
            return &piece;
        }
    }
    return nullptr;
}

static void EditorHostFill(LeafGeometry* g, PaintCtx* ctx, El* e,
                           uint64_t key) {
    g->key = key;
    g->text = StrDup(e->text);
    g->textLen = len(g->text);
    g->bounds = e->Bounds();
    g->font = e->laidFont > 0 ? e->laidFont : e->style.fontSize;
    g->lineH = e->style.lineHeight;
    g->maxW = e->laidMaxW > 0 ? e->laidMaxW : e->w;
    g->weight = ElTextWeight(e);
    g->wrap = e->style.wrap;
    g->paint = ctx;
    g->originX = e->x;
    g->originY = e->y;
    float x = 0;
    float y = 0;
    float h = 0;
    if (ctx && TextPointAt(ctx, g->text, g->font, g->maxW, g->wrap, 0, &x, &y,
                           &h, g->weight, g->lineH)) {
        g->lineHeight = h;
    }
    if (g->lineHeight <= 0) {
        float ratio = g->lineH > 0 ? g->lineH : kLineHeight;
        g->lineHeight = g->font * ratio;
    }
    if (g->lineHeight <= 0) {
        g->lineHeight = e->h;
    }
    // ascent + descent when the shaper did not split them: 0.85 of the line,
    // never taller than the line.
    g->caretHeight = g->lineHeight * 0.85f;
    if (g->caretHeight > g->lineHeight) {
        g->caretHeight = g->lineHeight;
    }
}

static void EditorHostStore(const LeafGeometry& leaf) {
    int begin = gEditorHostScopes[len(gEditorHostScopes) - 1].leafBegin;
    for (int i = begin; i < len(gEditorLeaves); i++) {
        if (gEditorLeaves[i].key == leaf.key) {
            EditorHostFreeRange(i, i + 1);
            gEditorLeaves[i] = leaf;
            return;
        }
    }
    VecAppend(gEditorLeaves, leaf);
}

static void EditorHostDecorate(El* element, uint64_t key, int start, int end,
                               bool atom, bool mark = false) {
    const auto& scope = gEditorHostScopes[len(gEditorHostScopes) - 1];
    Arena* arena = element->arena;
    ArenaVec<Rgba> overlays;
    ArenaVec<TextSpan> washes;
    bool markInWashes = mark && !element->style.hasBg && element->nWashes;
    int existingCount = element->nWashes - (markInWashes ? 1 : 0);
    for (int i = 0; i < scope.decorationCount; i++) {
        const auto& decoration = scope.decorations[i];
        if (decoration.key != key || !decoration.color.a) continue;
        int lo = std::max(start, decoration.range.start);
        int hi = std::min(end, decoration.range.end);
        if (lo >= hi) continue;
        if (atom) {
            overlays.Append(arena, decoration.color);
            continue;
        }
        if (!len(washes)) {
            for (int j = 0; j < existingCount; j++) {
                washes.Append(arena, element->washes[j]);
            }
        }
        TextSpan wash{};
        wash.lo = lo - start;
        wash.hi = hi - start;
        wash.bg = decoration.color;
        washes.Append(arena, wash);
    }
    if (len(overlays)) {
        if (!element->lifecycle)
            element->lifecycle = ArenaNew<ElLifecycle>(arena);
        element->lifecycle->paintOverlays = overlays.Flatten(arena);
        element->lifecycle->paintOverlayCount = len(overlays);
    }
    if (!len(washes)) return;
    if (markInWashes) {
        washes.Append(arena, element->washes[existingCount]);
    } else if (mark && element->style.hasBg) {
        TextSpan wash{};
        wash.hi = end - start;
        wash.bg = element->style.bg.color;
        washes.Append(arena, wash);
        element->style.hasBg = false;
    }
    element->glyphWashes = true;
    element->Washes(washes.Flatten(arena), len(washes));
}

static void EditorHostOnPrepaint(PaintCtx* ctx, El* e, void* user) {
    if (!EditorHostOn() || !e || !user) {
        return;
    }
    LeafGeometry g = {};
    EditorHostFill(&g, ctx, e, *(uint64_t*)user);
    EditorHostDecorate(e, g.key, 0, len(g.text), false);
    EditorHostStore(g);
}

// Plain paragraphs and keyed code blocks report one shaped leaf.
static void EditorHostWatch(Arena* a, El* el, MdNode* n) {
    if (!EditorHostOn() || !a || !el || !n || !n->hasEditorKey) {
        return;
    }
    if (el->prePaint) {
        return;
    }
    uint64_t* key = ArenaNew<uint64_t>(a);
    if (!key) {
        return;
    }
    *key = n->editorKey;
    el->prePaint = EditorHostOnPrepaint;
    el->customUser = key;
}

struct HostFlowPiece {
    El* element;
    int start;
    int end;
    bool atom;
    bool mark;
};

struct HostFlow {
    MdNode* node;
    float lineHeight;
    ArenaVec<HostFlowPiece> pieces;
};

static float InlineFlowRowLeft(uint8_t align, float available, float width) {
    float spare = std::max(0.f, available - width);
    if (align == MdAlignCenter) return spare * 0.5f;
    if (align == MdAlignRight) return spare;
    return 0.f;
}

static void EditorHostFlowPrepaint(PaintCtx* ctx, El* e, void* user) {
    if (!EditorHostOn()) {
        return;
    }
    auto* flow = (HostFlow*)user;
    LeafGeometry leaf = {};
    leaf.key = flow->node->editorKey;
    leaf.bounds = e->Bounds();
    leaf.originX = e->x;
    leaf.originY = e->y;
    leaf.paint = ctx;
    leaf.mixed = true;
    leaf.lineHeight = flow->lineHeight;
    leaf.caretHeight = flow->lineHeight * 0.85f;
    StrBuilder text;
    for (const MdRun* run = flow->node->runFirst; run; run = run->next) {
        text.Append(run->hasCustom || len(run->imgSrc) > 0
                        ? StrL("\xEF\xBF\xBC")
                        : run->text);
    }
    leaf.text = text.TakeStr();
    leaf.textLen = len(leaf.text);
    int count = len(flow->pieces);
    if (count > 0) {
        leaf.pieces = (LeafPiece*)Alloc(nullptr, sizeof(LeafPiece) * count);
    }
    for (int i = 0; leaf.pieces && i < count; i++) {
        const HostFlowPiece& entry = flow->pieces[i];
        El* piece = entry.element;
        bool emptyLine = entry.start == entry.end;
        int end = entry.atom || emptyLine ? entry.end
                                          : entry.start + len(piece->text);
        if ((entry.start < end || emptyLine) && end <= leaf.textLen) {
            if (!emptyLine) {
                EditorHostDecorate(piece, leaf.key, entry.start, end,
                                   entry.atom, entry.mark);
            }
            Bounds bounds =
                entry.atom ? piece->Bounds() : ElTextContentBounds(piece);
            if (emptyLine) {
                bounds.x +=
                    InlineFlowRowLeft(piece->style.textAlign, piece->w, 0);
                bounds.w = 0;
            }
            leaf.pieces[leaf.pieceCount++] = {
                bounds,
                entry.start,
                end,
                piece->laidFont,
                piece->style.lineHeight,
                ElTextWeight(piece),
                entry.atom,
                piece->style.wrap != 0,
                piece->laidMaxW,
                piece->lifecycle && piece->lifecycle->fontRanges.count
                    ? ElTextLayout(ctx, piece)
                    : nullptr};
        }
    }
    EditorHostStore(leaf);
}

struct ClippedFg {
    int start = 0;
    int end = 0;
    Rgba color = {};
};

static const ForegroundRange* LeafRanges(const TextView* view, const MdNode* n,
                                         int* nOut) {
    *nOut = 0;
    if (!view || !n || !n->hasEditorKey || !view->hostForegrounds) {
        return nullptr;
    }
    for (int i = 0; i < view->nHostForegrounds; i++) {
        if (view->hostForegrounds[i].key == n->editorKey) {
            *nOut = view->hostForegrounds[i].n;
            return view->hostForegrounds[i].ranges;
        }
    }
    return nullptr;
}

// foreground_highlights: clip to this fragment, drop a range that is empty,
// reversed or not on a character boundary, and let a later range win where
// they overlap. The spans recolor glyphs only, so the line's geometry stays.
static void ApplyTextForeground(Arena* a, El* t, Str text, int leafOffset,
                                const ForegroundRange* ranges, int n) {
    if (!a || !t || !text.s || n <= 0) {
        return;
    }
    ClippedFg* clipped = (ClippedFg*)Alloc(a, n * (int)sizeof(ClippedFg));
    if (!clipped) {
        return;
    }
    int textLen = len(text);
    int nc = 0;
    for (int i = 0; i < n; i++) {
        int start = ranges[i].start - leafOffset;
        int end = ranges[i].end - leafOffset;
        if (start < 0) {
            start = 0;
        }
        if (end > textLen) {
            end = textLen;
        }
        if (end < 0) {
            end = 0;
        }
        if (start < end && Utf8IsCharBoundary(text, start) &&
            Utf8IsCharBoundary(text, end)) {
            clipped[nc].start = start;
            clipped[nc].end = end;
            clipped[nc].color = ranges[i].color;
            nc++;
        }
    }
    if (nc == 0) {
        return;
    }
    TextSpan* spans = (TextSpan*)Alloc(a, nc * 2 * (int)sizeof(TextSpan));
    if (!spans) {
        return;
    }
    int ns = 0;
    int at = 0;
    while (at < textLen && ns < nc * 2) {
        int win = -1;
        for (int i = 0; i < nc; i++) {
            if (clipped[i].start <= at && at < clipped[i].end) {
                win = i;
            }
        }
        int hi = textLen;
        if (win >= 0) {
            hi = clipped[win].end;
        }
        for (int i = 0; i < nc; i++) {
            if (clipped[i].start > at && clipped[i].start < hi) {
                hi = clipped[i].start;
            }
        }
        if (hi <= at) {
            break;
        }
        if (win >= 0) {
            // Alloc does not construct: start from a default span, or bg,
            // underline and font weight hold whatever the arena held.
            spans[ns] = TextSpan{};
            spans[ns].lo = at;
            spans[ns].hi = hi;
            spans[ns].color = clipped[win].color;
            ns++;
        }
        at = hi;
    }
    if (ns > 0) {
        t->Spans(spans, ns);
    }
}

// An object takes the color only when a range covers its whole U+FFFC.
static bool ObjectForeground(const ForegroundRange* ranges, int n, int offset,
                             Rgba* out) {
    if (!ranges || n <= 0 || !out) {
        return false;
    }
    int end = offset + 3;
    bool found = false;
    for (int i = 0; i < n; i++) {
        if (ranges[i].start <= offset && end <= ranges[i].end) {
            *out = ranges[i].color;
            found = true;
        }
    }
    return found;
}

RenderContext RenderContextWithForegroundRanges(Arena* a, RenderContext rcx,
                                                uint64_t key,
                                                const ForegroundRange* ranges,
                                                int n) {
    if (!a) {
        return rcx;
    }
    if (n < 0) {
        n = 0;
    }
    ForegroundRange* copy = nullptr;
    if (n > 0 && ranges) {
        copy = (ForegroundRange*)Alloc(a, n * (int)sizeof(ForegroundRange));
        if (!copy) {
            return rcx;
        }
        memcpy(copy, ranges, (size_t)n * sizeof(ForegroundRange));
    } else {
        n = 0;
    }
    bool replace = false;
    for (int i = 0; i < rcx.nForegrounds; i++) {
        if (rcx.foregrounds[i].key == key) {
            replace = true;
        }
    }
    int nOut = replace ? rcx.nForegrounds : rcx.nForegrounds + 1;
    if (nOut <= 0) {
        nOut = 1;
    }
    LeafForeground* rows =
        (LeafForeground*)Alloc(a, nOut * (int)sizeof(LeafForeground));
    if (!rows) {
        return rcx;
    }
    int w = 0;
    bool wrote = false;
    for (int i = 0; i < rcx.nForegrounds; i++) {
        if (rcx.foregrounds[i].key == key) {
            rows[w].key = key;
            rows[w].ranges = copy;
            rows[w].n = n;
            wrote = true;
        } else {
            rows[w] = rcx.foregrounds[i];
        }
        w++;
    }
    if (!wrote) {
        rows[w].key = key;
        rows[w].ranges = copy;
        rows[w].n = n;
    }
    rcx.foregrounds = rows;
    rcx.nForegrounds = nOut;
    return rcx;
}

// inline_flow.rs hanging_len: a closing mark inside a word cannot hang.
static int HangingPrefix(Str text) {
    int at = 0;
    for (int i = 0; i < 2 && at < len(text); i++) {
        uint32_t c = 0;
        int step = Utf8At(text, at, &c);
        if (step <= 0 || !(c == '.' || c == ',' || c == ';' || c == ':' ||
                           c == '!' || c == '?' || c == ')' || c == ']' ||
                           c == '}' || c == 0x201D || c == 0x2019)) {
            break;
        }
        at += step;
    }
    if (at < len(text)) {
        uint32_t c = 0;
        if (Utf8At(text, at, &c) <= 0 || !IsUnicodeWhitespace(c)) {
            return 0;
        }
    }
    while (at < len(text) && text.s[at] == ' ') {
        at++;
    }
    return at;
}

// A hanging suffix belongs to the final visual line of its code span.
static void PlaceInlineCodeSuffix(PaintCtx* ctx, El*, void* user) {
    const El* code = (const El*)user;
    El* suffix = code->next;
    Bounds stack[8];
    Vec<Bounds> lines;
    VecUseExternalBuffer(lines, stack);
    int bytes = len(code->text);
    int cap = std::min(bytes, dimofi(stack));
    int count = 0;
    while (cap > 1) {
        Bounds* out = VecReserve(lines, cap);
        if (!out) return;
        count = ElTextRangeRects(ctx, code, 0, bytes, out, cap);
        if (count < cap || cap == bytes) break;
        cap += std::min(cap, bytes - cap);
    }
    if (count <= 1) return;
    Bounds finalLine = lines.els[0];
    for (int i = 1; i < count; i++) {
        const Bounds& line = lines.els[i];
        if (line.y > finalLine.y) {
            finalLine = line;
        } else if (line.y == finalLine.y) {
            finalLine.w = std::max(finalLine.Right(), line.Right()) - finalLine
                                                                          .x;
        }
    }
    float offset = finalLine.y - lines.els[0].y;
    if (offset > 0.f) {
        float inset = code->Bounds().Right() - ElTextContentBounds(code)
                                                   .Right();
        suffix->x = finalLine.Right() + inset;
        suffix->y += offset;
    }
}

// A shared text layout can span an emphasis boundary or a link. Atomic
// objects and spans with their own padding still go through inline flow.
// The text of a node and every node under it: what its direction is read
// from.
static void MdAppendBidiText(const MdNode* n, StrBuilder* out) {
    for (const MdRun* r = n->runFirst; r; r = r->next) {
        out->Append(r->text);
        out->AppendChar(' ');
    }
    for (const MdNode* c = n->first; c; c = c->next) MdAppendBidiText(c, out);
}

// The direction a block is laid out in: 1 left to right, 2 right to left, 0
// for text with no strong character (MajorityBidi). No Rust twin: GPUI lays
// every block out left to right.
static uint8_t MdBlockBidi(Arena* a, const MdNode* n) {
    StrBuilder text(a);
    MdAppendBidiText(n, &text);
    ParagraphBidi dir = MajorityBidi(text.TakeStr());
    return dir == ParagraphBidi::Right ? 2 : dir == ParagraphBidi::Left ? 1 : 0;
}

static bool MdRunsHaveRtl(const MdNode* n) {
    for (const MdRun* r = n->runFirst; r; r = r->next) {
        if (HasStrongRight(r->text)) return true;
    }
    return false;
}

// A run laid out in `bidi` (MdBlockBidi) whose first strong character would
// pick the other direction is given the block's.
static void SetBlockTextDirection(El* t, uint8_t bidi) {
    if (!bidi) return;
    bool first = FirstStrongBidi(t->text) == ParagraphBidi::Right;
    if (first != (bidi == 2))
        t->TextDirection(bidi == 2 ? TextDir::Rtl : TextDir::Ltr);
}

// `bidi`: the runs hold right-to-left text, which one shaped run orders
// across its styles where a row of word elements would not.
static bool CanShapeStyledLine(const MdNode* node, bool bidi) {
    if (node->runFirst && !node->runFirst->next &&
        StrFind(node->runFirst->text, StrL(" ")) < 0) {
        return false;
    }
    const MdRun* previous = nullptr;
    bool needsSharedLayout = false;
    for (const MdRun* run = node->runFirst; run; run = run->next) {
        if (run->hasCustom || len(run->imgSrc) ||
            run->script != TextScript::None ||
            (run->marks &
             ~(MdBold | MdItalic | MdDel | MdUnderline | MdLink)) ||
            StrFind(run->text, StrL("\n")) >= 0)
            return false;
        if (!len(run->text)) continue;
        needsSharedLayout |= (run->marks & MdLink) != 0;
        if (previous && previous->marks != run->marks) {
            uint32_t before = 0;
            uint32_t after = 0;
            Utf8At(previous->text,
                   Utf8Prev(previous->text, len(previous->text)), &before);
            Utf8At(run->text, 0, &after);
            needsSharedLayout |= CharKindOf(before) == CharKind::Word &&
                                 CharKindOf(after) == CharKind::Word;
        }
        previous = run;
    }
    return needsSharedLayout || (bidi && node->runFirst->next);
}

struct ShapedTextLink {
    const El* target;
    int start;
    int end;
    int index;
    // The keyboard's stand-in for the link (NewTextLinkTarget), and the key
    // of the document it is in.
    El* stop;
    uint32_t key;
};

static void PaintTextLinkTarget(PaintCtx* ctx, El* e, void*) {
    if (!e->style.focusId || e->style.focusId != ctx->focusId ||
        !WindowLastInputWasKeyboard(ctx->window))
        return;
    Bounds b = e->Bounds();
    DrawRoundStroke(ctx, b.x + 0.5f, b.y + 0.5f, b.w - 1.f, b.h - 1.f, 1.5f,
                    1.f, RuntimeStyleNow(ctx->app).ring);
}

// inline.rs prepaint_link_targets: a focusable stand-in over a link, so the
// keyboard reaches links in reading order as it reaches a Link: a tab stop
// with the link role and its text as name, which Enter activates. The pointer
// opens links from the text itself and a press keeps focus on the text, so
// the target takes no pointer hit.
static El* NewTextLinkTarget(Arena* a, const El* link, Str name) {
    El* e = Div(a)->Absolute()->Role(AccessibilityRole::Link)->AriaLabel(name);
    e->onClick = link->onClick;
    e->listener = link->listener;
    e->lifecycle = ArenaNew<ElLifecycle>(a);
    e->lifecycle->wheelHitOnly = true;
    e->customPaint = &PaintTextLinkTarget;
    return e;
}

// AnyElement::prepaint_as_root: the target is placed once the text has its
// box, and joins the tree there for the focus order, accessibility and paint.
static void PlaceTextLinkTarget(El* owner, El* target, Bounds bounds,
                                uint32_t key, int index) {
    if (bounds.w <= 0 || bounds.h <= 0) return;
    target->x = bounds.x;
    target->y = bounds.y;
    target->w = bounds.w;
    target->h = bounds.h;
    if (target->style.focusId) return;
    uint32_t path =
        IdFoldName(owner->pathId, fmt("text-link-%u-%d", key, index));
    int focus = (int)(path & 0x3fffffff);
    target->FocusId(focus ? focus : 1);
    owner->Child(target);
}

// inline.rs first_line_bounds: the first line a link is drawn on, where its
// focus ring shows and where a menu opened from the keyboard is placed.
static Bounds LinkFirstLineBounds(PaintCtx* ctx, const El* text, int start,
                                  int end) {
    Bounds rects[8];
    int count = ElTextRangeRects(ctx, text, start, end, rects, dimofi(rects));
    Bounds line = {};
    for (int i = 0; i < count; i++) {
        if (rects[i].w <= 0) continue;
        if (line.w <= 0) {
            line = rects[i];
        } else if (std::abs(rects[i].y - line.y) < 0.5f) {
            float right = std::max(line.Right(), rects[i].Right());
            line.x = std::min(line.x, rects[i].x);
            line.w = right - line.x;
        }
    }
    return line;
}

static void PlaceShapedTextLinks(PaintCtx* ctx, El* text, void* data) {
    if (LayoutInScratchPass()) return;
    auto* links = static_cast<const ArenaVec<ShapedTextLink>*>(data);
    for (const ShapedTextLink& link : *links) {
        PlaceTextLinkTarget(
            text, link.stop,
            LinkFirstLineBounds(ctx, text, link.start, link.end), link.key,
            link.index);
    }
}

// A link of a word flow: the words it was laid out as.
struct FlowTextLink {
    El* stop;
    const char* href;
    int start;
    int end;
    int index;
    ArenaVec<El*> words;
};

struct FlowTextLinks {
    ArenaVec<FlowTextLink> links;
    uint32_t key = 0;
    float lineHeight = 0;
};

static void PlaceFlowTextLinks(PaintCtx* ctx, El* flow, void* data) {
    if (LayoutInScratchPass()) return;
    auto* links = static_cast<FlowTextLinks*>(data);
    for (const FlowTextLink& link : links->links) {
        Bounds line = {};
        for (const El* word : link.words) {
            Bounds b = word->Bounds();
            const InlineTextFragment* part =
                word->lifecycle ? word->lifecycle->inlineTextFragment : nullptr;
            // The first word of a shared run (ShapeInlineObjectRows) covers
            // the words shaped with it.
            if (part && len(word->text) > part->end - part->start)
                b = LinkFirstLineBounds(ctx, word, 0, part->end - part->start);
            if (b.w <= 0) continue;
            b.h = std::min(b.h, links->lineHeight);
            if (line.w <= 0) {
                line = b;
            } else if (std::abs(b.y - line.y) < 0.5f) {
                float right = std::max(line.Right(), b.Right());
                line.x = std::min(line.x, b.x);
                line.w = right - line.x;
            }
        }
        PlaceTextLinkTarget(flow, link.stop, line, links->key, link.index);
    }
}

static uint32_t ShapedTextLinkPath(const El* element,
                                   const ShapedTextLink& link) {
    return IdFoldName(element->pathId, fmt("inline-link-%d", link.index));
}

static TextSpan ShapedTextLinkHover(const PaintCtx* paint, void* data) {
    auto* links = static_cast<const ArenaVec<ShapedTextLink>*>(data);
    for (const ShapedTextLink& link : *links) {
        const ElLifecycle* state = link.target->lifecycle;
        if (state && state->linkHoverId == paint->hoveredTextLink) {
            return {link.start, link.end, state->linkHoverColor};
        }
    }
    return {};
}

static void PaintShapedTextLinks(PaintCtx* paint, El* element, void* data) {
    auto* links = static_cast<const ArenaVec<ShapedTextLink>*>(data);
    for (const ShapedTextLink& link : *links) {
        Bounds localRects[16];
        Bounds* rects = localRects;
        int capacity = 16;
        int count = ElTextRangeRects(paint, element, link.start, link.end,
                                     rects, capacity);
        while (count == capacity && capacity < link.end - link.start) {
            capacity = std::min(capacity * 2, link.end - link.start);
            auto* more =
                (Bounds*)Alloc(element->arena, capacity * (int)sizeof(Bounds));
            if (!more) break;
            rects = more;
            count = ElTextRangeRects(paint, element, link.start, link.end,
                                     rects, capacity);
        }
        uint32_t path = ShapedTextLinkPath(element, link);
        for (int i = 0; i < count; i++) {
            PaintInlineLinkHit(paint, link.target, rects[i], path);
        }
    }
}

static const InlineTextFragment* InlineFragment(const El* element) {
    return element && element->lifecycle
               ? element->lifecycle->inlineTextFragment
               : nullptr;
}

static TextFontRanges SliceInlineFonts(Arena* arena, TextFontRanges fonts,
                                       int start, int end) {
    ArenaVec<TextFontRange> slice;
    int lo = 0;
    int hi = fonts.count;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (fonts.ranges[mid].hi <= start)
            lo = mid + 1;
        else
            hi = mid;
    }
    for (int i = lo; i < fonts.count; i++) {
        auto range = fonts.ranges[i];
        if (range.lo >= end) break;
        range.lo = std::max(range.lo, start) - start;
        range.hi = std::min(range.hi, end) - start;
        slice.Append(arena, range);
    }
    return {slice.Flatten(arena), len(slice)};
}

static bool CanShareObjectProse(const MdRun* run) {
    return !run->hasCustom && !len(run->imgSrc) && !(run->marks & MdCode) &&
           run->script == TextScript::None;
}

static InlineTextAdvances* ObjectProseAdvances(Arena* arena, const MdRun* run,
                                               int runStart, Str flow,
                                               int start, int weight,
                                               const HighlightStyle& strong) {
    ArenaVec<TextFontRange> fonts;
    int end = 0;
    for (auto* next = run; next && CanShareObjectProse(next);
         next = next->next) {
        int at = end;
        int size = len(next->text) - runStart;
        const char* text = size > 0 ? next->text.s + runStart : nullptr;
        const char* hardBreak =
            text ? (const char*)memchr(text, '\n', (size_t)size) : nullptr;
        end += hardBreak ? (int)(hardBreak - text) : size;
        uint16_t face =
            (weight < 3 && (next->marks & MdBold)) ? kFontWeightBold : 0;
        auto italic = next->marks & MdItalic ? HighlightFontStyle::Italic
                                             : HighlightFontStyle::Inherit;
        if (next->marks & MdBold) {
            if (strong.weight != FontWeight{})
                face = FontWeightBits(strong.weight, kFontWeightBold);
            if (italic == HighlightFontStyle::Inherit)
                italic = strong.fontStyle;
        }
        if (at < end && (face || italic != HighlightFontStyle::Inherit))
            fonts.Append(arena, {at, end, face, italic});
        if (hardBreak) break;
        runStart = 0;
    }
    auto* advances = ArenaNew<InlineTextAdvances>(arena);
    advances->text = Str(flow.s + start, end);
    advances->fonts = {fonts.Flatten(arena), len(fonts)};
    return advances;
}

struct ObjectProsePaint {
    ArenaVec<ShapedTextLink> links;
    void (*afterPaint)(PaintCtx*, El*, void*) = nullptr;
    void* user = nullptr;
};

static TextSpan ObjectProseLinkHover(const PaintCtx* paint, void* data) {
    auto* state = static_cast<ObjectProsePaint*>(data);
    return ShapedTextLinkHover(paint, &state->links);
}

static void PaintObjectProse(PaintCtx* paint, El* element, void* data) {
    auto* state = static_cast<ObjectProsePaint*>(data);
    if (state->afterPaint) state->afterPaint(paint, element, state->user);
    PaintShapedTextLinks(paint, element, &state->links);
}

static void DecorateObjectProse(El* word, bool strike) {
    bool mark = word->style.hasBg;
    if (!strike && !mark) return;
    ArenaVec<TextSpan> spans;
    int start = 0;
    auto append = [&](TextSpan span) {
        if (mark) span.bg = word->style.bg.color;
        if (!span.color.a) span.color = word->style.color;
        spans.Append(word->arena, span);
    };
    auto whole = [&](int end) {
        if (start < end) append({start, end, word->style.color});
    };
    for (int i = 0; i < word->nSpans; i++) {
        auto span = word->spans[i];
        whole(span.lo);
        append(span);
        start = span.hi;
    }
    whole(len(word->text));
    auto* ranges = spans.Flatten(word->arena);
    if (strike) {
        word->lifecycle->strikes = ranges;
        word->lifecycle->strikeCount = len(spans);
    }
    if (mark) {
        // The mark follows the shaped glyphs and paints over selection.
        word->style.hasBg = false;
        word->Spans(ranges, len(spans));
    }
}

static float ElFirstBaseline(PaintCtx* ctx, const El* e) {
    TextLayout* tl = ElTextLayout(ctx, e);
    if (!tl) return -1.f;
    float baseline = ElTextContentBounds(e).y + TextLayoutBaseline(tl);
    TextLayoutRelease(tl);
    return baseline;
}

static void CollectRowWords(El* e, ArenaVec<El*>* words) {
    for (El* c = e->first; c; c = c->next) {
        if (c->first) {
            CollectRowWords(c, words);
        } else if (len(c->text) > 0) {
            words->Append(e->arena, c);
        }
    }
}

static float InlineScriptShift(const El* e) {
    return e->lifecycle ? e->lifecycle->inlineScriptShiftEm : 0;
}

// Inline code is set smaller and in another face, and its box takes the
// line's full height, so its glyphs would sit above the words beside it.
// Rust shapes the line as one run on a shared baseline; here the code text
// drops to the baseline of a word on the same line.
static void AlignInlineCodeRow(PaintCtx* ctx, El* row, void*) {
    ArenaVec<El*> words;
    CollectRowWords(row, &words);
    for (int i = 0; i < words.len; i++) {
        El* code = words[i];
        if (!code->lifecycle || !code->lifecycle->inlineCodeBox ||
            InlineScriptShift(code) != 0)
            continue;
        const El* word = nullptr;
        for (int j = 0; j < words.len && !word; j++) {
            const El* w = words[j];
            bool isCode = w->lifecycle && w->lifecycle->inlineCodeBox;
            if (!isCode && InlineScriptShift(w) == 0 &&
                std::abs(w->Bounds().y - code->Bounds().y) < 0.5f) {
                word = w;
            }
        }
        if (!word) continue;
        code->lifecycle->inlineCodeDrop = 0;
        float target = ElFirstBaseline(ctx, word);
        float own = ElFirstBaseline(ctx, code);
        float drop = target - own;
        if (target >= 0 && own >= 0 && drop > 0 &&
            drop < ElTextContentBounds(code).h) {
            code->lifecycle->inlineCodeDrop = drop;
        }
    }
}

// The flex pass used the shaped advances to place words and atomic objects.
// Each contiguous visual text span becomes one run for paint and editor
// geometry. Keep the first fragment's source offset for source selection.
static void ShapeInlineObjectRows(PaintCtx*, El* row, void*) {
    // Word groups enforce Unicode break opportunities during flex layout.
    // Their children can share a shaped run with neighboring words.
    for (El** link = &row->first; *link;) {
        El* item = *link;
        if (!item->lifecycle || !item->lifecycle->inlineTextGroup) {
            link = &item->next;
            continue;
        }
        *link = item->first;
        item->last->next = item->next;
        if (row->last == item) row->last = item->last;
        link = &item->last->next;
    }
    for (El* word = row->first; word; word = word->next) {
        auto* fragment = InlineFragment(word);
        if (fragment) DecorateObjectProse(word, fragment->strike);
    }
    for (El* first = row->first; first; first = first->next) {
        const InlineTextFragment* start = InlineFragment(first);
        if (!start || first->style.width == kAuto) {
            continue;
        }
        El* last = first;
        int end = start->end;
        while (El* next = last->next) {
            const InlineTextFragment* part = InlineFragment(next);
            if (!part || part->advances != start->advances ||
                part->start != end || next->y != first->y ||
                next->style.width == kAuto ||
                std::abs(next->x - last->Bounds().Right()) > 0.01f)
                break;
            last = next;
            end = part->end;
        }
        if (last == first) continue;
        ArenaVec<TextSpan> spans;
        ArenaVec<TextSpan> washes;
        ArenaVec<TextSpan> underlines;
        ArenaVec<TextSpan> strikes;
        ArenaVec<TextFade> fades;
        ArenaVec<SourceSegment> mapped;
        ArenaVec<SelSourceSpan> sourceStyles;
        ObjectProsePaint* sharedPaint = nullptr;
        ShapedTextLink link = {};
        Str linkHref;
        auto finishLink = [&]() {
            if (link.target) sharedPaint->links.Append(first->arena, link);
            link = {};
        };
        for (El* part = first;; part = part->next) {
            auto* fragment = InlineFragment(part);
            int offset = fragment->start - start->start;
            auto append = [&](auto& output, const auto* ranges, int count) {
                for (int i = 0; i < count; i++) {
                    auto range = ranges[i];
                    range.lo += offset;
                    range.hi += offset;
                    output.Append(first->arena, range);
                }
            };
            int partLen = len(part->text);
            if (RgbaEq(part->style.color, first->style.color)) {
                append(spans, part->spans, part->nSpans);
            } else {
                int at = 0;
                for (int i = 0; i < part->nSpans; i++) {
                    auto span = part->spans[i];
                    if (at < span.lo)
                        spans.Append(
                            first->arena,
                            {offset + at, offset + span.lo, part->style.color});
                    at = span.hi;
                    span.lo += offset;
                    span.hi += offset;
                    if (!span.color.a) span.color = part->style.color;
                    spans.Append(first->arena, span);
                }
                if (at < partLen)
                    spans.Append(first->arena, {offset + at, offset + partLen,
                                                part->style.color});
            }
            if (part->selectable) {
                sourceStyles.Append(first->arena,
                                    {offset, offset + partLen, part->selSrc});
            }
            if (auto* map = part->selMap) {
                int firstSegment = 0;
                int segmentEnd = map->count;
                while (firstSegment < segmentEnd) {
                    int mid = firstSegment + (segmentEnd - firstSegment) / 2;
                    if (map->segments[mid].renderedEnd <= map->offset)
                        firstSegment = mid + 1;
                    else
                        segmentEnd = mid;
                }
                for (int i = firstSegment; i < map->count; i++) {
                    auto segment = map->segments[i];
                    if (segment.renderedStart >= map->offset + partLen) break;
                    int lo = std::max(segment.renderedStart, map->offset);
                    int hi =
                        std::min(segment.renderedEnd, map->offset + partLen);
                    if (lo >= hi) continue;
                    segment.sourceStart = MappedSourceStart(segment, lo);
                    // Use the original source bounds when mapping the end.
                    segment.sourceEnd = MappedSourceEnd(map->segments[i], hi);
                    segment.renderedStart = offset + lo - map->offset;
                    segment.renderedEnd = offset + hi - map->offset;
                    mapped.Append(first->arena, segment);
                }
            }
            if (fragment->href.s != linkHref.s) {
                finishLink();
                linkHref = fragment->href;
            }
            if (len(linkHref)) {
                if (!link.target) {
                    if (!sharedPaint)
                        sharedPaint = ArenaNew<ObjectProsePaint>(first->arena);
                    auto* target = Div(first->arena);
                    target->cursor = part->cursor;
                    target->onClick = part->onClick;
                    target->listener = part->listener;
                    if (part->lifecycle->linkTooltip || part->lifecycle
                                                            ->linkHoverId) {
                        target->lifecycle = ArenaNew<ElLifecycle>(first->arena);
                        target->lifecycle->linkTooltip = part->lifecycle
                                                             ->linkTooltip;
                        target->lifecycle
                            ->linkHoverColor = part->lifecycle->linkHoverColor;
                        target->lifecycle->linkHoverId = part->lifecycle
                                                             ->linkHoverId;
                    }
                    link = {target,  offset, offset, len(sharedPaint->links),
                            nullptr, 0};
                }
                link.end = offset + partLen;
                if (part == first) {
                    first->onClick = {};
                    first->listener = {};
                    first->cursor = CursorKind::Arrow;
                    first->lifecycle->linkTooltip = nullptr;
                    first->lifecycle->linkHoverId = 0;
                }
            }
            append(washes, part->washes, part->nWashes);
            first->glyphWashes |= part->glyphWashes;
            append(underlines, part->underlines, part->nUnderlines);
            append(strikes, part->lifecycle->strikes,
                   part->lifecycle->strikeCount);
            int fadeCount = 0;
            const TextFade* partFades = part->FadesGet(&fadeCount);
            append(fades, partFades, fadeCount);
            if (part != first && part->rangeOut) {
                first->RangeOut(part->rangeOutLo + offset,
                                part->rangeOutHi + offset, part->rangeOut);
                first->lifecycle->afterPaint = part->lifecycle->afterPaint;
                first->lifecycle->user = part->lifecycle->user;
            }
            // The editor may have retained the original fragment pointer.
            if (part != first) part->text = {};
            if (part == last) break;
        }
        finishLink();
        first->text =
            Str(start->advances->text.s + start->start, end - start->start);
        first->lifecycle->fontRanges = SliceInlineFonts(
            first->arena, start->advances->fonts, start->start, end);
        first->lifecycle->strikes = strikes.Flatten(first->arena);
        first->lifecycle->strikeCount = len(strikes);
        if (len(sourceStyles) || len(mapped)) {
            auto* map = ArenaNew<SelSourceMap>(first->arena);
            map->segments = mapped.Flatten(first->arena);
            map->count = len(mapped);
            map->spans = sourceStyles.Flatten(first->arena);
            map->spanCount = len(sourceStyles);
            first->SelMap(map);
        }
        if (sharedPaint) {
            sharedPaint->afterPaint = first->lifecycle->afterPaint;
            sharedPaint->user = first->lifecycle->user;
            first->lifecycle->afterPaint = &PaintObjectProse;
            first->lifecycle->hoveredLinkSpan = &ObjectProseLinkHover;
            first->lifecycle->user = sharedPaint;
        }
        first->Spans(spans.Flatten(first->arena), len(spans))
            ->Washes(washes.Flatten(first->arena), len(washes))
            ->Underlines(underlines.Flatten(first->arena), len(underlines))
            ->Fades(fades.Flatten(first->arena), len(fades));
        first->w = last->Bounds().Right() - first->x;
        first->laidMaxW = first->w;
        first->laidLayout = nullptr;
        first->next = last->next;
        if (row->last == last) row->last = first;
    }
}

static float InlineFlowTrailingSpaces(PaintCtx* ctx, El* last) {
    if (last->lifecycle && last->lifecycle->inlineTextGroup) last = last->last;
    if (!last || last->kind != ElKind::Text) return 0;
    int end = len(last->text);
    int trimmed = end;
    while (trimmed > 0 && last->text.s[trimmed - 1] == ' ') trimmed--;
    if (trimmed == end) return 0;
    TextLayout* layout = ElTextLayout(ctx, last);
    if (!layout) return 0;
    float fullX = 0, fullY = 0, trimmedX = 0, trimmedY = 0, h = 0;
    bool measured = TextLayoutPointAt(layout, last->text, last->style.wrap, end,
                                      &fullX, &fullY, &h, true) &&
                    TextLayoutPointAt(layout, last->text, last->style.wrap,
                                      trimmed, &trimmedX, &trimmedY, &h, true);
    TextLayoutRelease(layout);
    return measured && fullY == trimmedY ? std::max(0.f, fullX - trimmedX) : 0;
}

// `byY`: the row was reordered for bidi text (ReorderInlineFlowLine), so
// a line is the fragments whose boxes overlap vertically, not a run of
// rising x.
static El* InlineFlowLineLast(El* first, bool byY = false) {
    El* last = first;
    if (byY) {
        while (last->next && last->next->y < last->Bounds().Bottom() &&
               last->next->Bounds().Bottom() > last->y)
            last = last->next;
        return last;
    }
    // The flex layout has packed fragments from the left. A return to the
    // start marks a new soft-wrapped row.
    while (last->next && last->next->x + 0.01f >= last->Bounds().Right())
        last = last->next;
    return last;
}

static void ReverseInts(int* v, int n) {
    for (int i = 0, j = n - 1; i < j; i++, j--) {
        int t = v[i];
        v[i] = v[j];
        v[j] = t;
    }
}

static ParagraphBidi InlineUnitBidi(const El* e) {
    if (e->kind == ElKind::Text) return FirstStrongBidi(e->text);
    for (const El* c = e->first; c; c = c->next) {
        ParagraphBidi dir = InlineUnitBidi(c);
        if (dir == ParagraphBidi::Left || dir == ParagraphBidi::Right)
            return dir;
    }
    return ParagraphBidi::Neutral;
}

// UAX #9 for one line of a word-flow row, a fragment at a time: each
// fragment is shaped on its own, in its first strong character's direction,
// and takes that as its level; one without a strong character takes its
// neighbours' when they agree and the paragraph's otherwise. Runs against
// the paragraph's direction are reversed (L2) and the fragments packed in
// that order from `left`. A fragment's trailing space is on its own end, so
// the last one of a run against the paragraph's direction is moved to the
// run's other end, between the run and the text after it. No Rust twin.
static void ReorderInlineFlowLine(PaintCtx* ctx, El* first, El* next,
                                  bool rtl) {
    int count = 0;
    for (El* c = first; c != next; c = c->next) count++;
    if (count < 2) return;
    struct Unit {
        El* el;
        float w;
        float space;
        bool rtl;
        bool strong;
    };
    Unit* units = (Unit*)Alloc(first->arena, count * (int)sizeof(Unit));
    int* order = (int*)Alloc(first->arena, count * (int)sizeof(int));
    if (!units || !order) return;
    float left = first->x;
    int i = 0;
    for (El* c = first; c != next; c = c->next, i++) {
        ParagraphBidi dir = InlineUnitBidi(c);
        units[i] = {c, c->w, InlineFlowTrailingSpaces(ctx, c),
                    dir == ParagraphBidi::Right,
                    dir == ParagraphBidi::Left || dir == ParagraphBidi::Right};
        left = std::min(left, c->x);
    }
    for (i = 0; i < count; i++) {
        if (units[i].strong) continue;
        int before = i - 1;
        while (before >= 0 && !units[before].strong) before--;
        int after = i + 1;
        while (after < count && !units[after].strong) after++;
        bool prev = before >= 0 ? units[before].rtl : rtl;
        bool following = after < count ? units[after].rtl : rtl;
        units[i].rtl = prev == following ? prev : rtl;
    }
    // L2 with two levels: reverse each run against the paragraph, then the
    // whole line when the paragraph is right to left.
    for (i = 0; i < count; i++) order[i] = i;
    for (i = 0; i < count;) {
        int end = i;
        while (end < count && units[end].rtl != rtl) end++;
        ReverseInts(order + i, end - i);
        i = end > i ? end : i + 1;
    }
    if (rtl) ReverseInts(order, count);
    float x = left;
    for (i = 0; i < count; i++) {
        Unit& u = units[order[i]];
        float shift = 0;
        // The run's last fragment in logical order is the end of a run
        // against the paragraph: its space goes to the far side.
        int logical = order[i];
        if (u.rtl != rtl) {
            int lastInRun = logical;
            while (lastInRun + 1 < count && units[lastInRun + 1].rtl != rtl)
                lastInRun++;
            float space = units[lastInRun].space;
            shift = u.rtl ? -space : space;
        }
        LayoutMoveEl(u.el, x + shift, u.el->y);
        x += u.w;
    }
}

static void PositionInlineFlowRows(PaintCtx* ctx, El* row, uint8_t bidi) {
    uint8_t align = row->style.textAlign;
    if (bidi) {
        // Lines first: reordering breaks the rising x they are read from.
        ArenaVec<El*> starts;
        for (El* first = row->first; first;) {
            starts.Append(row->arena, first);
            first = InlineFlowLineLast(first)->next;
        }
        for (int i = 0; i < starts.len; i++) {
            El* next = i + 1 < starts.len ? starts[i + 1] : nullptr;
            ReorderInlineFlowLine(ctx, starts[i], next, bidi == 2);
        }
        if (align != MdAlignCenter && align != MdAlignRight) return;
        for (int i = 0; i < starts.len; i++) {
            El* next = i + 1 < starts.len ? starts[i + 1] : nullptr;
            // The glyphs' extent: a trailing space sits on its fragment's
            // own end, the right for left-to-right text.
            float lo = 0, hi = 0;
            bool any = false;
            for (El* c = starts[i]; c != next; c = c->next) {
                float space = InlineFlowTrailingSpaces(ctx, c);
                bool cRtl = InlineUnitBidi(c) == ParagraphBidi::Right;
                float l = c->x + (cRtl ? space : 0);
                float r = c->Bounds().Right() - (cRtl ? 0 : space);
                lo = any ? std::min(lo, l) : l;
                hi = any ? std::max(hi, r) : r;
                any = true;
            }
            float shift =
                row->x + InlineFlowRowLeft(align, row->w, hi - lo) - lo;
            for (El* c = starts[i]; c != next; c = c->next)
                LayoutMoveEl(c, c->x + shift, c->y);
        }
        return;
    }
    if (align != MdAlignCenter && align != MdAlignRight) return;
    for (El* first = row->first; first;) {
        El* last = InlineFlowLineLast(first);
        float width = last->Bounds().Right() - row->x -
                      InlineFlowTrailingSpaces(ctx, last);
        float left = InlineFlowRowLeft(align, row->w, width);
        El* next = last->next;
        if (left > 0) {
            for (El* c = first; c != next; c = c->next) {
                LayoutMoveEl(c, c->x + left, c->y);
            }
        }
        first = next;
    }
}

struct InlineFlowRowStyle {
    // The paragraph holds right-to-left text and its words are shaped one
    // by one: its lines are put in visual order (ReorderInlineFlowLine), in
    // 1 a left-to-right paragraph, 2 a right-to-left one. 0 leaves them in
    // source order.
    uint8_t bidi = 0;
    bool shareProse = false;
    bool hasCode = false;
    bool hasImages = false;
    bool selectable = false;
    float scriptBodyFont = 0;
    float imageBodyLineHeight = 0;
};

// Flexbox measures the line using baseline, top and bottom alignment.
// In inline flow a tall bottom-aligned image grows the space above the
// baseline group, so move that group within the line box flex just made.
static void PositionBottomAlignedImageRows(El* row, float bodyLineHeight) {
    for (El* first = row->first; first;) {
        El* last = InlineFlowLineLast(first);
        El* next = last->next;
        auto lineAligned = [](const El* e) {
            return e->lifecycle && e->lifecycle->inlineImageGroup &&
                   (e->style.alignSelf == FlexAlign::Start ||
                    e->style.alignSelf == FlexAlign::End);
        };
        float top = 0;
        float bottom = 0;
        bool haveBody = false;
        for (const El* child = first; child != next; child = child->next) {
            if (lineAligned(child)) continue;
            top = haveBody ? std::min(top, child->y) : child->y;
            bottom = haveBody ? std::max(bottom, child->Bounds().Bottom())
                              : child->Bounds().Bottom();
            haveBody = true;
        }
        float height = std::max(bodyLineHeight, bottom - top);
        float shift = 0;
        for (const El* child = first; child != next; child = child->next) {
            if (!lineAligned(child) || child->h <= height) continue;
            if (child->style.alignSelf == FlexAlign::End)
                shift += child->h - height;
            height = child->h;
        }
        if (shift > 0) {
            for (El* child = first; child != next; child = child->next) {
                if (!lineAligned(child))
                    LayoutMoveEl(child, child->x, child->y + shift);
            }
        }
        first = next;
    }
}

static void PositionInlineScripts(PaintCtx* ctx, El* row, float bodyFont) {
    ArenaVec<El*> words;
    CollectRowWords(row, &words);
    TextLayout* body =
        TextLayoutNew(ctx, StrL("M"), bodyFont, 0, false, kFontWeightNormal, 0,
                      nullptr, TextAlign::Left);
    float bodyBaseline = body ? TextLayoutBaseline(body) : bodyFont * 0.8f;
    if (body) TextLayoutRelease(body);
    for (El* word : words) {
        float shift = InlineScriptShift(word);
        if (shift == 0) continue;
        float baseline = ElFirstBaseline(ctx, word);
        if (baseline < 0) baseline = word->y + word->laidFont * 0.8f;
        float target = word->y + bodyBaseline - word->laidFont * shift;
        // Move the existing box after layout. The visual row keeps its
        // body leading, while paint and editor geometry share the offset.
        LayoutMoveEl(word, word->x, word->y + target - baseline);
    }
}

static void SetInlineFlowSelectionRow(PaintCtx* ctx, El* fragment,
                                      const Bounds* line) {
    if (fragment->lifecycle && fragment->lifecycle->inlineTextGroup) {
        for (El* c = fragment->first; c; c = c->next)
            SetInlineFlowSelectionRow(ctx, c, line);
        return;
    }
    if (!fragment->selectable || fragment->kind != ElKind::Text ||
        !len(fragment->text))
        return;
    Bounds text = ElTextContentBounds(fragment);
    if (text.y <= line->y && text.Bottom() >= line->Bottom()) return;
    if (fragment->style.wrap) {
        TextLayout* layout = ElTextLayout(ctx, fragment);
        if (!layout) return;
        float x = 0, top = 0, h = 0, bottom = 0;
        bool singleLine =
            TextLayoutPointAt(layout, fragment->text, true, 0, &x, &top, &h,
                              false) &&
            TextLayoutPointAt(layout, fragment->text, true, len(fragment->text),
                              &x, &bottom, &h, true) &&
            top == bottom;
        TextLayoutRelease(layout);
        if (!singleLine) return;
    }
    if (!fragment->lifecycle)
        fragment->lifecycle = ArenaNew<ElLifecycle>(fragment->arena);
    fragment->lifecycle->inlineSelectionRow = line;
}

static void SetInlineFlowSelectionRows(PaintCtx* ctx, El* row, bool byY) {
    for (El* first = row->first; first;) {
        El* next = InlineFlowLineLast(first, byY)->next;
        float top = first->y;
        float bottom = first->Bounds().Bottom();
        bool hasImage = false;
        for (El* c = first; c != next; c = c->next) {
            top = std::min(top, c->y);
            bottom = std::max(bottom, c->Bounds().Bottom());
            hasImage |= c->lifecycle && c->lifecycle->inlineImageGroup;
        }
        if (hasImage) {
            auto* line = ArenaNew<Bounds>(row->arena);
            *line = {0, top, 0, bottom - top};
            for (El* c = first; c != next; c = c->next)
                SetInlineFlowSelectionRow(ctx, c, line);
        }
        first = next;
    }
}

static void MarkInlineFlowFragments(El* e) {
    for (El* c = e->first; c; c = c->next) {
        if (!c->lifecycle) c->lifecycle = ArenaNew<ElLifecycle>(e->arena);
        c->lifecycle->inlineFlowFragment = true;
        if (c->first) MarkInlineFlowFragments(c);
    }
}

static void InlineFlowRowPrepaint(PaintCtx* ctx, El* row, void* data) {
    auto* style = static_cast<InlineFlowRowStyle*>(data);
    if (style->imageBodyLineHeight > 0)
        PositionBottomAlignedImageRows(row, style->imageBodyLineHeight);
    PositionInlineFlowRows(ctx, row, style->bidi);
    if (style->shareProse) ShapeInlineObjectRows(ctx, row, nullptr);
    if (style->hasCode) AlignInlineCodeRow(ctx, row, nullptr);
    if (style->scriptBodyFont > 0)
        PositionInlineScripts(ctx, row, style->scriptBodyFont);
    if (style->selectable) {
        MarkInlineFlowFragments(row);
        // Every selectable flow line, not only one with an image: inline
        // code makes the line taller than the words beside it, and the
        // I-beam covers that whole line.
        SetInlineFlowSelectionRows(ctx, row, style->bidi);
    }
}

El* TextView::Inline(MdNode* n, float font, Rgba color, int weight,
                     uint8_t align) {
    uint8_t blockAlign = InheritedBlockAlign(n);
    // A paragraph is laid out in its list's direction or most of its words'
    // (MdBlockBidi), and a right-to-left one starts at the right. No Rust
    // twin.
    uint8_t bidi = listBidi ? listBidi : MdBlockBidi(a, n);
    bool hasRtl = MdRunsHaveRtl(n);
    if (bidi == 2 && blockAlign == MdAlignDefault) blockAlign = MdAlignRight;
    // An editor leaf is laid out even when empty, so the editor gets a
    // line box for the caret. A plain empty paragraph stays empty.
    if (!n->runFirst) {
        if (!n->hasEditorKey || !EditorHostOn()) {
            return Div(a);
        }
        El* t = TextEl(a, StrL(""))->Font(font)->Wrap();
        t->MinH(FontLen(cx, font * LineMult()));
        EditorHostWatch(a, t, n);
        return t;
    }
    int leafRangeCount = 0;
    LeafRanges(this, n, &leafRangeCount);
    if (!n->hasEditorKey && leafRangeCount == 0 &&
        CanShapeStyledLine(n, hasRtl)) {
        StrBuilder line(a);
        ArenaVec<TextHighlight> styles;
        ArenaVec<SourceSegment> mapped;
        ArenaVec<SelSourceSpan> sourceStyles;
        ArenaVec<ShapedTextLink>* links = nullptr;
        Str lastLink;
        for (const MdRun* run = n->runFirst; run; run = run->next) {
            int start = len(line);
            line.Append(run->text);
            uint8_t marks = run->marks;
            Str href = (marks & MdLink) ? run->href : Str{};
            if ((marks & MdLink) && linkHook) {
                TextViewLink link = {href, run->linkTitle};
                if (linkHook(&link, cx->app, linkHookData)) {
                    href = StrDup(a, link.url);
                } else {
                    marks = (uint8_t)(marks & ~MdLink);
                    href = {};
                }
            }
            if (marks && start < len(line)) {
                HighlightStyle style;
                if (marks & MdBold) {
                    style = StrongRunStyle(
                        textViewStyle.strong,
                        weight < 3 ? FontWeight::Bold : FontWeight{});
                }
                if (marks & MdItalic) {
                    style.fontStyle = HighlightFontStyle::Italic;
                }
                if (marks & (MdUnderline | MdLink)) style.underline = {1};
                if (marks & MdDel) style.strike = {1};
                if (marks & MdLink) {
                    style.hasColor = true;
                    style.color = textViewStyle.link;
                    style.underline.hasColor = true;
                    style.underline.color = style.color;
                    style.underline.color
                        .a = (uint8_t)((float)style.color.a * 0.4f + 0.5f);
                }
                styles.Append(a, {start, len(line), style});
            }
            if (len(href) && start < len(line)) {
                if (!links) links = ArenaNew<ArenaVec<ShapedTextLink>>(a);
                int linkCount = len(*links);
                if (linkCount && lastLink.s == run->href.s &&
                    (*links)[linkCount - 1].end == start) {
                    (*links)[linkCount - 1].end = len(line);
                } else {
                    El* target = Div(a);
                    BindViewLink(target, href, true);
                    links
                        ->Append(a, {target, start, len(line), nextShapedLink++,
                                     nullptr, LinkTargetKey()});
                }
            }
            lastLink = href ? run->href : Str{};
            if (selectable || hitTestable) {
                if (selectable && start < len(line)) {
                    sourceStyles.Append(
                        a, {start, len(line),
                            SrcMarkGroup(run->marks, run->href,
                                         TextScript::None, run->linkTitle)});
                }
                for (int i = 0; i < run->segmentCount; ++i) {
                    SourceSegment segment = run->segments[i];
                    segment.renderedStart += start;
                    segment.renderedEnd += start;
                    mapped.Append(a, segment);
                }
            }
        }
        El* t = TextEl(a, line.TakeStr())->Font(font)->Wrap();
        if (color.a) t->Fg(color);
        ApplyWeight(t, weight);
        t->Highlights(styles.Flatten(a), len(styles));
        SetBlockTextDirection(t, bidi);
        if (links) {
            for (ShapedTextLink& link : *links) {
                Str name(t->text.s + link.start, link.end - link.start);
                link.stop = NewTextLinkTarget(a, link.target, name);
            }
            if (!t->lifecycle) t->lifecycle = ArenaNew<ElLifecycle>(a);
            t->lifecycle->afterLayout = &PlaceShapedTextLinks;
            t->lifecycle->afterPaint = &PaintShapedTextLinks;
            t->lifecycle->hoveredLinkSpan = &ShapedTextLinkHover;
            t->lifecycle->user = links;
        }
        const SelSourceSpan* spans =
            selectable ? sourceStyles.Flatten(a) : nullptr;
        if (selectable) {
            t->Selectable()
                ->GlyphSelection()
                ->SelectionOwner(BaseTextViewStateCurrent(cx->app))
                ->SelSrc(spans ? spans[0].source : nullptr, !srcLineStart);
            srcLineStart = false;
        }
        if (selectable || hitTestable)
            SrcMap(t, mapped.Flatten(a), len(mapped), 0, false, spans,
                   len(sourceStyles));
        RangeWashes(t, n, 0, len(t->text));
        int reveal = 0;
        if (RevealIn(n, &reveal)) RevealMark(t, 0, reveal);
        if (align == MdAlignCenter || align == MdAlignRight) t->MaxWFrac(1.f);
        AlignBlockText(t, blockAlign);
        return t->ReportLineSpan(FontLen(cx, font * LineMult()));
    }
    // The common case is one unmarked stretch of source. Keeping it as a
    // single TextEl lets the text engine break the line on its own metrics,
    // which is both better looking and cheaper than a row of word elements.
    if (IsPlainRun(n->runFirst)) {
        El* t = TextEl(a, n->runFirst->text)->Font(font)->Wrap();
        if (color.a) {
            t->Fg(color);
        }
        ApplyWeight(t, weight);
        SetBlockTextDirection(t, bidi);
        if (selectable) {
            t->Selectable()->GlyphSelection();
            SrcMark(t, 0);
        }
        SrcMap(t, n->runFirst->segments, n->runFirst->segmentCount, 0);
        int nRanges = 0;
        const ForegroundRange* ranges = LeafRanges(this, n, &nRanges);
        ApplyTextForeground(a, t, t->text, 0, ranges, nRanges);
        RangeWashes(t, n, 0, len(n->runFirst->text));
        int reveal = 0;
        if (RevealIn(n, &reveal)) {
            RevealMark(t, 0, reveal);
        }
        // The cell aligns this box (items_center / items_end). text_align
        // paints with an offset hit-testing does not share, so a short
        // centered or right-aligned run shrinks to its glyphs. A run that
        // wraps is capped at the cell, and those lines start at the left.
        if (align == MdAlignCenter || align == MdAlignRight) {
            t->MaxWFrac(1.f);
        }
        AlignBlockText(t, blockAlign);
        t->ReportLineSpan(FontLen(cx, font * LineMult()));
        EditorHostWatch(a, t, n);
        return t;
    }
    // Otherwise the flow is a column of wrapping rows — a hard break ends a
    // row — and each row is a run of styled words. Every word carries its own
    // trailing space rather than the row carrying a gap: a gap would put a
    // space between an emphasis run and the punctuation after it ("**bold**:"
    // reads as "bold :") and would loosen wrapped-line leading.
    // A picture shares the line with words, and a picture alone in the
    // paragraph still sits on that line. The room below the baseline stays
    // under it, so the next paragraph starts where it would beside a word.
    bool inFlow = true;
    bool hasObject = false;
    bool hasImages = false;
    int wordCap = 1;
    StrBuilder flowText(a);
    for (const MdRun* r = n->runFirst; r; r = r->next) {
        bool image = len(r->imgSrc) > 0;
        bool object = r->hasCustom || image;
        hasObject |= object;
        hasImages |= inFlow && image;
        flowText.Append(object ? StrL("\xEF\xBF\xBC") : r->text);
        wordCap += len(r->text);
    }
    float bodyLineHeight = FontLen(cx, font * LineMult());
    float bodyBaseline = 0;
    float bodyAscent = 0;
    if (hasImages) {
        PaintCtx* paint = cx->win ? &cx->win->paint : nullptr;
        float bodyFont = FontLen(cx, font);
        TextLayout* line = TextLayoutNew(paint, StrL(" "), bodyFont, 0, false,
                                         (uint16_t)weight, LineMult(), nullptr);
        TextLayout* natural = TextLayoutNew(
            paint, StrL(" "), bodyFont, 0, false, (uint16_t)weight, 0, nullptr);
        bodyBaseline = line ? TextLayoutBaseline(line) : bodyFont * 0.8f;
        bodyAscent = natural ? TextLayoutBaseline(natural) : bodyBaseline;
        TextLayoutRelease(line);
        TextLayoutRelease(natural);
    }
    // The column's automatic cross size stretches in a definite container
    // and contributes its glyphs when an ancestor measures intrinsic width.
    El* col = Div(a)->FlexCol();
    col->selectionParagraph = selectable;
    if (blockAlign != MdAlignDefault) align = blockAlign;
    InlineFlowRowStyle* rowStyle = nullptr;
    auto newRow = [&]() {
        El* row = Div(a)->FlexRow()->FlexWrap();
        if (align != MdAlignDefault) row->style.textAlign = align;
        rowStyle = ArenaNew<InlineFlowRowStyle>(a);
        // Around an inline object the words share one shaped run
        // (ShapeInlineObjectRows), which the text engine orders itself.
        rowStyle->bidi = hasRtl && !hasObject ? (bidi == 2 ? 2 : 1) : 0;
        rowStyle->shareProse = hasObject;
        rowStyle->hasImages = hasImages && selectable;
        rowStyle->selectable = selectable;
        if (hasImages) {
            row->style.align = FlexAlign::Baseline;
        }
        row->customUser = rowStyle;
        row->prePaint = InlineFlowRowPrepaint;
        if (!row->lifecycle) row->lifecycle = ArenaNew<ElLifecycle>(a);
        row->lifecycle->selectionHardLine = true;
        return row;
    };
    HostFlow* hostFlow = nullptr;
    if (n->hasEditorKey && EditorHostOn()) {
        hostFlow = ArenaNew<HostFlow>(a);
        hostFlow->node = n;
        hostFlow->lineHeight = FontLen(cx, font * LineMult());
        col->prePaint = EditorHostFlowPrepaint;
        col->customUser = hostFlow;
    }
    auto reportPiece = [&](El* element, int start, int end, bool atom,
                           bool mark = false) {
        if (hostFlow && element) {
            hostFlow->pieces
                .Append(a, HostFlowPiece{element, start, end, atom, mark});
        }
    };
    El* row = newRow();
    char* word = (char*)Alloc(a, wordCap);
    if (!word) {
        return col;
    }
    int wordLen = 0;
    uint8_t marks = 0;
    Str href = {};
    Rgba highlight = {};
    bool hasHighlight = false;
    // The run the word being gathered comes from, and where in its text the
    // word starts: what the word's source map is measured from.
    MdRun* wordRun = nullptr;
    int wordStart = 0;
    bool startsAtBreak = false;
    // Leaf byte where the word being gathered starts. Custom objects and
    // images occupy one U+FFFC, not the fallback text's length.
    int wordLeaf = 0;
    int leafAt = 0;
    int nRanges = 0;
    const ForegroundRange* ranges = LeafRanges(this, n, &nRanges);
    // Where the run being walked starts in the node's text, which is the
    // byte space its range highlights use.
    int runOffset = 0;
    int nextRunOffset = 0;
    int revealOffset = 0;
    bool hasReveal = RevealIn(n, &revealOffset);
    bool shapeAroundObjects = hasObject;
    InlineTextAdvances* advances = nullptr;
    int advanceStart = 0;
    El* lastWord = nullptr;
    int lastWordLo = 0;
    El* pending = nullptr;
    El* pendingGroup = nullptr;
    Str flowSource = flowText.TakeStr();
    FlowTextLinks* flowLinks = nullptr;
    auto noteLink = [&](El* w, const char* source, int start, int end) {
        if (!flowLinks) {
            flowLinks = ArenaNew<FlowTextLinks>(a);
            flowLinks->key = LinkTargetKey();
            flowLinks->lineHeight = FontLen(cx, font * LineMult());
        }
        auto& links = flowLinks->links;
        int last = len(links) - 1;
        if (last < 0 || links[last].href != source ||
            links[last].end != start) {
            FlowTextLink link = {};
            link.stop = NewTextLinkTarget(a, w, {});
            link.href = source;
            link.start = start;
            link.index = nextShapedLink++;
            links.Append(a, link);
            last++;
        }
        FlowTextLink& link = links[last];
        link.end = end;
        link.words.Append(a, w);
        link.stop->AriaLabel(Str(flowSource.s + link.start, end - link.start));
    };
    auto reportEmptyLine = [&](int at) {
        if (row->first || !len(flowSource)) return;
        // A hard line without glyphs still owns a caret at its byte start.
        row->MinH(FontLen(cx, font * LineMult()));
        reportPiece(row, at, at, false);
    };
    auto breaks = unicode_linebreak::LineBreaks(flowSource);
    unicode_linebreak::LineBreak nextBreak;
    bool hasBreak = breaks.Next(&nextBreak);
    auto atBreak = [&](int offset) {
        while (hasBreak && nextBreak.offset < offset) {
            hasBreak = breaks.Next(&nextBreak);
        }
        return hasBreak && nextBreak.offset == offset;
    };
    auto appendPending = [&]() {
        row->Child(pending);
        pending = nullptr;
        pendingGroup = nullptr;
    };
    auto flush = [&](bool hanging = false, bool shapeLine = false) {
        if (wordLen <= 0) {
            return;
        }
        bool fragmentText = advances && !shapeLine;
        uint8_t wordMarks =
            fragmentText ? (uint8_t)(marks & ~(MdBold | MdItalic | MdDel))
                         : marks;
        const HighlightStyle* strong =
            (marks & MdBold) ? &textViewStyle.strong : nullptr;
        El* w = Word(StrDup(a, Str(word, wordLen)), font, color, wordMarks,
                     weight, href, highlight, hasHighlight, strong)
                    ->TextLeft();
        if (shapeLine || (marks & MdCode)) {
            // The text shaper wraps the span inside a single inset budget.
            w->Wrap()->MaxWFrac(1.f)->MinW(0);
        }
        bool code = (marks & MdCode) != 0;
        if (!shapeLine && !code && word[wordLen - 1] == ' ') {
            // Its spaces hang past the end of a line, as they do when a line
            // is shaped whole: adding a run doesn't move the words before it.
            if (!w->lifecycle) w->lifecycle = ArenaNew<ElLifecycle>(a);
            w->lifecycle->inlineHangSpaces = true;
        }
        bool markOver = (marks & MdHighlight) && !fragmentText && !code;
        TextScript script = wordRun ? wordRun->script : TextScript::None;
        if (script != TextScript::None) {
            if (!w->lifecycle) w->lifecycle = ArenaNew<ElLifecycle>(a);
            w->lifecycle->inlineScriptShiftEm =
                script == TextScript::Super ? 0.5f : -0.25f;
            w->Font(w->style.fontSize * 0.75f)
                ->MinH(FontLen(cx, font * LineMult()));
            rowStyle->scriptBodyFont = FontLen(cx, font);
        }
        if (code) {
            if (!w->lifecycle) w->lifecycle = ArenaNew<ElLifecycle>(a);
            w->lifecycle->inlineCodeBox = true;
            rowStyle->hasCode = true;
        }
        if (hasImages) {
            if (!w->lifecycle) w->lifecycle = ArenaNew<ElLifecycle>(a);
            w->lifecycle->layoutTextBaseline = true;
        }
        if (wordRun) {
            if (len(href))
                noteLink(w, wordRun->href.s, wordLeaf, wordLeaf + wordLen);
            SrcMark(w, wordRun->marks, wordRun->href, script,
                    wordRun->linkTitle);
            SrcMap(w, wordRun->segments, wordRun->segmentCount, wordStart);
            ApplyTextForeground(a, w, w->text, wordLeaf, ranges, nRanges);
            RangeWashes(w, n, runOffset + wordStart,
                        runOffset + wordStart + wordLen, markOver, code);
            // The word the reveal starts in, or, for a line break that lays
            // out no word, the first word after it.
            if (hasReveal && revealOut &&
                runOffset + wordStart + wordLen > revealOffset) {
                RevealMark(w, runOffset + wordStart, revealOffset);
            }
            lastWord = w;
            lastWordLo = runOffset + wordStart;
        }
        if (fragmentText) {
            if (!w->lifecycle) w->lifecycle = ArenaNew<ElLifecycle>(a);
            auto* fragment = ArenaNew<InlineTextFragment>(a);
            int start = wordLeaf - advanceStart;
            *fragment = {
                advances, start, start + wordLen, href,
                (marks & MdDel) || (strong && strong->strike.thickness > 0)};
            w->lifecycle->inlineTextFragment = fragment;
            w->lifecycle->fontRanges =
                SliceInlineFonts(a, advances->fonts, start, start + wordLen);
        }
        reportPiece(w, wordLeaf, wordLeaf + wordLen, false, markOver);
        bool joinsWord = pending && !startsAtBreak;
        if (hanging || joinsWord) {
            // A style boundary does not introduce a Unicode line break.
            // Keep the fragments separate for paint and source selection.
            if (!pendingGroup) {
                pendingGroup = Div(a)->FlexRow()->MaxWFrac(1.f)->Child(pending);
                if (hasImages) pendingGroup->style.align = FlexAlign::Baseline;
                pendingGroup->lifecycle = ArenaNew<ElLifecycle>(a);
                pendingGroup->lifecycle->inlineTextGroup = true;
                // the spaces ending its last word hang, as a word's do
                pendingGroup->lifecycle->inlineHangSpaces = true;
                pending = pendingGroup;
            }
            El* previous = pendingGroup->last;
            if (hanging && previous->lifecycle &&
                previous->lifecycle->inlineCodeBox) {
                // The suffix can hang past the line's limit. It does not
                // take space out of the code span's wrap width.
                previous->FlexNone();
                pendingGroup->prePaint = PlaceInlineCodeSuffix;
                pendingGroup->customUser = previous;
            }
            pendingGroup->Child(hanging ? w->FlexNone() : w);
        } else {
            appendPending();
            pending = w;
        }
        wordLen = 0;
    };
    for (MdRun* r = n->runFirst; r; r = r->next) {
        flush();
        if (advances && leafAt >= advanceStart + len(advances->text))
            advances = nullptr;
        marks = r->marks;
        href = (marks & MdLink) ? r->href : Str{};
        if ((marks & MdLink) && linkHook) {
            TextViewLink link = {href, r->linkTitle};
            if (linkHook(&link, cx->app, linkHookData)) {
                href = StrDup(a, link.url);
            } else {
                marks = (uint8_t)(marks & ~MdLink);
                href = {};
            }
        }
        highlight = r->highlight;
        hasHighlight = r->hasHighlight;
        runOffset = nextRunOffset;
        nextRunOffset += len(r->text);
        if (r->hasCustom) {
            appendPending();
            const MarkdownInlineRenderer* renderer =
                markdownExtensions.InlineRenderer(r->custom.name);
            InlineRenderContext context;
            context.fontSize = font;
            context.lineHeight = font * LineMult();
            context.remSize = 16;
            context.textStyle.fontSize = font;
            context.textStyle.lineHeight = LineMult();
            const HighlightStyle& strongStyle = textViewStyle.strong;
            bool strongInk = (marks & MdBold) && strongStyle.hasColor;
            context.textStyle.color =
                MarkedRunColor(this, strongInk ? strongStyle.color : color,
                               marks, highlight, hasHighlight);
            Rgba objColor = {};
            bool objFg = ObjectForeground(ranges, nRanges, leafAt, &objColor);
            if (objFg) {
                context.textStyle.color = objColor;
            }
            int inheritedWeight = (marks & MdBold) ? 3 : weight;
            context.textStyle.fontBold = inheritedWeight >= 3;
            context.textStyle.fontSemibold = inheritedWeight == 2;
            context.textStyle.fontMedium = inheritedWeight == 1;
            context.textStyle.italic = (marks & MdItalic) != 0;
            context.textStyle.fontMono = (marks & MdCode) != 0;
            context.textStyle
                .underline = (marks & MdUnderline) || (marks & MdLink);
            context.textStyle.strike = (marks & MdDel) != 0;
            InlineElement rendered;
            if (renderer) {
                if (renderer->renderInline) {
                    rendered = renderer->renderInline(cx, &r->custom, &context,
                                                      renderer->data);
                } else if (renderer->render) {
                    rendered = InlineElement::New(
                        renderer->render(cx, &r->custom, renderer->data));
                }
            }
            if (rendered.element) {
                if (objFg) {
                    rendered.element->Fg(objColor);
                }
                if (rendered.hasBaseline) {
                    rendered.element->MarginT(std::max(
                        0.f, context.lineHeight * 0.75f - rendered.baseline));
                }
                El* object = rendered.element;
                if ((selectable && len(r->custom.text) > 0) || len(href) > 0) {
                    object = Div(a)->Child(object);
                }
                BindViewLink(object, href);
                if (selectable && len(r->custom.text) > 0) {
                    object->BlockPluginSelection(r->custom.text);
                    object->selInlinePlugin = true;
                    SrcMark(object, marks, href, TextScript::None,
                            r->linkTitle);
                    if (object->selSrc && r->custom.markdown.s) {
                        auto* selectionSource = ArenaNew<SelSource>(a);
                        *selectionSource = *object->selSrc;
                        selectionSource->inlineSource = r->custom.markdown;
                        object->SelSrc(selectionSource, object->selJoin);
                    }
                }
                if (r->custom.hasSpan)
                    SrcAtom(object, r->custom.span, len(r->custom.text));
                reportPiece(object, leafAt, leafAt + 3, true);
                if (!object->style.textAlign) object->TextLeft();
                row->Child(object);
            } else if (len(r->custom.text) > 0) {
                const HighlightStyle* strong =
                    (marks & MdBold) ? &textViewStyle.strong : nullptr;
                El* w = Word(r->custom.text, font, color, marks, weight, href,
                             highlight, hasHighlight, strong)
                            ->TextLeft();
                SrcMark(w, r->marks, r->href, TextScript::None, r->linkTitle);
                if (objFg) {
                    w->Fg(objColor);
                }
                // An inline plugin node is selected as a unit, and maps to
                // `MarkdownNode::source_range`.
                if (r->custom.hasSpan)
                    SrcAtom(w, r->custom.span, len(r->custom.text));
                reportPiece(w, leafAt, leafAt + 3, true);
                row->Child(w);
            }
            leafAt += 3;
            continue;
        }
        if (len(r->imgSrc) > 0) {
            appendPending();
            El* image = SrcImage(
                InlineImageElement(this, r, font, color, inFlow, weight), r);
            El* item = image;
            if (hasImages) {
                // Every wrapped line has the body-font strut, even if an
                // image is the only item that fits on that line.
                item = Div(a)->FlexRow()->MaxWFrac(1.f);
                // A width in percent is of the text wrap. The row is that
                // wrap; the group takes the share, and the picture fills it.
                if (r->imgWFrac > 0) {
                    item->WFrac(r->imgWFrac);
                    image->W(kFill);
                }
                item->lifecycle = ArenaNew<ElLifecycle>(a);
                item->lifecycle->inlineImageGroup = true;
                switch (r->imgAlign) {
                    case VerticalAlign::Top:
                        item->MinH(bodyLineHeight)->SelfStart();
                        image->SelfStart();
                        break;
                    case VerticalAlign::Bottom:
                        rowStyle->imageBodyLineHeight = bodyLineHeight;
                        item->MinH(bodyLineHeight)->SelfEnd();
                        image->SelfEnd();
                        break;
                    default: {
                        item->style.align = FlexAlign::Baseline;
                        image->style.hasAlignSelf = true;
                        image->style.alignSelf = FlexAlign::Baseline;
                        if (!image->lifecycle)
                            image->lifecycle = ArenaNew<ElLifecycle>(a);
                        auto& baseline = *image->lifecycle;
                        if (r->imgAlign == VerticalAlign::Middle) {
                            baseline.layoutBaselineFraction = 0.5f;
                            baseline.layoutBaselineOffset =
                                bodyBaseline - bodyLineHeight * 0.5f;
                        } else if (r->imgAlign == VerticalAlign::TextTop) {
                            baseline.layoutBaselineFraction = 0;
                            baseline.layoutBaselineOffset =
                                std::min(bodyAscent, bodyBaseline);
                        } else {
                            baseline.layoutBaselineFraction = 1;
                        }
                        El* strut = Div(a)->W(0)->H(bodyLineHeight)->Shrink0();
                        strut->lifecycle = ArenaNew<ElLifecycle>(a);
                        strut->lifecycle->layoutBaselineFraction = 0;
                        strut->lifecycle->layoutBaselineOffset = bodyBaseline;
                        item->Child(strut);
                        break;
                    }
                }
                item->Child(image);
            }
            BindLinkedImage(image, href);
            if (!image->style.textAlign) image->TextLeft();
            reportPiece(image, leafAt, leafAt + 3, true);
            row->Child(item);
            leafAt += 3;
            continue;
        }
        wordRun = r;
        int hanging = 0;
        // Inline code wraps inside its own box; only prose can hang.
        if (!(marks & MdCode) && pending && len(pending->text) > 0 &&
            pending->text.s[len(pending->text) - 1] != ' ') {
            hanging = HangingPrefix(r->text);
        }
        for (int i = 0; i < len(r->text); i++) {
            char c = r->text.s[i];
            if (c == '\n') {
                flush();
                advances = nullptr;
                appendPending();
                reportEmptyLine(leafAt + i);
                SrcBreak();
                col->Child(row);
                row = newRow();
                continue;
            }
            if (wordLen == 0) {
                wordStart = i;
                wordLeaf = leafAt + i;
                startsAtBreak = atBreak(wordLeaf);
                if (shapeAroundObjects && !advances && CanShareObjectProse(r)) {
                    advanceStart = wordLeaf;
                    advances =
                        ObjectProseAdvances(a, r, i, flowSource, advanceStart,
                                            weight, textViewStyle.strong);
                }
                if (marks == 0 && r->script == TextScript::None && !pending &&
                    !row->first) {
                    const char* start = r->text.s + i;
                    const char* breakAt = (const char*)memchr(
                        start, '\n', (size_t)(len(r->text) - i));
                    bool nextIsBreak = r->next && len(r->next->text) > 0 &&
                                       r->next->text.s[0] == '\n';
                    if (breakAt || !r->next || nextIsBreak) {
                        // Shape a plain hard-line segment as one run. Word
                        // boxes lose the kerning across their boundaries.
                        wordLen =
                            breakAt ? (int)(breakAt - start) : len(r->text) - i;
                        memcpy(word, start, (size_t)wordLen);
                        i += wordLen - 1;
                        flush(false, true);
                        continue;
                    }
                }
            }
            word[wordLen++] = c;
            if (i + 1 == hanging) {
                flush(true);
            } else if (i >= hanging && !(marks & MdCode) &&
                       (c == ' ' ||
                        (shapeAroundObjects && atBreak(leafAt + i + 1)))) {
                // A mixed flow uses the wrapper's Unicode opportunities
                // even when its prose has no ASCII spaces.
                flush();
            }
        }
        leafAt += len(r->text);
    }
    flush();
    appendPending();
    // A reveal past the last word: that word's line.
    if (hasReveal && revealOut && lastWord) {
        RevealMark(lastWord, lastWordLo, revealOffset);
    }
    reportEmptyLine(leafAt);
    col->Child(row);
    if (flowLinks) {
        if (!col->lifecycle) col->lifecycle = ArenaNew<ElLifecycle>(a);
        col->lifecycle->afterLayout = &PlaceFlowTextLinks;
        col->lifecycle->user = flowLinks;
    }
    return col->ReportLineSpan(FontLen(cx, font * LineMult()));
}

static int RunsLen(MdNode* n) {
    int total = 0;
    for (MdRun* r = n->runFirst; r; r = r->next) {
        total += len(r->text);
    }
    return total;
}

// The text of one cell, its runs joined.
static Str TableCellText(Arena* a, MdNode* c) {
    StrBuilder out(a);
    for (MdRun* r = c->runFirst; r; r = r->next) out.Append(r->text);
    return StrTrim(out.TakeStr());
}

// One cell as Markdown. A pipe or a newline would end the cell or the row.
static Str TableCellMarkdown(Arena* a, MdNode* c) {
    StrBuilder raw(a);
    MdAppendRuns(a, c, raw);
    Str source = StrTrim(raw.TakeStr());
    StrBuilder out(a);
    for (int i = 0; i < len(source); i++) {
        char ch = source.s[i];
        if (ch == '|') out.AppendChar('\\');
        out.AppendChar(ch == '\n' ? ' ' : ch);
    }
    return out.TakeStr();
}

// `Table::to_markdown`: the table as GFM, outer pipes and all, with the
// delimiter row carrying each column's alignment. BlockNode::to_markdown used
// to join cells straight out of the paragraph writer — which trails a blank
// line — and emit no outer pipes, so a single-column table did not round-trip;
// this is the fixed shape.
static Str TableToMarkdown(Arena* a, MdNode* n, int cols,
                           const uint8_t* align) {
    StrBuilder out(a);
    int r = 0;
    for (MdNode* row = n->first; row; row = row->next, r++) {
        out.Append(StrL("|"));
        MdNode* cell = row->first;
        for (int c = 0; c < cols; c++) {
            out.Append(StrL(" "));
            if (cell) {
                out.Append(TableCellMarkdown(a, cell));
                cell = cell->next;
            }
            out.Append(StrL(" |"));
        }
        out.Append(StrL("\n"));
        if (r != 0) {
            continue;
        }
        // The delimiter row, right under the header.
        out.Append(StrL("|"));
        for (int c = 0; c < cols; c++) {
            switch (align[c]) {
                case MdAlignLeft:
                    out.Append(StrL(" :--- |"));
                    break;
                case MdAlignCenter:
                    out.Append(StrL(" :---: |"));
                    break;
                case MdAlignRight:
                    out.Append(StrL(" ---: |"));
                    break;
                default:
                    out.Append(StrL(" --- |"));
                    break;
            }
        }
        out.Append(StrL("\n"));
    }
    return out.TakeStr();
}

static void TableDimensions(MdNode* table, int* rowsOut, int* colsOut) {
    int rows = 0;
    int cols = 0;
    for (MdNode* r = table ? table->first : nullptr; r; r = r->next) {
        rows++;
        int rowCols = 0;
        for (MdNode* c = r->first; c; c = c->next) {
            rowCols++;
        }
        if (rowCols > cols) {
            cols = rowCols;
        }
    }
    if (rowsOut) {
        *rowsOut = rows;
    }
    if (colsOut) {
        *colsOut = cols;
    }
}

static int TableCellCount(int rows, int cols) {
    if (rows <= 0 || cols <= 0 || rows > 0x7fffffff / cols) {
        return 0;
    }
    return rows * cols;
}

// A GFM column copies one alignment onto every cell. An HTML cell's own
// align is not the column's, so a column whose cells disagree has none.
static void TableSharedColumnAligns(MdNode* n, int nCols, uint8_t* colAlign) {
    const uint8_t kUnset = 0xfe;
    const uint8_t kMixed = 0xff;
    for (int i = 0; i < nCols; i++) {
        colAlign[i] = kUnset;
    }
    for (MdNode* r = n->first; r; r = r->next) {
        int ix = 0;
        for (MdNode* c = r->first; c && ix < nCols; c = c->next, ix++) {
            if (colAlign[ix] == kUnset) {
                colAlign[ix] = c->align;
            } else if (colAlign[ix] != kMixed && colAlign[ix] != c->align) {
                colAlign[ix] = kMixed;
            }
        }
    }
    for (int i = 0; i < nCols; i++) {
        if (colAlign[i] == kUnset || colAlign[i] == kMixed) {
            colAlign[i] = MdAlignDefault;
        }
    }
}

Str MdTableToMarkdown(Arena* a, MdNode* table) {
    if (!table) {
        return {};
    }
    int rows = 0;
    int cols = 0;
    TableDimensions(table, &rows, &cols);
    if (rows <= 0 || cols <= 0) {
        return {};
    }
    uint8_t* align = TextArenaArray<uint8_t>(a, cols);
    if (!align) {
        return {};
    }
    TableSharedColumnAligns(table, cols, align);
    return TableToMarkdown(a, table, cols, align);
}

// The actions row a caller hangs under a table, from the table it is under.
El* TextView::TableActionsRow(MdNode* n, int nCols, const uint8_t* colAlign) {
    if (!tableActions || nCols <= 0) {
        return nullptr;
    }
    int rows = 0;
    TableDimensions(n, &rows, nullptr);
    int cellCount = TableCellCount(rows, nCols);
    if (cellCount <= 0) {
        return nullptr;
    }
    Str* cells = TextArenaArray<Str>(a, cellCount);
    if (!cells) {
        return nullptr;
    }
    int ri = 0;
    for (MdNode* r = n->first; r; r = r->next, ri++) {
        int ix = 0;
        for (MdNode* c = r->first; c && ix < nCols; c = c->next, ix++) {
            cells[ri * nCols + ix] = TableCellText(a, c);
        }
    }
    TableData data;
    data.cols = nCols;
    data.header = cells;
    // Everything under the header row, which is what `rows` is upstream.
    data.rows = rows > 1 ? cells + nCols : nullptr;
    data.rowCount = rows > 1 ? rows - 1 : 0;
    data.markdown = TableToMarkdown(a, n, nCols, colAlign);
    return tableActions(cx, tableActionsData, &data);
}

// The offset one scrolling code block is at. Rust keeps a ScrollHandle in
// keyed state under `block_element_id("codeblock-scroll", span, ix)`; the key
// here is the view and which code block in it this is, as a table's is.
struct MdCodeScroll {
    float x = 0;
    float y = 0;
};

static void OnMdCodeScroll(MdCodeScroll* st, Ctx* cx, const ScrollEvent* ev) {
    st->x = ev->offsetX;
    st->y = ev->offsetY;
    Notify(cx);
}

// The widest line of a nowrap code block, so the row is as wide as that
// line and the block can scroll sideways to it.
static float CodeLineWidth(Ctx* cx, Str code, float font) {
    float widest = 0;
    if (!cx || !cx->win) {
        return 0;
    }
    int start = 0;
    for (int i = 0; i <= len(code); i++) {
        if (i < len(code) && code.s[i] != '\n') {
            continue;
        }
        Str line = Str(code.s + start, i - start);
        if (len(line) > 0 && line.s[len(line) - 1] == '\r') {
            line.len--;
        }
        if (len(line) > 0) {
            float w =
                MeasureText(&cx->win->paint, line, font, 0, false, kFontMono).w;
            if (w > widest) {
                widest = w;
            }
        }
        start = i + 1;
    }
    return widest;
}

El* TextView::CodeBlock(MdNode* n) {
    // node.rs takes the corner radius off the Base theme's own tokens; the
    // colours are the style's.
    float radius = base_theme::Theme::Global(cx->app).tokens.radius.md;
    // code_block.selected_source wraps the selected code in a fence carrying
    // the block's language, so it round-trips as Markdown rather than pasting
    // as bare text. The opening fence ends its own line, so the prefix the
    // block sits under has to start the first code line again.
    // Rust sizes the fence to the selected code; this one is sized to the
    // whole block, which fences any part of it.
    Str fence = CodeFence(a, n);
    SrcOpen(SrcCat(a, fence, n->lang, StrL("\n"), srcLinePre),
            SrcCat(a, StrL("\n"), srcLinePre, fence));
    // px_4 on the sides, 14 below, and 28 above when the language label
    // sits in that corner. A 1 px border, line height 1.6.
    bool showLang = len(n->lang) > 0 && !codeActions;
    El* box = Div(a)
                  ->FlexCol()
                  ->W(kFill)
                  ->PadX(16)
                  ->PadT(showLang ? 28.f : 14.f)
                  ->PadB(14)
                  ->Border(1, textViewStyle.border)
                  ->Radius(radius)
                  ->Bg(textViewStyle.codeBackground);
    if (textViewStyle.codeBlockFields) {
        box->Refine(textViewStyle.codeBlock, textViewStyle.codeBlockFields);
    }
    // The runs are verbatim text with embedded newlines. They go into one
    // TextEl rather than one per line: the text engine then lays every line
    // out against the same metrics, so a line that needs a font fallback (box
    // drawing, CJK) cannot set its own leading and make the block ragged.
    // Nothing wraps, so a long line clips the way a <pre> does.
    int nBytes = RunsLen(n);
    while (!n->hasEditorKey && nBytes > 0 && n->runLast &&
           len(n->runLast->text) > 0 &&
           n->runLast->text.s[len(n->runLast->text) - 1] == '\n') {
        // Trim trailing empty lines in ordinary previews. An editor leaf's
        // layout must retain their byte offsets and caret positions.
        n->runLast->text.len--;
        nBytes--;
    }
    char* buf = (char*)Alloc(a, nBytes + 1);
    if (!buf) {
        return box;
    }
    int at = 0;
    for (MdRun* r = n->runFirst; r; r = r->next) {
        memcpy(buf + at, r->text.s, (size_t)len(r->text));
        at += len(r->text);
    }
    buf[at] = 0;
    // Syntax highlighting is opt-in: the view's own highlighter, then the one
    // TextViewDefaults installed, then none at all. Base ships no language
    // support, which is what let the renderer come down here.
    CodeBlockHighlighterFn highlighter = codeHighlighter;
    void* highlighterData = codeHighlighterData;
    if (!highlighter && !onInvertedSurface) {
        TextViewDefaults defaults = TextViewDefaults::Global(cx->app);
        highlighter = defaults.codeBlockHighlighter;
        highlighterData = defaults.codeBlockHighlighterData;
    }
    ArenaVec<CodeHighlight> spans{};
    if (highlighter) {
        gpui::CodeBlock block =
            gpui::CodeBlock::FromCode(Str(buf, at), n->lang);
        highlighter(highlighterData, &block, a, &spans);
    }
    // CodeBlock::source_segments: a fenced, indented or math block is one
    // run, and its segments are in the code's own offsets.
    const SourceSegment* segments = nullptr;
    int segmentCount = 0;
    if (n->runFirst && n->runFirst == n->runLast) {
        segments = n->runFirst->segments;
        segmentCount = n->runFirst->segmentCount;
    }
    El* code = nullptr;
    if (len(spans) > 0 && !(n->hasEditorKey && EditorHostOn())) {
        code = CodeLines(Str(buf, at), spans, segments, segmentCount, n);
    } else {
        El* t = TextEl(a, Str(buf, at))
                    ->Font(codeFont)
                    ->Fg(textViewStyle.foreground)
                    ->Mono();
        ArenaVec<TextHighlight> highlights;
        for (const CodeHighlight& span : spans) {
            HighlightStyle style;
            style.hasColor = span.color.a != 0;
            style.color = span.color;
            highlights.Append(a, {span.start, span.end, style});
        }
        if (len(highlights))
            t->Highlights(highlights.Flatten(a), len(highlights));
        if (selectable) {
            t->Selectable()->GlyphSelection();
            SrcMark(t, 0);
        }
        SrcMap(t, segments, segmentCount, 0);
        RangeWashes(t, n, 0, at);
        int reveal = 0;
        if (RevealIn(n, &reveal)) {
            RevealMark(t, 0, reveal);
        }
        t->ReportLineSpan(FontLen(cx, codeFont * 1.6f));
        EditorHostWatch(a, t, n);
        code = t;
    }
    // overflow.x scroll plus whitespace_nowrap: the code is a flex row at
    // least as wide as its longest line, and still fills a short block.
    bool scrollX = textViewStyle.codeBlock.overflowX == Overflow::Scroll;
    bool nowrap = textViewStyle.codeBlock.whiteSpaceSet && !textViewStyle
                                                                .codeBlock.wrap;
    if (scrollX && nowrap && code) {
        box->Child(Div(a)
                       ->FlexRow()
                       ->Shrink(0)
                       ->MinW(CodeLineWidth(cx, Str(buf, at), codeFont))
                       ->Child(code));
    } else if (code) {
        box->Child(code);
    }
    El* actionsBox = nullptr;
    // Measuring leaves the corner reserved without running the callback.
    if (codeActions && !measure) {
        // `div().id("actions").absolute().top_2().right_2().bg(muted)
        // .rounded(radius)`, over the block it belongs to.
        El* actions = codeActions(cx, codeActionsData, Str(buf, at), n->lang);
        if (actions) {
            actionsBox = Div(a)
                             ->Absolute()
                             ->Top(Rems(cx, 0.5f))
                             ->Right(Rems(cx, 0.5f))
                             ->Radius(radius)
                             ->Bg(textViewStyle.codeBackground)
                             ->Child(actions);
        }
    }
    El* langLabel = nullptr;
    if (showLang) {
        float xs = base_theme::Theme::Global(cx->app).tokens.typography.xs.size;
        langLabel = Div(a)->Absolute()->Top(7)->Right(12)->Child(
            TextEl(a, n->lang)->Font(xs)->Fg(textViewStyle.mutedForeground));
    }
    // overflow.y is the vertical flag. overflow.x scrolls sideways. A
    // refinement names no overflow bit, so CodeBlockScroll() is the other
    // way to ask for the vertical one.
    bool scrollY = codeBlockScroll || textViewStyle.codeBlock
                                              .overflowY == Overflow::Scroll;
    if (!scrollX && !scrollY) {
        if (actionsBox) {
            box->Child(actionsBox);
        }
        if (langLabel) {
            box->Child(langLabel);
        }
        return box;
    }
    // Scroll mode. The masks sit on the block, so an ancestor list does not
    // take the same wheel. Actions and the language label are siblings:
    // absolute children count toward the content size, and an actions box
    // inset less than the padding would make every block scroll sideways.
    // Sideways the block uses a horizontal mask rather than overflow-x
    // scroll alone. A plain wheel's vertical lines would otherwise become
    // a sideways nudge. The mask takes horizontal deltas only.
    codeIx++;
    uint32_t name =
        (uint32_t)(cx->self.index + 1) * 1000003u + (uint32_t)codeIx;
    if (cx->path) name = KeyedKey(name, cx->path);
    uint32_t key =
        KeyedKey(name, (uint32_t)HashClickId(StrL("codeblock-scroll")));
    // scroll_handle_for: measuring keeps no window state for the block.
    Entity<MdCodeScroll> ent;
    if (!measure) ent = KeyedEntity<MdCodeScroll>(cx, key);
    MdCodeScroll* st = ent.Get(cx->app);
    float atX = st ? st->x : 0;
    float atY = st ? st->y : 0;
    if (scrollY) {
        // Vertical apply clips X. A sideways block turns that back into a
        // scroll offset afterwards, and the horizontal mask keeps a plain
        // wheel from becoming that offset.
        Scrollbar::Apply(cx, box, StrL("scroll"), atY, 0,
                         ListenTo(ent, &OnMdCodeScroll), ScrollAxis::Vertical)
            ->ScrollId((int)key);
        ScrollableMask::Apply(box, Axis::Vertical);
    }
    if (scrollX) {
        box->ScrollX(atX);
        if (!scrollY) {
            box->Id(StrL("scroll"))
                ->ScrollFromPath()
                ->ScrollId((int)key)
                ->OnScroll(ListenTo(ent, &OnMdCodeScroll));
        }
        ScrollableMask::Apply(box, Axis::Horizontal);
    }
    El* frame = Div(a)->W(kFill)->MinW(0)->Child(box);
    if (actionsBox) {
        frame->Child(actionsBox);
    }
    if (langLabel) {
        frame->Child(langLabel);
    }
    return frame;
}

// The highlighted form: one row per line, one element per run of a color.
// This is where the single-TextEl argument above gives way — a line has to
// be several elements to be several colors — so the rows carry the line box
// themselves and every element in them is the same mono face at the same
// size, which keeps the lines from setting their own leading.
El* TextView::CodeLines(Str code, const ArenaVec<CodeHighlight>& spans,
                        const SourceSegment* segments, int segmentCount,
                        const MdNode* leaf) {
    const int count = len(spans);
    El* col = Div(a)->FlexCol()->W(kFill);
    float lineH = FontLen(cx, codeFont * 1.6f);
    El* row = Div(a)->FlexRow()->H(lineH);
    // The run being gathered: adjacent tokens of one color are one element,
    // which keeps a line of code down to a handful.
    char* piece = (char*)Alloc(a, len(code) + 1);
    if (!piece) {
        return col->ReportLineSpan(lineH);
    }
    int len = 0;
    // Where the piece being gathered starts in `code`, for its source map.
    int pieceStart = 0;
    int revealOffset = 0;
    bool hasReveal = RevealIn(leaf, &revealOffset);
    El* lastPiece = nullptr;
    int lastPieceLo = 0;
    Rgba color = textViewStyle.foreground;
    auto flush = [&]() {
        if (len <= 0) {
            return;
        }
        El* t = TextEl(a, StrDup(a, Str(piece, len)))
                    ->Font(codeFont)
                    ->Fg(color)
                    ->Mono();
        if (selectable) {
            t->Selectable()->GlyphSelection();
            SrcMark(t, 0);
        }
        SrcMap(t, segments, segmentCount, pieceStart);
        // A carriage return is dropped from the piece, which shifts what
        // follows it on its line by a byte; code with CRLF endings is the
        // only kind that has one.
        RangeWashes(t, leaf, pieceStart, pieceStart + len);
        if (hasReveal && revealOut && pieceStart + len > revealOffset) {
            RevealMark(t, pieceStart, revealOffset);
        }
        lastPiece = t;
        lastPieceLo = pieceStart;
        row->Child(t);
        len = 0;
    };

    // The highlighter answers byte ranges; everything a range does not cover
    // keeps the body colour. A range that runs past the end of the code, or
    // backwards, is dropped rather than clamped — `highlighted_styles`
    // filters `range.start <= range.end && range.end <= code_len`.
    int at = 0;
    int next = 0;
    while (at < code.len) {
        while (next < count &&
               (spans[next].end <= at || spans[next].start > spans[next].end ||
                spans[next].end > code.len)) {
            next++;
        }
        int stop = code.len;
        Rgba c = textViewStyle.foreground;
        if (next < count) {
            if (spans[next].start > at) {
                stop = spans[next].start;
            } else {
                stop = spans[next].end;
                c = spans[next].color;
            }
        }
        for (int i = at; i < stop; i++) {
            char ch = code.s[i];
            if (ch == '\n') {
                flush();
                SrcBreak();
                col->Child(row);
                row = Div(a)->FlexRow()->H(lineH);
                continue;
            }
            if (ch == '\r') {
                continue;
            }
            if (c.a != color.a || c.r != color.r || c.g != color.g ||
                c.b != color.b) {
                flush();
                color = c;
            }
            if (len == 0) {
                pieceStart = i;
            }
            piece[len++] = ch;
        }
        if (stop <= at) {
            // An empty or already-consumed range would stall the walk.
            next++;
            continue;
        }
        at = stop;
    }
    flush();
    if (hasReveal && revealOut && lastPiece) {
        RevealMark(lastPiece, lastPieceLo, revealOffset);
    }
    col->Child(row);
    return col->ReportLineSpan(lineH);
}

void TableRowCornerRadii(const Style& table, uint32_t fields, bool first,
                         bool last, float* tl, float* tr, float* br,
                         float* bl) {
    *tl = *tr = *br = *bl = 0;
    if (!first && !last) {
        return;
    }
    float srcTl = 0;
    float srcTr = 0;
    float srcBr = 0;
    float srcBl = 0;
    if (table.hasCorners) {
        srcTl = table.corners.tl;
        srcTr = table.corners.tr;
        srcBr = table.corners.br;
        srcBl = table.corners.bl;
    } else if (fields & StyleFieldRadius) {
        srcTl = srcTr = srcBr = srcBl = table.radius;
    } else {
        return;
    }
    // The frame's 1px border sits between the frame and the rows.
    auto inset = [](float radius) { return radius > 1.f ? radius - 1.f : 0.f; };
    if (first) {
        *tl = inset(srcTl);
        *tr = inset(srcTr);
    }
    if (last) {
        *br = inset(srcBr);
        *bl = inset(srcBl);
    }
}

static void RoundTableRow(El* row, const TextViewStyle& style, bool first,
                          bool last) {
    float tl = 0;
    float tr = 0;
    float br = 0;
    float bl = 0;
    TableRowCornerRadii(style.table, style.tableFields, first, last, &tl, &tr,
                        &br, &bl);
    if (tl == 0 && tr == 0 && br == 0 && bl == 0) {
        return;
    }
    row->Corners(tl, tr, br, bl);
}

// node.rs TableColumn. max is the content width, min the floor, and the
// divider is the border the slack after the cell draws.
struct TableCol {
    float maxW = 0;
    float minW = 0;
    float divider = 0;
};

static const float kTableCellPad = 24.f;
static const float kTableCellMin = 48.f;
static const float kTableCellBorder = 1.f;
static const float kTableCellGrow = 1000000.f;
static const float kTableSlackGrow = 1.f;
static const float kTableWrapLines = 2.f;
static const float kTableWrapMin = 160.f;
static const float kTableWrapMax = 480.f;

static float DeviceCeil(const Ctx* cx, float width) {
    float scale = 1.f;
    if (cx && cx->win && cx->win->paint.dpi > 0) {
        scale = cx->win->paint.dpi / 96.f;
    }
    float px = width * scale;
    float whole = (float)(int)px;
    if (whole < px) {
        whole += 1.f;
    }
    return whole / scale;
}

static void CellFont(const TextView* tv, bool head, float* size, int* weight) {
    float font = tv->baseFont * (14.f / 15.f);
    int w = 0;
    const TextViewStyle& st = tv->textViewStyle;
    const gpui::Style* styles[3] = {&st.table, nullptr, &st.tableCell};
    uint32_t fields[3] = {st.tableFields, 0, st.tableCellFields};
    if (head) {
        styles[1] = &st.tableHead;
        fields[1] = st.tableHeadFields;
    }
    for (int i = 0; i < 3; i++) {
        if (!styles[i]) {
            continue;
        }
        const gpui::Style& s = *styles[i];
        if ((fields[i] & StyleFieldFontSize) && s.fontSize > 0) {
            font = s.fontSize;
        }
        if (s.fontWeight) {
            w = s.fontWeight;
        } else if (s.fontBold) {
            w = (int)FontWeight::Bold;
        } else if (s.fontSemibold) {
            w = (int)FontWeight::Semibold;
        } else if (s.fontMedium) {
            w = (int)FontWeight::Medium;
        }
    }
    // A blockquote's face and weight are the window text style while its
    // children render. The table keeps its own size. MeasureText wants the
    // packed weight word, not GPUI's 100-700 enum.
    if (tv->quoteOn && w == 0 && (tv->quoteFields & StyleFieldFontWeight)) {
        w = StyleFontWeightBits(tv->quoteStyle, 0);
    }
    if (tv->quoteOn && (tv->quoteFields & StyleFieldFontMono) &&
        tv->quoteStyle.fontMono) {
        w |= kFontMono;
    }
    if (tv->quoteOn && (tv->quoteFields & StyleFieldFontFamily) &&
        tv->quoteStyle.fontFamily) {
        w |= FontFamilyBits(tv->quoteStyle.fontFamily);
    }
    *size = font;
    *weight = w;
}

static float CellPadX(const TextViewStyle& st) {
    if (st.tableCellFields & StyleFieldPad) {
        return st.tableCell.pad.left + st.tableCell.pad.right;
    }
    return kTableCellPad;
}

// The widest line of a cell. Text uses the row's font and images use the
// same dimensions as the inline renderer.
static float CellContentWidth(TextView* tv, MdNode* cell, bool head) {
    if (!cell) {
        return 0;
    }
    float size = 0;
    int weight = 0;
    CellFont(tv, head, &size, &weight);
    PaintCtx* paint = tv->cx && tv->cx->win ? &tv->cx->win->paint : nullptr;
    float line = 0;
    float widest = 0;
    bool inFlow = InlineImageFlow(cell);
    for (MdRun* run = cell->runFirst; run; run = run->next) {
        if (len(run->imgSrc) > 0) {
            if (run->imgW > 0) {
                line += run->imgW;
            } else {
                El* image = InlineImageElement(tv, run, size, Rgba{}, inFlow);
                line += MeasureEl(paint, image, size).w;
            }
            continue;
        }
        Str text = run->text;
        int i = 0;
        int n = len(text);
        while (i <= n) {
            int start = i;
            while (i < n && text.s[i] != '\n') {
                i++;
            }
            if (i > start) {
                Str seg(text.s + start, i - start);
                float scale = run->script == TextScript::None ? 1.f : 0.75f;
                if (run->marks & MdCode) {
                    El* sample = ApplyWeight(
                        TextEl(tv->a, seg), (run->marks & MdBold) ? 3 : weight);
                    if (run->marks & MdItalic) sample->Italic();
                    ApplyInlineCodeStyle(tv->cx, sample, tv->textViewStyle,
                                         size);
                    sample->Font(sample->style.fontSize * scale);
                    if (paint) {
                        line += MeasureEl(paint, sample, size).w;
                    } else {
                        line +=
                            (float)len(seg) * sample->style.fontSize * 0.5f +
                            sample->style.pad.HorizontalAxisSum() +
                            sample->style.borderL + sample->style.borderR;
                    }
                } else {
                    float measuredSize = size * scale;
                    line += paint ? MeasureText(paint, seg, measuredSize, 0,
                                                false, weight)
                                        .w
                                  : (float)len(seg) * measuredSize * 0.5f;
                }
            }
            if (i >= n) {
                break;
            }
            if (line > widest) {
                widest = line;
            }
            line = 0;
            i++;
        }
    }
    if (line > widest) {
        widest = line;
    }
    return widest;
}

static void MeasureTableColumns(TextView* tv, MdNode* n, int nCols, bool scroll,
                                TableCol* cols, uint8_t* colAlign) {
    for (int i = 0; i < nCols; i++) {
        cols[i] = {};
    }
    TableSharedColumnAligns(n, nCols, colAlign);
    for (MdNode* r = n->first; r; r = r->next) {
        int ix = 0;
        for (MdNode* c = r->first; c && ix < nCols; c = c->next, ix++) {
            float content = CellContentWidth(tv, c, r->head);
            float border = ix + 1 < nCols ? kTableCellBorder : 0;
            float w = content + kTableCellPad + border;
            if (w < kTableCellMin) {
                w = kTableCellMin;
            }
            if (w > cols[ix].maxW) {
                cols[ix].maxW = w;
                cols[ix].divider = border;
            }
        }
    }
    float padDelta = CellPadX(tv->textViewStyle) - kTableCellPad;
    bool nowrap = tv->textViewStyle.tableCell.whiteSpaceSet &&
                  !tv->textViewStyle.tableCell.wrap;
    float wrapFloor = tv->tableColW > 0 ? tv->tableColW : Rems(tv->cx, 4.f);
    for (int i = 0; i < nCols; i++) {
        float w = cols[i].maxW + padDelta;
        float border = i + 1 < nCols ? kTableCellBorder : 0;
        if (w < border) {
            w = border;
        }
        cols[i].divider = border;
        float floor = w;
        if (scroll && nowrap) {
            floor = w;
        } else if (scroll) {
            floor = w / kTableWrapLines;
            floor = ClampF(floor, kTableWrapMin, kTableWrapMax);
            if (floor > w) {
                floor = w;
            }
        } else if (w < wrapFloor) {
            floor = w;
        } else {
            floor = wrapFloor;
        }
        float maxW = DeviceCeil(tv->cx, w - border);
        float minW = DeviceCeil(tv->cx, floor - border);
        if (minW > maxW) {
            minW = maxW;
        }
        cols[i].maxW = maxW;
        cols[i].minW = minW;
    }
    // The widest floor is the common width the big columns shrink to. A
    // column already at or under that width keeps its text on one line:
    // equal flex-grow would otherwise spend the leftover on the wide
    // columns and wrap the narrow one. A scrolling table then grows its
    // track and scrolls instead of squeezing that text.
    float ceiling = 0;
    for (int i = 0; i < nCols; i++) {
        if (cols[i].minW > ceiling) {
            ceiling = cols[i].minW;
        }
    }
    for (int i = 0; i < nCols; i++) {
        if (cols[i].maxW <= ceiling) {
            cols[i].minW = cols[i].maxW;
        }
    }
}

static El* TableSlack(TextView* tv, Arena* a, float grow, bool border) {
    El* slack = Div(a)->Basis(0)->Grow(grow)->Shrink0();
    if (border) {
        slack->BorderR(1, tv->textViewStyle.border);
    }
    if (tv->textViewStyle.tableCell.hasBg) {
        slack->Bg(tv->textViewStyle.tableCell.bg.color);
    }
    return slack;
}

// render_table_rows: each column is a cell that grows up to its content
// width, plus slack that takes only the spare after every cell has frozen.
// Narrow columns therefore keep their text on one line while the widest
// ones share what is left and wrap.
void TextView::AppendTableCells(El* row, MdNode* r, const float* maxW,
                                const float* minW, int nCols,
                                const uint8_t* colAlign) {
    TextView* tv = this;
    Arena* arena = this->a;
    float total = 0;
    for (int i = 0; i < nCols; i++) {
        total += maxW[i];
    }
    if (total < 1.f) {
        total = 1.f;
    }
    MdNode* c = r->first;
    for (int col = 0; col < nCols; col++) {
        bool last = col + 1 == nCols;
        uint8_t align = MdAlignDefault;
        if (c) {
            align = c->align;
        }
        if (align == MdAlignDefault) {
            align = colAlign[col];
        }
        float share = kTableSlackGrow * maxW[col] / total;
        float lead = 0;
        float trail = share;
        if (align == MdAlignCenter) {
            lead = share * 0.5f;
            trail = share * 0.5f;
        } else if (align == MdAlignRight) {
            lead = share;
            trail = 0;
        }
        if (lead > 0) {
            row->Child(TableSlack(tv, arena, lead, false));
        }
        El* cell = Div(arena)
                       ->Basis(0)
                       ->Grow(kTableCellGrow)
                       ->MinW(minW[col])
                       ->MaxW(maxW[col])
                       ->ClipX()
                       ->FlexCol()
                       ->JustifyCenter()
                       ->PadX(12)
                       ->PadY(7);
        cell->selTableCell = true;
        // Align the content box, not its text. A right-aligned or centered
        // cell is selected where it is drawn. The lead and trail slack
        // outside the cell still share spare width the columns do not use.
        // An inline flow places its own lines, and its box must keep the
        // cell's width, which an image's width in percent is taken from.
        bool flow = ShouldRenderInlineFlow(c);
        if (!flow && align == MdAlignCenter) {
            cell->ItemsCenter();
        } else if (!flow && align == MdAlignRight) {
            cell->ItemsEnd();
        }
        if (tv->textViewStyle.tableCellFields) {
            cell->Refine(tv->textViewStyle.tableCell, tv->textViewStyle
                                                          .tableCellFields);
        }
        if (c) {
            tv->SrcCell(r, c, nCols, colAlign);
            cell->Child(tv->Inline(c, tv->baseFont * (14.f / 15.f),
                                   r->head ? kInheritFg : tv->BlockFg(), 0,
                                   align));
            c = c->next;
        }
        row->Child(cell);
        if (trail > 0 || !last) {
            row->Child(TableSlack(tv, arena, trail, !last));
        }
    }
}

// node.rs render_scroll_table, which is what `style.table` opts a table into
// with overflow-x: scroll. The columns are as wide as the widest text in
// them — measured, not counted, since a character count is a poor guess on a
// proportional font — and they grow to fill a frame wider than the content.
// A narrower frame squeezes them, their text wrapping, until each is down to
// its floor; below that the table keeps the floors and scrolls, so nothing
// it holds is ever out of reach.
// The offset one scrolling table is at. Rust keeps a ScrollHandle in keyed
// state under the table's own span; the key here is the view and which table
// in it this is, which is the same thing said with what this tree has.
struct MdTableScroll {
    float x = 0;
};

static void OnMdTableScroll(MdTableScroll* st, Ctx* cx, const ScrollEvent* ev) {
    st->x = ev->offsetX;
    Notify(cx);
}

bool TextView::MeasureTable(MdNode* n, bool scroll, TableColumns* out) {
    // The frame's border_1 on both sides. Column floors live on the cells.
    const float kTableBorder = 2.f;

    // node.rs paints the frame from the Base theme's surface and the style's
    // border; the radius arrives through `style.table()`, which is what the
    // themed façade fills in.
    out->surface = textViewStyle.hasTableBackground
                       ? textViewStyle.tableBackground
                       : base_theme::Theme::Global(cx->app)
                             .tokens.colors.surface;
    int rows = 0;
    int nCols = 0;
    TableDimensions(n, &rows, &nCols);
    if (rows <= 0 || nCols <= 0) {
        return false;
    }
    TableCol* cols = TextArenaArray<TableCol>(a, nCols);
    uint8_t* colAlign = TextArenaArray<uint8_t>(a, nCols);
    if (!cols || !colAlign) {
        return false;
    }
    MeasureTableColumns(this, n, nCols, scroll, cols, colAlign);
    float* maxW = TextArenaArray<float>(a, nCols);
    float* minW = TextArenaArray<float>(a, nCols);
    if (!maxW || !minW) {
        return false;
    }
    float minTotal = kTableBorder;
    for (int i = 0; i < nCols; i++) {
        maxW[i] = cols[i].maxW;
        minW[i] = cols[i].minW;
        minTotal += cols[i].minW + cols[i].divider;
    }
    out->nCols = nCols;
    out->colAlign = colAlign;
    out->maxW = maxW;
    out->minW = minW;
    out->minTotal = minTotal;
    return true;
}

El* TextView::TableRow(MdNode* r, int rowIx, const TableColumns& t) {
    El* row = Div(a)->FlexRow()->W(kFill);
    if (r->next) {
        row->BorderB(1, textViewStyle.border);
    }
    if (r->head) {
        row->Bg(textViewStyle.codeBackground)->Fg(textViewStyle.foreground);
        if (textViewStyle.tableHeadFields) {
            row->Refine(textViewStyle.tableHead, textViewStyle.tableHeadFields);
        }
    }
    // Each row is its own hit target, so a hover highlight follows the
    // pointer. The header keeps its own fill.
    row->PathClick(ElementIdNamed(a, StrL("row"), (uint64_t)rowIx));
    if (textViewStyle.hasTableRowHover && rowIx > 0) {
        row->HoverBg(textViewStyle.tableRowHover);
    }
    // A scrolled track can still meet the viewport with a square edge.
    // The mask that clips it is rectangular.
    RoundTableRow(row, textViewStyle, rowIx == 0, r->next == nullptr);
    AppendTableCells(row, r, t.maxW, t.minW, t.nCols, t.colAlign);
    return row;
}

El* TextView::TableWithActions(El* table, MdNode* n, const TableColumns& t) {
    El* actions = TableActionsRow(n, t.nCols, t.colAlign);
    if (!actions) {
        return table;
    }
    // A small gap, so the buttons' hover backgrounds stay clear of the
    // table's border. Where they sit along the row is the caller's business.
    // mt_1 on the actions row.
    return Div(a)
        ->FlexCol()
        ->W(kFill)
        ->Gap(Rems(cx, 0.25f))
        ->Child(table)
        ->Child(actions);
}

El* TextView::ScrollTable(MdNode* n) {
    TableColumns t;
    if (!MeasureTable(n, true, &t)) {
        return Div(a);
    }

    // Row track sized to max(viewport, column floors). The frame stays on
    // the viewport below, so a radius does not travel with the rows.
    El* track = Div(a)->FlexCol()->W(kFill)->MinW(t.minTotal);
    int rowIx = 0;
    for (MdNode* r = n->first; r; r = r->next, rowIx++) {
        track->Child(TableRow(r, rowIx, t));
    }
    // The viewport owns the visible frame, including any caller-provided
    // radius. The border stays here so the rounded frame does not move
    // while the wider row track scrolls under it. The offset is the
    // table's own, so two tables in a document scroll apart.
    // Which table in this view it is — the parse is rebuilt every frame, so
    // the node's address is not a name that lasts, and its position in the
    // document is.
    tableIx++;
    uint32_t name =
        (uint32_t)(cx->self.index + 1) * 1000003u + (uint32_t)tableIx;
    if (cx->path) name = KeyedKey(name, cx->path);
    uint32_t key = KeyedKey(name, (uint32_t)HashClickId(StrL("md-table")));
    Entity<MdTableScroll> ent;
    if (!measure) ent = KeyedEntity<MdTableScroll>(cx, key);
    MdTableScroll* st = ent.Get(cx->app);
    El* scroller = Div(a)
                       ->W(kFill)
                       ->ClipX()
                       ->ScrollX(st ? st->x : 0)
                       ->Bg(t.surface)
                       ->Border(1, textViewStyle.border);
    if (textViewStyle.tableFields) {
        scroller->Refine(textViewStyle.table, textViewStyle.tableFields);
    }
    // Scopes the row ids to this table, as the wrap-mode frame's id does.
    // The scroll mask does not name a viewport that already has a scroll id.
    scroller->ScrollId((int)key)
        ->OnScroll(ListenTo(ent, &OnMdTableScroll))
        ->PathClick(ElementIdNamed(a, StrL("table"), (uint64_t)tableIx))
        ->Child(track);
    // horizontal_scroll_area: the viewport clips and the mask over it takes
    // the wheel, so the gesture locks to the axis it started on and a
    // vertical-dominant trackpad swipe belongs to the enclosing TextView
    // rather than to this table. #2881 had replaced it with a plain
    // overflow-x scroller and lost that; #2890 put it back.
    scroller = HorizontalScrollArea(cx, StrL("md-table"), scroller);
    return TableWithActions(scroller, n, t);
}

// node.rs render_table, the non-scrolling half. Columns are measured, not
// counted. Narrow ones keep their content width; only the widest shrink,
// down to a rems(4) floor (TableColumnWidth when the caller set one). A
// table whose floors do not fit is clipped rather than scrolled.
//
// Column alignment is the delimiter row's (`|:--:|`) or, for an HTML table,
// the cell's align attribute. A body cell with none of its own takes the
// header cell's, which is how a markdown table says it once.
El* TextView::Table(MdNode* n) {
    TableColumns t;
    if (!MeasureTable(n, false, &t)) {
        return Div(a);
    }
    tableIx++;
    // Scopes the row ids to this table, so two tables never share hover.
    El* table =
        Div(a)
            ->FlexCol()
            ->W(kFill)
            ->ClipX()
            ->Bg(t.surface)
            ->Border(1, textViewStyle.border)
            ->PathClick(ElementIdNamed(a, StrL("table"), (uint64_t)tableIx));
    if (textViewStyle.tableFields) {
        table->Refine(textViewStyle.table, textViewStyle.tableFields);
    }
    int rowIx = 0;
    for (MdNode* r = n->first; r; r = r->next, rowIx++) {
        table->Child(TableRow(r, rowIx, t));
    }
    return TableWithActions(table, n, t);
}

Rgba TextView::BlockFg() const {
    // Unset is not `theme.foreground`: node.rs names no colour on a paragraph
    // or a heading, so the run takes whatever the container above the view
    // pushed — an alert's variant colour, a blockquote's grey. A transparent
    // colour is what says "inherit" to Word and Inline below.
    return blockFgSet ? blockFg : kInheritFg;
}

// render_list_item_row: a task list item draws a checkbox where the bullet or
// the number would go — `rems(0.875)` square, square-cornered, the style's own
// foreground as its border, filled with a tick when the item is ticked. The
// box is centred in a cell as tall as the line rather than nudged down by a
// fixed `rems(0.4)`, which is what keeps it on the first line at any text
// size, and `mr_1p5` sits in front of it.
static El* TaskBox(const Ctx* cx, Arena* a, const TextViewStyle& style,
                   float lineHeight, bool on) {
    // rems(0.9375), 4 px radius, a 1.5 px muted border. Checked fills with
    // the link colour.
    El* box = Div(a)
                  ->Flex()
                  ->W(Rems(cx, 0.9375f))
                  ->H(Rems(cx, 0.9375f))
                  ->Shrink0()
                  ->ItemsCenter()
                  ->JustifyCenter()
                  ->Radius(4)
                  ->Border(1.5f, on ? style.link
                                 : (style.listStyleFields & StyleFieldColor)
                                     ? style.listStyle.color
                                     : style.mutedForeground);
    if (on) {
        Rgba tick = style.isDark ? RgbaHex(0x000000) : RgbaHex(0xffffff);
        box->Bg(style.link)
            ->Child(IconEl(a, IconName::Check, Rems(cx, 0.75f))->Fg(tick));
    }
    // mr_2, as padding on the cell that holds the box.
    return Div(a)
        ->Shrink0()
        ->H(lineHeight)
        ->Flex()
        ->ItemsCenter()
        ->PadR(Rems(cx, 0.5f))
        ->Child(box);
}

El* TextView::Item(MdNode* n, Str marker, int depth) {
    // Include the body in intrinsic width measurement, while still letting
    // it shrink and wrap in a constrained row. flex_1()'s zero basis can
    // drop a short list out of a fitted bubble.
    El* content = Div(a)->FlexCol()->FlexAuto()->MinW(0)->ClipX();
    float indent = baseFont * 1.4f;
    // A right-to-left list hangs its markers on the right (listBidi).
    bool rtl = listBidi == 2;
    El* continuation = Div(a)->FlexCol()->MinW(0)->ClipX();
    if (rtl)
        continuation->PadR(indent);
    else
        continuation->PadL(indent);
    // list_selected_source: the item's first line carries the Markdown
    // marker, and every line under it is indented by the marker's width so
    // continuations and nested lists line up with the item's text. A task
    // item's `[x] ` rides on the first line with the marker and is not part
    // of that indent, which is Rust indenting by `marker.len()` alone.
    Str savedPre = srcLinePre;
    Str md = srcItemMarker;
    Str pad = len(srcItemPad) > 0 ? srcItemPad : md;
    srcItemMarker = Str{};
    srcItemPad = Str{};
    srcMarker = SrcCat(a, len(srcMarker) > 0 ? srcMarker : srcLinePre, md);
    srcLinePre = SrcCat(a, srcLinePre, SrcIndent(a, pad));
    // An item's blocks are below; runs sit on the item itself only when
    // something built the tree by hand, since mdast gives even a tight list
    // item a paragraph of its own.
    if (n->runFirst) {
        SrcOpen({}, {});
        content->Child(Inline(n, baseFont, BlockFg(), 0));
    }
    // Everything under a task item is rendered with `todo: checked.is_some()`,
    // which is what takes the bullets off a plain list nested inside one.
    bool savedTodo = inTodo;
    inTodo = n->hasCheck;
    uint8_t savedPrev = flowPrev;
    flowPrev = 0;
    Blocks(content, n, depth, true, continuation);
    flowPrev = savedPrev;
    inTodo = savedTodo;
    // An item with nothing selectable in it never spent its marker.
    srcMarker = Str{};
    srcLinePre = savedPre;
    if (n->checked) {
        content->Fg(textViewStyle.mutedForeground);
    }
    El* row = Div(a)->ItemsStart();
    if (rtl)
        row->FlexRowReverse();
    else
        row->FlexRow();
    if (n->hasCheck) {
        El* box = TaskBox(cx, a, textViewStyle,
                          FontLen(cx, baseFont * LineMult()), n->checked);
        // render_list_item_row: a checkbox is clickable only when the view
        // has a handler and both spans were recorded. The cursor stays the
        // default arrow. The handler ends the selection and stops the
        // click, then reports the flipped state. The source is not edited.
        TextViewState* managed = state.Get(cx);
        if (box && managed && onTaskToggle.IsValid() && n->markerStart >= 0 &&
            n->itemStart >= 0) {
            TaskToggleEvent ev;
            ev.checked = !n->checked;
            ev.itemStart = n->itemStart;
            ev.itemEnd = n->itemEnd;
            ev.markerStart = n->markerStart;
            ev.markerEnd = n->markerEnd;
            int ix = len(managed->taskToggles);
            VecAppend(managed->taskToggles, ev);
            box->PathClick(ElementIdNamed(a, StrL("task-toggle"),
                                          (uint64_t)n->itemStart))
                ->OnClick(ListenTo(state, &TextViewState::OnTaskClick, ix))
                ->StopClick();
        }
        row->Child(box);
    } else if (len(marker) > 0) {
        // The marker hangs in a 1.4em column, right-aligned, muted, with
        // the trailing space trimmed off the drawn text.
        Str shown = marker;
        if (len(shown) > 0 && shown.s[len(shown) - 1] == ' ') {
            shown.len--;
        }
        Rgba markerFg = textViewStyle.mutedForeground;
        float markerFont = baseFont;
        const gpui::Style& markerStyle = textViewStyle.listStyle;
        uint32_t markerFields = textViewStyle.listStyleFields;
        if (markerFields & StyleFieldColor) {
            markerFg = markerStyle.color;
        }
        if ((markerFields & StyleFieldFontSize) && markerStyle.fontSize > 0) {
            markerFont = markerStyle.fontSize;
        }
        // text_right is on the column, before the refinement, so a list
        // style can replace the alignment. The label inherits it.
        El* column = Div(a)->FlexCol()->MinW(indent)->Shrink0();
        if (rtl)
            column->PadL(indent * 0.3f)->TextLeft();
        else
            column->PadR(indent * 0.3f)->TextRight();
        column->Child(TextEl(a, shown)->Font(markerFont)->Fg(markerFg));
        if (markerFields) {
            column->Refine(markerStyle, markerFields);
        }
        row->Child(column);
    }
    row->Child(content);
    if (!continuation->first) return row;
    El* item = Div(a)->FlexCol()->MinW(0);
    if (content->first) item->Child(row);
    return item->Child(continuation);
}

// stream_fade.rs is_cjk.
static bool StreamIsCjk(uint32_t c) {
    return (c >= 0x3040 && c <= 0x30ff)       // Hiragana, Katakana
           || (c >= 0x3400 && c <= 0x4dbf)    // CJK Extension A
           || (c >= 0x4e00 && c <= 0x9fff)    // CJK Unified Ideographs
           || (c >= 0xac00 && c <= 0xd7af)    // Hangul syllables
           || (c >= 0xf900 && c <= 0xfaff)    // CJK Compatibility
           || (c >= 0x20000 && c <= 0x2fa1f); // Extensions B and later
}

void StreamFadeUnits(Str text, int start, int end, Vec<Span>* out) {
    end = std::min(end, len(text));
    int unitStart = start;
    bool unitHasGlyph = false;
    bool hasPrevious = false;
    uint32_t previous = 0;
    for (int at = 0; at < end;) {
        uint32_t c = 0;
        int step = Utf8At(text, at, &c);
        if (step <= 0) {
            step = 1;
        }
        if (at >= start) {
            bool space = IsUnicodeWhitespace(c);
            bool startsUnit = unitHasGlyph && !space &&
                              (StreamIsCjk(c) ||
                               (hasPrevious && (IsUnicodeWhitespace(previous) ||
                                                StreamIsCjk(previous))));
            if (startsUnit && at > unitStart) {
                VecAppend(*out, Span{unitStart, at});
                unitStart = at;
                unitHasGlyph = false;
            }
            unitHasGlyph |= !space;
        }
        previous = c;
        hasPrevious = true;
        at += step;
    }
    if (unitStart < end) {
        VecAppend(*out, Span{unitStart, end});
    }
}

static int StreamCommonPrefix(Str a, Str b) {
    int n = std::min(len(a), len(b));
    int at = 0;
    while (at < n && a.s[at] == b.s[at]) at++;
    // UTF-8 continuation bytes cannot begin the newly fading range.
    while (at > 0 && at < len(b) && ((uint8_t)b.s[at] & 0xc0) == 0x80) at--;
    return at;
}

// ─── range highlights ─────────────────────────────────────────────────────
//
// range_highlight.rs: application-supplied highlights over the text a
// TextViewState renders. Ranges address the rendered text, the string plain
// copy produces: an application searches RenderedText() and hands the
// ranges it found back. Each range is split into the text leaves it covers (a
// paragraph, a heading, a code block, a table cell), which paint it as a
// wash behind their glyphs, so a highlight never changes layout. Text outside
// every leaf (the separators between blocks and cells, custom blocks, HTML
// blocks, inline objects) is left unpainted.

Str RangeHighlightError::Display(Arena* a) const {
    switch (kind) {
        case RangeHighlightErrorKind::Unsupported:
            return StrL("HTML views do not support range highlights");
        case RangeHighlightErrorKind::InvalidRange:
            return StrDup(
                a, fmt("highlight %d is not a range of the text", index));
        case RangeHighlightErrorKind::None:
            break;
    }
    return {};
}

// LeafSpan: where one leaf's text sits in the rendered text.
struct RenderedLeafSpan {
    Span range = {};
    TextLeafKey key = {};
    // Inline objects in the leaf's text, in leaf offsets, as
    // RenderedIndex::objects[objFirst..objFirst + objCount]. They paint as
    // objects rather than as text, so no highlight paints them.
    int objFirst = 0;
    int objCount = 0;
    // row_source_end, for a table cell: where the source of the row holding
    // it ends, or -1 when the parser recorded none. Computed here once so
    // remap needs only the index, not the parse it came from.
    int rowSourceEnd = -1;
};

// A custom block drawn inside a block surface. It has no row of its own, so
// a reveal of its rendered text is a line at `sourceStart` (range_highlight.rs
// surface_customs / TextLeafKey::block).
struct SurfaceCustomSpan {
    int renderedStart = 0;
    int renderedEnd = 0;
    int sourceStart = 0;
};

struct RenderedIndex {
    Str text = {};
    // The source the parse read, which remap compares with the next one.
    Str source = {};
    // In document order, so by their position in `text`.
    Vec<RenderedLeafSpan> leaves;
    Vec<Span> objects;
    Vec<SurfaceCustomSpan> surfaceCustoms;
    // Where the text of each top-level block sits, in document order.
    Vec<Span> blocks;
    Vec<Span> blockSources;
    // Where the pieces of `text` came from in the source, with the rendered
    // half in offsets of `text`, in the order of `text`. Text the parser
    // recorded no source position for is in none.
    Vec<SourceSegment> sourceMap;

    ~RenderedIndex() {
        StrFree(text);
        StrFree(source);
    }
};

// paragraph_source_end: where the source of a paragraph's text ends, or -1.
static int MdParagraphSourceEnd(const MdNode* n) {
    int end = -1;
    for (const MdRun* r = n->runFirst; r; r = r->next) {
        for (int i = 0; i < r->segmentCount; i++) {
            end = std::max(end, r->segments[i].sourceEnd);
        }
        if (r->hasCustom && r->custom.hasSpan) {
            end = std::max(end, r->custom.span.end);
        }
    }
    return end;
}

// IndexBuilder: builds the rendered text the way BlockNode::text does,
// recording each leaf, and where its text came from in the source, as it
// goes.
struct RenderedIndexBuilder {
    StrBuilder text;
    RenderedIndex* index = nullptr;

    // Records `segments` of `piece`, which is about to be pushed at `offset`.
    //
    // A segment that is empty or does not address `piece` maps nothing and is
    // left out, so a bad one cannot map a range to text it did not render.
    void PushSourceSegments(int offset, Str piece,
                            const SourceSegment* segments, int count) {
        for (int i = 0; i < count; i++) {
            SourceSegment s = segments[i];
            if (s.renderedStart >= s.renderedEnd ||
                s.sourceStart >= s.sourceEnd || s.renderedStart < 0 ||
                s.renderedEnd > len(piece) ||
                !Utf8IsCharBoundary(piece, s.renderedStart) ||
                !Utf8IsCharBoundary(piece, s.renderedEnd)) {
                continue;
            }
            s.renderedStart += offset;
            s.renderedEnd += offset;
            VecAppend(index->sourceMap, s);
        }
    }

    // Records that all of `piece`, an object about to be pushed at `offset`,
    // was rendered from the node's source range, which maps only as a whole.
    void PushObjectSource(int offset, Str piece, const MarkdownNode& node) {
        if (!node.hasSpan) {
            return;
        }
        SourceSegment whole;
        whole.renderedEnd = len(piece);
        whole.sourceStart = node.span.start;
        whole.sourceEnd = node.span.end;
        whole.linear = false;
        PushSourceSegments(offset, piece, &whole, 1);
    }

    void PushLeaf(const MdNode* n, bool withObjects, int rowSourceEnd) {
        int start = len(text);
        int objFirst = len(index->objects);
        for (const MdRun* r = n->runFirst; r; r = r->next) {
            if (len(r->imgSrc) > 0) {
                // InlineNode::image: an image run's text is its alt, which
                // is no part of the rendered text.
                continue;
            }
            if (withObjects && r->hasCustom) {
                int at = len(text) - start;
                VecAppend(index->objects, Span{at, at + len(r->text)});
                PushObjectSource(len(text), r->text, r->custom);
            } else {
                PushSourceSegments(len(text), r->text, r->segments,
                                   r->segmentCount);
            }
            text.Append(r->text);
        }
        if (n->leafStart >= 0 && len(text) > start) {
            RenderedLeafSpan leaf;
            leaf.range = Span{start, len(text)};
            leaf.key = TextLeafKey{n->leafStart, n->leafOrdinal};
            leaf.objFirst = objFirst;
            leaf.objCount = len(index->objects) - objFirst;
            leaf.rowSourceEnd = rowSourceEnd;
            VecAppend(index->leaves, leaf);
        } else {
            index->objects.len = objFirst;
        }
    }

    void PushTable(const MdNode* table) {
        for (const MdNode* row = table->first; row; row = row->next) {
            if (!row->first) {
                continue;
            }
            int rowEnd = -1;
            for (const MdNode* c = row->first; c; c = c->next) {
                rowEnd = std::max(rowEnd, MdParagraphSourceEnd(c));
            }
            for (const MdNode* c = row->first; c; c = c->next) {
                if (c != row->first) {
                    text.AppendChar(' ');
                }
                PushLeaf(c, true, rowEnd);
            }
            text.AppendChar('\n');
        }
    }

    void PushBlock(const MdNode* n, bool inSurface) {
        int start = len(text);
        switch (n->kind) {
            case MdKind::Doc:
            case MdKind::Quote:
            case MdKind::Html:
            case MdKind::Group:
                for (const MdNode* c = n->first; c; c = c->next) {
                    PushBlock(c, inSurface);
                }
                break;
            case MdKind::Surface:
                // Plain text is the children's, with no extra line of the
                // container's (node.rs Surface arm). The marker is not text.
                for (const MdNode* c = n->first; c; c = c->next) {
                    PushBlock(c, true);
                }
                return;
            case MdKind::List:
            case MdKind::Item:
                for (const MdNode* c = n->first; c; c = c->next) {
                    PushBlock(c, inSurface);
                }
                return;
            case MdKind::Paragraph:
            case MdKind::Heading:
                PushLeaf(n, true, -1);
                break;
            case MdKind::Code:
                PushLeaf(n, false, -1);
                break;
            case MdKind::Table:
                PushTable(n);
                break;
            case MdKind::Custom:
                if (inSurface && n->custom.hasSpan) {
                    SurfaceCustomSpan custom;
                    custom.renderedStart = len(text);
                    custom.renderedEnd = len(text) + len(n->custom.text);
                    custom.sourceStart = n->custom.span.start;
                    VecAppend(index->surfaceCustoms, custom);
                }
                PushObjectSource(len(text), n->custom.text, n->custom);
                text.Append(n->custom.text);
                break;
            case MdKind::Row:
            case MdKind::Cell:
            case MdKind::Rule:
            case MdKind::Definition:
                break;
        }
        if (len(text) > start) {
            text.AppendChar('\n');
        }
    }
};

RenderedIndex* RenderedIndexNew(const MdNode* doc, Str source) {
    RenderedIndex* index = new RenderedIndex();
    RenderedIndexBuilder builder;
    builder.index = index;
    for (const MdNode* c = doc ? doc->first : nullptr; c; c = c->next) {
        int start = len(builder.text);
        builder.PushBlock(c, false);
        VecAppend(index->blocks, Span{start, len(builder.text)});
        VecAppend(index->blockSources, Span{c->blockStart, c->blockEnd});
    }
    index->text = builder.text.TakeStr();
    index->source = StrDup(source);
    return index;
}

void RenderedIndexFree(RenderedIndex* index) {
    delete index;
}

Str RenderedIndexText(const RenderedIndex* index) {
    return index ? index->text : Str{};
}

Str RenderedIndexSource(const RenderedIndex* index) {
    return index ? index->source : Str{};
}

Str TextViewState::SelectionBlockText(int index,
                                      gpui::SelectionFormat selection) const {
    const RenderedIndex* document = renderedIndex;
    if (!document || index < 0 || index >= len(document->blocks)) return {};
    Span bounds = document->blocks[index];
    Str value = document->text;
    if (selection == gpui::SelectionFormat::Source &&
        format == TextViewFormat::Markdown) {
        if (index >= len(document->blockSources)) return {};
        bounds = document->blockSources[index];
        value = document->source;
    }
    if (!value.s || bounds.start < 0 || bounds.end < bounds.start ||
        bounds.end > len(value))
        return {};
    return Str(value.s + bounds.start, bounds.end - bounds.start);
}

int RenderedIndexLeafCount(const RenderedIndex* index) {
    return index ? len(index->leaves) : 0;
}

Span RenderedIndexLeafRange(const RenderedIndex* index, int ix) {
    return index->leaves[ix].range;
}

const SourceSegment* RenderedIndexSourceMap(const RenderedIndex* index,
                                            int* count) {
    *count = index ? len(index->sourceMap) : 0;
    return index ? index->sourceMap.els : nullptr;
}

// RenderedText::range_for_source and RenderedIndex::range_for_source: the
// smallest range of the text holding every character whose source overlaps
// `source`.
bool RenderedIndexRangeForSource(const RenderedIndex* index, Span source,
                                 Span* out) {
    if (!index || source.start < 0 || source.start >= source.end ||
        source.end > len(index->source) ||
        !Utf8IsCharBoundary(index->source, source.start) ||
        !Utf8IsCharBoundary(index->source, source.end)) {
        return false;
    }
    Str text = index->text;
    bool found = false;
    Span range = {};
    for (int i = 0; i < len(index->sourceMap); i++) {
        const SourceSegment& s = index->sourceMap[i];
        if (!(s.sourceStart < source.end && s.sourceEnd > source.start)) {
            continue;
        }
        Span piece = {s.renderedStart, s.renderedEnd};
        if (s.linear) {
            int start = std::max(s.sourceStart, source.start) - s.sourceStart;
            int end = std::min(s.sourceEnd, source.end) - s.sourceStart;
            // floor_char_boundary / ceil_char_boundary.
            piece.start = std::min(s.renderedStart + start, len(text));
            while (piece.start > 0 && !Utf8IsCharBoundary(text, piece.start)) {
                piece.start--;
            }
            piece.end = std::min(s.renderedStart + end, len(text));
            while (piece.end < len(text) &&
                   !Utf8IsCharBoundary(text, piece.end)) {
                piece.end++;
            }
        }
        if (!found) {
            range = piece;
            found = true;
        } else {
            range.start = std::min(range.start, piece.start);
            range.end = std::max(range.end, piece.end);
        }
    }
    if (found) {
        *out = range;
    }
    return found;
}

// One resolved piece of a highlight: a leaf and the range of it painted.
struct RangePiece {
    TextLeafKey key = {};
    RangeBackground paint = {};
};

// RenderedIndex::resolve: the leaf ranges `range` paints over, which are
// none when it covers no leaf text, or false when it is not a range of the
// text.
static bool RenderedIndexResolve(const RenderedIndex* index, Span range,
                                 RangeBackground paint,
                                 Vec<RangePiece>& pieces) {
    Str text = RenderedIndexText(index);
    if (range.start < 0 || range.start > range.end || range.end > len(text) ||
        !Utf8IsCharBoundary(text, range.start) ||
        !Utf8IsCharBoundary(text, range.end)) {
        return false;
    }
    if (!index) {
        return true;
    }
    int n = len(index->leaves);
    // partition_point(|leaf| leaf.range.end <= range.start)
    int lo = 0;
    int hi = n;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (index->leaves[mid].range.end <= range.start) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    for (int i = lo; i < n; i++) {
        const RenderedLeafSpan& leaf = index->leaves[i];
        if (leaf.range.start >= range.end) {
            break;
        }
        int end = std::min(range.end, leaf.range.end) - leaf.range.start;
        int cursor = std::max(range.start, leaf.range.start) - leaf.range.start;
        for (int j = 0; j < leaf.objCount; j++) {
            Span object = index->objects[leaf.objFirst + j];
            if (object.start >= end) {
                break;
            }
            if (object.end <= cursor) {
                continue;
            }
            if (object.start > cursor) {
                paint.range = Span{cursor, object.start};
                VecAppend(pieces, RangePiece{leaf.key, paint});
            }
            cursor = object.end;
        }
        if (cursor < end) {
            paint.range = Span{cursor, end};
            VecAppend(pieces, RangePiece{leaf.key, paint});
        }
    }
    return true;
}

// Stable, so each leaf keeps the application's order. A search hands its
// matches over in document order, which this sorts in one pass.
static void SortPieces(Vec<RangePiece>& pieces) {
    for (int i = 1; i < len(pieces); i++) {
        RangePiece piece = pieces[i];
        int j = i - 1;
        while (j >= 0 && piece.key < pieces[j].key) {
            pieces[j + 1] = pieces[j];
            j--;
        }
        pieces[j + 1] = piece;
    }
}

// Groups the pieces into a frame; null when there are none.
static RangeHighlightFrame* FrameFromPieces(Vec<RangePiece>& pieces) {
    SortPieces(pieces);
    if (len(pieces) == 0) {
        return nullptr;
    }
    RangeHighlightFrame* frame = new RangeHighlightFrame();
    for (const RangePiece& piece : pieces) {
        int nLeaves = len(frame->leaves);
        if (nLeaves == 0 || !(frame->leaves[nLeaves - 1].key == piece.key)) {
            RangeHighlightFrame::Leaf leaf;
            leaf.key = piece.key;
            leaf.first = len(frame->backgrounds);
            VecAppend(frame->leaves, leaf);
            nLeaves++;
        }
        frame->leaves[nLeaves - 1].count++;
        VecAppend(frame->backgrounds, piece.paint);
    }
    return frame;
}

RangeHighlightError RangeHighlightFrameNew(const RenderedIndex* index,
                                           const RangeHighlight* highlights,
                                           int count,
                                           RangeHighlightFrame** out) {
    *out = nullptr;
    Vec<RangePiece> pieces;
    for (int i = 0; i < count; i++) {
        const RangeHighlight& highlight = highlights[i];
        RangeBackground paint = {{},
                                 highlight.background,
                                 highlight.foreground,
                                 highlight.hasForeground};
        if (!RenderedIndexResolve(index, highlight.range, paint, pieces)) {
            return RangeHighlightError::InvalidRange(i);
        }
    }
    *out = FrameFromPieces(pieces);
    return RangeHighlightError{};
}

const RangeBackground* RangeHighlightFrame::Backgrounds(TextLeafKey key,
                                                        int* count) const {
    int lo = 0;
    int hi = len(leaves);
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (leaves[mid].key < key) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < len(leaves) && leaves[lo].key == key) {
        *count = leaves[lo].count;
        return backgrounds.els + leaves[lo].first;
    }
    *count = 0;
    return nullptr;
}

void RangeHighlightFrameFree(RangeHighlightFrame* frame) {
    delete frame;
}

static const RenderedLeafSpan* RenderedIndexFind(const RenderedIndex* index,
                                                 TextLeafKey key) {
    int lo = 0;
    int hi = len(index->leaves);
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (index->leaves[mid].key < key) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < len(index->leaves) && index->leaves[lo].key == key) {
        return &index->leaves[lo];
    }
    return nullptr;
}

static Str LeafText(const RenderedIndex* index, const RenderedLeafSpan* leaf) {
    return Str(index->text.s + leaf->range.start, leaf->range.end - leaf->range
                                                                        .start);
}

// range_highlight.rs LeafRemap: where the text leaves of one parse are
// found in the parse after it. A block that starts before the first change of
// the source is found at the same offset, and one after the last change at an
// offset moved by the change in length; a block that starts between them is
// gone. A leaf keeps its text up to where it first differs from before.
//
// With `tail_only`, the new parse appended to the old one and parsed only
// its last block again, from `tailStart`: every block before that was kept
// as it was, so its leaves are kept without comparing them.
struct LeafRemap {
    const RenderedIndex* prev = nullptr;
    const RenderedIndex* next = nullptr;
    int oldLen = 0;
    int newLen = 0;
    int unchangedPrefix = 0;
    int unchangedSuffix = 0;
    int tailStart = -1;

    static LeafRemap New(const RenderedIndex* prev, const RenderedIndex* next,
                         bool tailOnly = false, int tailStart = -1) {
        LeafRemap r;
        r.prev = prev;
        r.next = next;
        Str oldSource = prev->source;
        Str newSource = next->source;
        r.oldLen = len(oldSource);
        r.newLen = len(newSource);
        if (tailOnly) {
            r.tailStart = tailStart >= 0 ? tailStart : r.oldLen;
            r.unchangedPrefix = r.oldLen;
            return r;
        }
        int shorter = std::min(r.oldLen, r.newLen);
        int prefix = 0;
        while (prefix < shorter && oldSource.s[prefix] == newSource.s[prefix]) {
            prefix++;
        }
        // One source extending the other, as when text is appended, has no
        // unchanged suffix.
        r.unchangedPrefix = prefix;
        if (prefix != shorter) {
            // Where the two overlap, as when a deleted block starts like the
            // block after it, the end wins: the blocks after a change keep
            // following their text rather than their offset.
            int suffix = 0;
            while (suffix < shorter && oldSource.s[r.oldLen - 1 - suffix] ==
                                           newSource.s[r.newLen - 1 - suffix]) {
                suffix++;
            }
            r.unchangedPrefix = std::min(prefix, shorter - suffix);
            r.unchangedSuffix = suffix;
        }
        return r;
    }

    // Where leaf `key` is in the new parse, and how much of its text is
    // unchanged; false when it is gone.
    bool Leaf(TextLeafKey key, TextLeafKey* newKey, int* unchanged) const {
        int start = key.BlockStart();
        if (tailStart >= 0 && start < tailStart) {
            *newKey = key;
            *unchanged = 0x7fffffff;
            return true;
        }
        int moved = -1;
        if (start < unchangedPrefix) {
            moved = start;
        } else if (start >= oldLen - unchangedSuffix) {
            moved = start + newLen - oldLen;
        }
        if (moved < 0) {
            return false;
        }
        const RenderedLeafSpan* oldLeaf = RenderedIndexFind(prev, key);
        if (!oldLeaf) {
            return false;
        }
        // A table's cells are only known by their place in it, so after a
        // change inside the table a cell is the same one only when the source
        // of its whole row ends before that change.
        if (key.CellIx() >= 0 && start < unchangedPrefix &&
            (oldLeaf->rowSourceEnd < 0 ||
             oldLeaf->rowSourceEnd > unchangedPrefix)) {
            return false;
        }
        *newKey = key.MovedTo(moved);
        const RenderedLeafSpan* newLeaf = RenderedIndexFind(next, *newKey);
        if (!newLeaf) {
            return false;
        }
        *unchanged = StreamCommonPrefix(LeafText(prev, oldLeaf),
                                        LeafText(next, newLeaf));
        return true;
    }
};

// RangeHighlightFrame::remap: the highlights that still describe `next`,
// each following its leaf as far as the leaf's text is unchanged, dropped
// with a leaf that is gone.
RangeHighlightFrame* RangeHighlightFrameRemap(const RangeHighlightFrame* frame,
                                              const RenderedIndex* prev,
                                              const RenderedIndex* next,
                                              bool tailOnly, int tailStart) {
    if (!frame || !prev || !next) {
        return nullptr;
    }
    LeafRemap remap = LeafRemap::New(prev, next, tailOnly, tailStart);
    Vec<RangePiece> pieces;
    for (const RangeHighlightFrame::Leaf& leaf : frame->leaves) {
        TextLeafKey newKey = {};
        int common = 0;
        if (!remap.Leaf(leaf.key, &newKey, &common)) {
            continue;
        }
        for (int i = 0; i < leaf.count; i++) {
            RangeBackground bg = frame->backgrounds[leaf.first + i];
            if (bg.range.start < common) {
                bg.range.end = std::min(bg.range.end, common);
                VecAppend(pieces, RangePiece{newKey, bg});
            }
        }
    }
    // Moving keys keeps their order, but stay safe for the binary search.
    return FrameFromPieces(pieces);
}

// LeafSpan::text_offset_near: `offset` in the leaf's text, moved out of an
// inline object onto the text after it, or before it at the end of the leaf.
// False when the leaf has no text outside its objects.
static bool LeafTextOffsetNear(const RenderedIndex* index,
                               const RenderedLeafSpan* leaf, int offset,
                               int* out) {
    auto objectAt = [&](int at) -> const Span* {
        for (int i = 0; i < leaf->objCount; i++) {
            const Span& object = index->objects[leaf->objFirst + i];
            if (object.start <= at && at < object.end) {
                return &object;
            }
        }
        return nullptr;
    };
    int after = offset;
    while (const Span* object = objectAt(after)) {
        after = object->end;
    }
    if (after < leaf->range.end - leaf->range.start) {
        *out = after;
        return true;
    }
    int before = offset;
    while (const Span* object = objectAt(before)) {
        if (object->start == 0) {
            return false;
        }
        before = object->start - 1;
    }
    *out = before;
    return true;
}

static int RenderedIndexBlockAt(const RenderedIndex* index, int offset) {
    int count = len(index->blocks);
    if (count == 0) return -1;
    int lo = 0;
    int hi = count;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (index->blocks[mid].end <= offset)
            lo = mid + 1;
        else
            hi = mid;
    }
    return std::min(lo, count - 1);
}

bool RenderedIndexLocate(const RenderedIndex* index, Span range,
                         TextViewReveal* out) {
    Vec<RangePiece> pieces;
    if (!RenderedIndexResolve(index, range, {}, pieces) || !index) {
        return false;
    }
    out->block = false;
    out->blockIx = RenderedIndexBlockAt(index, range.start);
    if (out->blockIx < 0) return false;
    if (len(pieces) > 0) {
        out->key = pieces[0].key;
        out->offset = pieces[0].paint.range.start;
        if (const auto* leaf = RenderedIndexFind(index, out->key))
            out->blockIx = RenderedIndexBlockAt(index, leaf->range.start);
        return true;
    }
    int blockStart = index->blocks[out->blockIx].start;
    int nLeaves = len(index->leaves);
    int ix = 0;
    while (ix < nLeaves && index->leaves[ix].range.end <= range.start) {
        ix++;
    }
    const RenderedLeafSpan* leaf = nullptr;
    int offset = 0;
    if (ix < nLeaves && index->leaves[ix].range.start <= range.start &&
        range.start < index->leaves[ix].range.end) {
        leaf = &index->leaves[ix];
        offset = range.start - leaf->range.start;
    } else if (ix > 0 && index->leaves[ix - 1].range.start >= blockStart) {
        // A position after the text of a leaf, on the separators after it
        // or at the end of the text, is on the line of the last character
        // before it in its block.
        leaf = &index->leaves[ix - 1];
        Str text = LeafText(index, leaf);
        int last = len(text) - 1;
        while (last > 0 && ((uint8_t)text.s[last] & 0xc0) == 0x80) {
            last--;
        }
        offset = std::max(last, 0);
    }
    int nearText = 0;
    if (leaf && LeafTextOffsetNear(index, leaf, offset, &nearText)) {
        out->key = leaf->key;
        out->offset = nearText;
        out->blockIx = RenderedIndexBlockAt(index, leaf->range.start);
        return true;
    }
    // A custom block inside a surface is not a leaf and not its own row.
    // Revealing its text scrolls to the block (RevealTarget::Line).
    for (int i = 0; i < len(index->surfaceCustoms); i++) {
        const SurfaceCustomSpan& custom = index->surfaceCustoms[i];
        if (custom.renderedStart < range.end &&
            custom.renderedEnd > range.start) {
            out->key = TextLeafKey{custom.sourceStart, 0};
            out->offset = 0;
            out->blockIx = RenderedIndexBlockAt(index, custom.renderedStart);
            return true;
        }
    }
    out->block = true;
    return true;
}

RangeHighlightError TextViewState::RevealRange(Span range, App* app,
                                               Window* window) {
    if (format != TextViewFormat::Markdown) {
        return RangeHighlightError::Unsupported();
    }
    Str rendered = RenderedIndexText(renderedIndex);
    if (len(rendered) == 0 && range.start == 0 && range.end == 0) {
        // Nothing to reveal in an empty view.
        reveal.pending = false;
        return RangeHighlightError{};
    }
    TextViewReveal next;
    if (!RenderedIndexLocate(renderedIndex, range, &next)) {
        return RangeHighlightError::InvalidRange(0);
    }
    next.pending = true;
    next.requestedAt = TimeNow();
    reveal = next;
    if (app && self.IsValid()) NotifyEntity(app, self, window);
    return RangeHighlightError{};
}

RangeHighlightError TextViewState::RevealRangeAt(Span range, float at,
                                                 bool always, App* app,
                                                 Window* window) {
    RangeHighlightError err = RevealRange(range, app, window);
    if (err.IsOk() && reveal.pending) {
        reveal.at = at;
        reveal.always = always;
    }
    return err;
}

bool RenderedText::RangeForSource(Span range, Span* out) const {
    return RenderedIndexRangeForSource(index, range, out);
}

gpui::RenderedText TextViewState::RenderedText() const {
    gpui::RenderedText out;
    out.owner = self;
    out.revision = renderedRevision;
    out.text = RenderedIndexText(renderedIndex);
    out.source = RenderedIndexSource(renderedIndex);
    out.index = renderedIndex;
    return out;
}

AccessibilityDocumentText TextViewState::AccessibilityText(Window* window) {
    Str value = RenderedText().text;
    if (!value.s) return {};
    if (accessibilityLineRevision != renderedRevision) {
        VecClear(accessibilityLines);
        int first = 0;
        const int count = len(value);
        for (int i = 0; i < count; i++) {
            if (value.s[i] != '\n') continue;
            VecAppend(accessibilityLines, Str(value.s + first, i - first));
            first = i + 1;
        }
        if (first < count) {
            VecAppend(accessibilityLines, Str(value.s + first, count - first));
        }
        accessibilityLineRevision = renderedRevision;
    }
    const WindowSelection* selected = window ? window->sel : nullptr;
    bool all = selected && selected->selectAllOwner == self;
    return {value, accessibilityLines.els, len(accessibilityLines), all};
}

RangeHighlightError TextViewState::SetRangeHighlights(
    const RangeHighlight* highlights, int count, App* app, Window* window) {
    if (format != TextViewFormat::Markdown) {
        return RangeHighlightError::Unsupported();
    }
    RangeHighlightFrame* frame = nullptr;
    RangeHighlightError error =
        RangeHighlightFrameNew(renderedIndex, highlights, count, &frame);
    if (!error.IsOk()) {
        return error;
    }
    RangeHighlightFrameFree(rangeHighlights);
    rangeHighlights = frame;
    if (app && self.IsValid()) NotifyEntity(app, self, window);
    return error;
}

void TextViewState::ClearRangeHighlights(App* app, Window* window) {
    if (!rangeHighlights) {
        return;
    }
    RangeHighlightFrameFree(rangeHighlights);
    rangeHighlights = nullptr;
    if (app && self.IsValid()) NotifyEntity(app, self, window);
}

// ─── parsing (state.rs increment_update / parse_content) ──────────────────

// MAX_SYNC_FULL_REPLACE_BYTES: a replacement this small parses at once, so
// its first layout has the exact content height.
static const int kMaxSyncFullReplaceBytes = 4 * 1024;

// A fade recorded as a parse lands starts on the first frame that shows it:
// it is stamped with this, plus its stagger, and the frame that samples it
// first puts its own time in its place.
static const double kFadeAtFirstFrame = -1e12;

// ParsedContent: the parse that landed. Its nodes point into `source`, which
// it owns, and live in `arenas` -- more than one after an append, which
// keeps the blocks before its tail in the arenas they were made in.
struct TextViewParse {
    Vec<Arena*> arenas;
    MdNode* doc = nullptr;
    Str source = {};
    bool html = false;
    TextViewFormat format = TextViewFormat::Markdown;
    uint64_t fingerprint = 0;
    // A whole append can still reuse the prefix's measured row geometry.
    uint64_t previousRevision = 0;
    int reusablePrefix = -1;
};

static void TextViewParseFree(TextViewParse* p) {
    if (!p) {
        return;
    }
    for (int i = 0; i < len(p->arenas); i++) {
        ArenaDelete(p->arenas[i]);
    }
    StrFree(p->source);
    delete p;
}

// The last painted frame's runs point into the parse it rendered, and so
// do the window's selection and any copy until the next frame paints. A
// parse that is no longer current is kept a while, the way the parse cache
// kept its last few documents.
static void TextViewParseRetire(TextViewState* s, TextViewParse* p) {
    if (!p) {
        return;
    }
    const int n = dimofi(s->retiredParses);
    TextViewParseFree(s->retiredParses[n - 1]);
    for (int i = n - 1; i > 0; i--) {
        s->retiredParses[i] = s->retiredParses[i - 1];
    }
    s->retiredParses[0] = p;
}

// One parse off the UI thread: the whole text, or for an append the part
// from `from` on, into an arena of its own. `state` is cleared if the state
// goes before it lands.
struct TextViewParseJob {
    TextViewState* state = nullptr;
    Str source = {};
    int from = 0;
    bool append = false;
    bool html = false;
    TextViewFormat format = TextViewFormat::Markdown;
    bool frontmatter = false;
    bool mdx = false;
    uint64_t fingerprint = 0;
    uint64_t revision = 0;
    App* app = nullptr;
    Arena* arena = nullptr;
    MdNode* doc = nullptr;
    Arena* parserArena = nullptr;
    MarkdownExtensions extensions = {};
};

static MarkdownExtensions CopyParserExtensions(Arena* a,
                                               const MarkdownExtensions& src) {
    MarkdownExtensions copy;
    copy.enableFrontmatter = src.enableFrontmatter;
    copy.enableMdx = src.enableMdx;
    copy.disableRawHtml = src.disableRawHtml;
    copy.parserRevision = src.parserRevision;
    for (const auto& parser : src.blockParsers)
        copy.blockParsers.Append(a, parser);
    for (const auto& parser : src.inlineParsers)
        copy.inlineParsers.Append(a, parser);
    // The renderer names are part of parser configuration identity. No
    // renderer is called by parsing, but keep its name outside the frame.
    for (auto renderer : src.blockRenderers) {
        renderer.name = StrDup(a, renderer.name);
        copy.blockRenderers.Append(a, renderer);
    }
    for (auto renderer : src.inlineRenderers) {
        renderer.name = StrDup(a, renderer.name);
        copy.inlineRenderers.Append(a, renderer);
    }
    for (auto surface : src.blockSurfaces) {
        surface.name = StrDup(a, surface.name);
        copy.blockSurfaces.Append(a, surface);
    }
    return copy;
}

// ParsedContent::parses_whole: whether a change can affect blocks before the
// tail. A footnote's references reach the whole source, and so does a link
// definition: `[text][id]` is a link only when parsed with the definition of
// `id`, wherever that is. An independent paragraph can still be parsed on
// its own; see IndependentLinkTail.
static bool ParsesWhole(const MdNode* doc) {
    return doc && (doc->footnotes || doc->definesLink);
}

static bool EndsWithBlankLine(Str s) {
    int n = len(s);
    if (n >= 4 && s.s[n - 4] == '\r' && s.s[n - 3] == '\n' &&
        s.s[n - 2] == '\r' && s.s[n - 1] == '\n') {
        return true;
    }
    return n >= 2 && s.s[n - 2] == '\n' && s.s[n - 1] == '\n';
}

static bool HasRefOrHtml(Str s) {
    for (int i = 0; i < len(s); i++) {
        if (s.s[i] == '[' || s.s[i] == '<') {
            return true;
        }
    }
    return false;
}

// ParsedContent::independent_link_tail. A reference needs an opening
// bracket. When the last paragraph and the appended text have none, earlier
// definitions cannot turn anything there into a reference.
static bool IndependentLinkTail(const MdNode* doc, Str source, Str pending,
                                const MarkdownExtensions* extensions) {
    if (!doc || doc->footnotes || (extensions && extensions->revision != 0)) {
        return false;
    }
    const MdNode* last = doc->last;
    const MdNode* previous = nullptr;
    for (const MdNode* c = doc->first; c && c != last; c = c->next) {
        previous = c;
    }
    if (!last || last->kind != MdKind::Paragraph || !previous ||
        (previous->kind != MdKind::Paragraph &&
         previous->kind != MdKind::Definition) ||
        last->blockStart < 0 || last->blockStart > len(source)) {
        return false;
    }
    // Only restart at a top-level blank line. An HTML div may carry
    // alignment from a previous block into this paragraph.
    Str prefix(source.s, last->blockStart);
    Str tail(source.s + last->blockStart, len(source) - last->blockStart);
    return EndsWithBlankLine(prefix) && !StrContains(prefix, StrL("<")) &&
           !HasRefOrHtml(tail) && !HasRefOrHtml(pending);
}

// parse_content: markdown from `from` on with its spans measured in all of
// `source`, or the HTML from `from` on (HTML blocks carry no spans, so an
// append parses only the new text).
static MdNode* TextViewParseSource(Arena* a, Str source, int& from,
                                   TextViewFormat format,
                                   const MarkdownExtensions* extensions) {
    if (format == TextViewFormat::Html) {
        return HtmlParse(a, Str(source.s + from, len(source) - from));
    }
    MdNode* doc = MdParseWithExtensions(a, source, extensions, from);
    if (from && ParsesWhole(doc)) {
        from = 0;
        doc = MdParseWithExtensions(a, source, extensions);
    }
    return doc;
}

static void TextViewParseDetach(TextViewParseJob* job) {
    if (job) {
        job->state = nullptr;
    }
}

static void TextViewParseWork(TextViewParseJob* job) {
    job->arena = ArenaNewSmall();
    job->doc = TextViewParseSource(job->arena, job->source, job->from,
                                   job->format, &job->extensions);
    ArenaDelete(job->parserArena);
    job->parserArena = nullptr;
}

// What an update parses: the text from where an append parses again, or
// from the start. `append` is false when the text was replaced since the
// committed parse, or an append comes before the background parser took in
// a small replacement (UpdateOptions::merge into a full parse).
static bool TextViewParseAppend(const TextViewState* s, uint64_t fingerprint,
                                int* from) {
    const TextViewParse* p = s->parsed;
    bool html = s->format == TextViewFormat::Html;
    if (!p || p->fingerprint != fingerprint || p->html != html ||
        p->format != s->format ||
        (p->doc && p->doc->needsBlockAlignContext && !ParsesWhole(p->doc)) ||
        s->fullUpdateRevision > s->committedRevision || s->baselinePending ||
        len(s->text) <= len(p->source) || !StrStartsWith(s->text, p->source)) {
        *from = 0;
        return false;
    }
    if (ParsesWhole(p->doc)) {
        Str pending(s->text.s + len(p->source), len(s->text) - len(p->source));
        if (!IndependentLinkTail(p->doc, p->source, pending,
                                 &s->parserExtensions)) {
            *from = 0;
            return true;
        }
    }
    // The last block parses again with the appended text, so a block the
    // new text continues (an unclosed list, a fence) is not split in two.
    const MdNode* last = p->doc ? p->doc->last : nullptr;
    *from = !html && last && last->blockStart >= 0 ? last->blockStart
                                                   : len(p->source);
    return true;
}

static bool SameMdCustom(const MarkdownNode& a, const MarkdownNode& b) {
    return StrEq(a.name, b.name) && StrEq(a.text, b.text) &&
           StrEq(a.markdown, b.markdown) && a.textSet == b.textSet &&
           a.data == b.data && a.hasSpan == b.hasSpan &&
           a.span.start == b.span.start && a.span.end == b.span.end;
}

static bool SameMdRuns(const MdRun* a, const MdRun* b) {
    for (; a && b; a = a->next, b = b->next) {
        if (!StrEq(a->text, b->text) || a->marks != b->marks ||
            a->script != b->script || !StrEq(a->href, b->href) ||
            !StrEq(a->linkTitle, b->linkTitle) ||
            a->hasHighlight != b->hasHighlight ||
            !RgbaEq(a->highlight, b->highlight) ||
            !StrEq(a->imgSrc, b->imgSrc) || !StrEq(a->imgTitle, b->imgTitle) ||
            a->imgW != b->imgW || a->imgH != b->imgH ||
            a->imgWFrac != b->imgWFrac || a->imgHFrac != b->imgHFrac ||
            a->imgAlign != b->imgAlign || a->hasImgSpan != b->hasImgSpan ||
            a->imgSpan.start != b->imgSpan.start ||
            a->imgSpan.end != b->imgSpan.end || a->hasCustom != b->hasCustom ||
            (a->hasCustom && !SameMdCustom(a->custom, b->custom)) ||
            a->segmentCount != b->segmentCount) {
            return false;
        }
        for (int i = 0; i < a->segmentCount; i++) {
            const SourceSegment& x = a->segments[i];
            const SourceSegment& y = b->segments[i];
            if (x.renderedStart != y.renderedStart ||
                x.renderedEnd != y.renderedEnd ||
                x.sourceStart != y.sourceStart || x.sourceEnd != y.sourceEnd ||
                x.linear != y.linear) {
                return false;
            }
        }
    }
    return !a && !b;
}

static bool SameMdBlock(const MdNode* a, const MdNode* b) {
    if (a->kind != b->kind || a->blockStart != b->blockStart ||
        a->blockEnd != b->blockEnd || a->leafStart != b->leafStart ||
        a->leafOrdinal != b->leafOrdinal || a->itemStart != b->itemStart ||
        a->itemEnd != b->itemEnd || a->markerStart != b->markerStart ||
        a->markerEnd != b->markerEnd || a->hasCheck != b->hasCheck ||
        a->checked != b->checked || a->start != b->start ||
        a->level != b->level || a->align != b->align ||
        a->indent != b->indent || a->ordered != b->ordered ||
        a->head != b->head || a->hasEditorKey != b->hasEditorKey ||
        a->editorKey != b->editorKey || !StrEq(a->lang, b->lang) ||
        !StrEq(a->meta, b->meta) || !StrEq(a->raw, b->raw) ||
        !StrEq(a->surfaceName, b->surfaceName) ||
        (a->kind == MdKind::Custom && !SameMdCustom(a->custom, b->custom)) ||
        !SameMdRuns(a->runFirst, b->runFirst)) {
        return false;
    }
    a = a->first;
    b = b->first;
    while (a && b && SameMdBlock(a, b)) {
        a = a->next;
        b = b->next;
    }
    return !a && !b;
}

// The parse of `revision` lands: `doc`, in `arena`, parsed from `source`
// (handed over) from `from` on. An append replaces the committed parse's
// last block, if it parsed it again, and keeps the ones before it.
static void TextViewCommit(TextViewState* s, App* app, Arena* arena,
                           MdNode* doc, Str source, bool append, int from,
                           uint64_t revision, uint64_t fingerprint,
                           double now) {
    TextViewParse* p = s->parsed;
    bool wholeAppend = append && from == 0 && p && p->doc &&
                       (ParsesWhole(p->doc) || ParsesWhole(doc));
    bool tailOnly =
        append && !wholeAppend && s->fullUpdateRevision <= s->committedRevision;
    if (append && !wholeAppend && p && p->doc) {
        // Keep the same layout and selection as a full append when only a
        // blank line was added after the last paragraph.
        bool keepLast = p->doc->last && from < len(p->source) &&
                        p->doc->definesLink && doc && doc->first &&
                        SameMdBlock(p->doc->last, doc->first);
        if (p->doc->last && from < len(p->source) && !keepLast) {
            // The last block was parsed again; drop the old one.
            MdNode* prev = nullptr;
            for (MdNode* c = p->doc->first; c && c != p->doc->last;
                 c = c->next) {
                prev = c;
            }
            if (prev) {
                prev->next = nullptr;
            } else {
                p->doc->first = nullptr;
            }
            p->doc->last = prev;
        }
        for (MdNode* c = doc ? (keepLast ? doc->first->next : doc->first)
                             : nullptr;
             c;) {
            MdNode* next = c->next;
            c->parent = p->doc;
            c->next = nullptr;
            if (p->doc->last) {
                p->doc->last->next = c;
            } else {
                p->doc->first = c;
            }
            p->doc->last = c;
            c = next;
        }
        p->doc->needsBlockAlignContext = doc && doc->needsBlockAlignContext;
        p->reusablePrefix = -1;
        VecAppend(p->arenas, arena);
        // The runs last painted point into the old source: retire it.
        TextViewParse* old = new TextViewParse();
        old->source = p->source;
        TextViewParseRetire(s, old);
        p->source = source;
    } else {
        TextViewParse* next = new TextViewParse();
        VecAppend(next->arenas, arena);
        next->doc = doc;
        next->source = source;
        if (wholeAppend && doc) {
            next->previousRevision = s->committedRevision;
            int prefix = 0;
            const MdNode* old = p->doc->first;
            const MdNode* fresh = doc->first;
            // The final kept row may gain or lose its bottom spacing.
            while (old && fresh && old->next && fresh->next &&
                   SameMdBlock(old, fresh)) {
                ++prefix;
                old = old->next;
                fresh = fresh->next;
            }
            next->reusablePrefix = prefix;
        }
        TextViewParseRetire(s, p);
        s->parsed = next;
        p = next;
    }
    p->html = s->format == TextViewFormat::Html;
    p->format = s->format;
    p->fingerprint = fingerprint;
    s->committedRevision = revision;
    s->ReconcileRangeHighlights(p->doc, p->source, now, tailOnly,
                                tailOnly ? from : -1);
    if (app && s->self.IsValid()) {
        NotifyEntity(app, s->self, nullptr);
    }
}

// The background parser takes in a small replacement that parsed at once
// (BaselineAck): until it has, an append merges into one full parse.
// It names the state directly, as a parse job does, and the state clears that
// when it goes: a queued ack can outlive the state and the App it was in.
struct TextViewBaselineAck {
    TextViewState* state = nullptr;
};

static void TextViewBaselineDetach(TextViewState* s) {
    if (s->baselineAck) {
        s->baselineAck->state = nullptr;
        s->baselineAck = nullptr;
    }
}

static void TextViewBaselineAcked(TextViewBaselineAck* ack) {
    if (TextViewState* s = ack->state) {
        s->baselinePending = false;
        s->baselineAck = nullptr;
    }
    delete ack;
}

Str TextViewState::Source() const {
    return parsed ? parsed->source : Str{};
}

const MdNode* TextViewState::ParsedDocument() const {
    return parsed && parsed->doc ? parsed->doc : nullptr;
}

int TextViewState::ParsedBlockCount() const {
    int n = 0;
    for (const MdNode* c = parsed && parsed->doc ? parsed->doc->first : nullptr;
         c; c = c->next) {
        n++;
    }
    return n;
}

void TextViewState::StartParse(App* app, Window* window,
                               const MarkdownExtensions* extensions, bool now) {
    (void)window;
    bool html = format == TextViewFormat::Html;
    bool plain = format != TextViewFormat::Markdown;
    if (extensions && !plain) {
        Arena* next = ArenaNewSmall();
        parserExtensions = CopyParserExtensions(next, *extensions);
        ArenaDelete(parserArena);
        parserArena = next;
        parserFingerprint = extensions->ParserFingerprint();
        parserFrontmatter = extensions->enableFrontmatter;
        parserMdx = extensions->enableMdx;
        parserPlugins = len(extensions->blockParsers) > 0 ||
                        len(extensions->inlineParsers) > 0;
    }
    uint64_t fingerprint = plain ? 0 : parserFingerprint;
    if (parseFlight) {
        parseQueued = true;
        return;
    }
    if (parsed && committedRevision == updateRevision &&
        parsed->fingerprint == fingerprint && parsed->format == format) {
        return;
    }
    int from = 0;
    bool append = TextViewParseAppend(this, fingerprint, &from);
    // With no main thread for the executor to land a parse on -- no app has
    // started one -- the parse happens here.
    bool sync = (!append && len(text) <= kMaxSyncFullReplaceBytes) ||
                !ExecOnMainThread() || now;
    if (sync) {
        Arena* arena = ArenaNewSmall();
        Str source = StrDup(text);
        MdNode* doc =
            TextViewParseSource(arena, source, from, format, &parserExtensions);
        TextViewCommit(this, app, arena, doc, source, append, from,
                       updateRevision, fingerprint, kFadeAtFirstFrame);
        if (!append && app && self.IsValid()) {
            baselinePending = true;
            // An ack still on its way is for an older baseline: this one
            // is what clears the flag now.
            TextViewBaselineDetach(this);
            auto* ack = new TextViewBaselineAck();
            ack->state = this;
            baselineAck = ack;
            ExecPost(MkFunc0(&TextViewBaselineAcked, ack));
        }
        return;
    }
    auto* job = new TextViewParseJob();
    job->state = this;
    job->app = app;
    job->source = StrDup(text);
    job->from = from;
    job->append = append;
    job->html = html;
    job->format = format;
    job->frontmatter = parserFrontmatter;
    job->mdx = parserMdx;
    job->fingerprint = fingerprint;
    job->revision = updateRevision;
    job->parserArena = ArenaNewSmall();
    job->extensions = CopyParserExtensions(job->parserArena, parserExtensions);
    parseFlight = job;
    if (!ExecSpawn(MkFunc0(&TextViewParseWork, job),
                   MkFunc0(&TextViewState::ParseLanded, job))) {
        // No executor to run it on: the parse happens here instead.
        TextViewParseWork(job);
        ParseLanded(job);
    }
}

static void TextViewParseJobDiscard(TextViewParseJob* job) {
    ArenaDelete(job->parserArena);
    if (job->arena) ArenaDelete(job->arena);
    StrFree(job->source);
    delete job;
}

// commit_parsed_update: commit a result of the background parser. `job` is
// consumed.
//
// A stream that appends faster than a parse completes has always moved past
// the revision the result was parsed from, so only discarding results of an
// older revision would show nothing until the stream stops. A result parsed
// since the text was last replaced is a prefix of the current text and is
// committed; one from before that replacement, or older than what is already
// committed, is discarded.
void TextViewState::CommitParsedUpdate(TextViewParseJob* job) {
    TextViewState* s = job->state;
    bool plain = s->format != TextViewFormat::Markdown;
    if (job->fingerprint != (plain ? 0 : s->parserFingerprint) ||
        job->format != s->format || job->revision < s->fullUpdateRevision ||
        job->revision <= s->committedRevision) {
        TextViewParseJobDiscard(job);
        return;
    }
    bool overtaken = job->revision < s->updateRevision;
    TextViewCommit(s, job->app, job->arena, job->doc, job->source, job->append,
                   job->from, job->revision, job->fingerprint,
                   kFadeAtFirstFrame);
    // This result may cover only part of the queued appends. Keep the
    // uncommitted tail pending, rather than consuming its fade with the
    // earlier chunk (stream_fade.note_extend).
    if (overtaken && s->motion.streamFadeMs > 0 && !s->streamFadePending) {
        s->streamFadePending = true;
        s->streamFadeReplace = false;
    }
    delete job;
}

void TextViewState::ParseLanded(TextViewParseJob* job) {
    TextViewState* s = job->state;
    if (!s) {
        TextViewParseJobDiscard(job);
        return;
    }
    s->parseFlight = nullptr;
    App* app = job->app;
    CommitParsedUpdate(job);
    if (s->parseQueued || s->committedRevision != s->updateRevision) {
        s->parseQueued = false;
        s->StartParse(app, nullptr);
    }
}

TextViewParseJob* TextViewParseNowForTest(TextViewState* s, App* app) {
    bool html = s->format == TextViewFormat::Html;
    bool plain = s->format != TextViewFormat::Markdown;
    uint64_t fingerprint = plain ? 0 : s->parserFingerprint;
    auto* job = new TextViewParseJob();
    job->state = s;
    job->app = app;
    job->source = StrDup(s->text);
    job->append = TextViewParseAppend(s, fingerprint, &job->from);
    job->html = html;
    job->format = s->format;
    job->frontmatter = s->parserFrontmatter;
    job->mdx = s->parserMdx;
    job->fingerprint = fingerprint;
    job->revision = s->updateRevision;
    job->parserArena = ArenaNewSmall();
    job->extensions =
        CopyParserExtensions(job->parserArena, s->parserExtensions);
    TextViewParseWork(job);
    return job;
}

bool TextViewIndependentLinkTailForTest(TextViewState* s, Str pending) {
    if (!s || !s->parsed) {
        return false;
    }
    return IndependentLinkTail(s->parsed->doc, s->parsed->source, pending,
                               &s->parserExtensions);
}

void TextViewState::ReconcileRangeHighlights(const MdNode* doc, Str source,
                                             double now, bool tailOnly,
                                             int tailStart) {
    RenderedIndex* next = RenderedIndexNew(doc, source);
    // The tracker compares rendered text, not source, so `**bo` completing
    // into bold `bold` fades the changed glyphs rather than mapping source
    // bytes.
    RecordStreamFade(renderedIndex, next, now);
    if (rangeHighlights) {
        RangeHighlightFrame* moved = RangeHighlightFrameRemap(
            rangeHighlights, renderedIndex, next, tailOnly, tailStart);
        RangeHighlightFrameFree(rangeHighlights);
        rangeHighlights = moved;
    }
    // PendingReveal::remap: the reveal follows its line as long as the text
    // it starts at is unchanged; a whole-block reveal does not survive.
    if (reveal.pending) {
        TextLeafKey key = {};
        int unchanged = 0;
        if (!reveal.block && renderedIndex &&
            LeafRemap::New(renderedIndex, next, tailOnly, tailStart)
                .Leaf(reveal.key, &key, &unchanged) &&
            reveal.offset < unchanged) {
            reveal.key = key;
            const auto* leaf = RenderedIndexFind(next, key);
            reveal.blockIx = RenderedIndexBlockAt(next, leaf->range.start);
            reveal.attempts = 0;
        } else {
            reveal.pending = false;
        }
    }
    RenderedIndexFree(renderedIndex);
    renderedIndex = next;
    renderedRevision++;
}

void TextViewState::RecordStreamFade(const RenderedIndex* prev,
                                     const RenderedIndex* next, double now) {
    bool pending = streamFadePending;
    bool replace = streamFadeReplace;
    streamFadePending = false;
    streamFadeReplace = false;
    if (motion.streamFadeMs <= 0) {
        VecClear(fadeSegments);
        return;
    }
    if (!pending || !next) {
        return;
    }
    if (replace) {
        VecClear(fadeSegments);
        return;
    }
    Vec<Span> units;
    for (int li = 0; li < len(next->leaves); li++) {
        const RenderedLeafSpan& leaf = next->leaves[li];
        Str leafText = LeafText(next, &leaf);
        int leafLen = len(leafText);
        const RenderedLeafSpan* old =
            prev ? RenderedIndexFind(prev, leaf.key) : nullptr;
        int prefix =
            old ? StreamCommonPrefix(LeafText(prev, old), leafText) : 0;
        // Text past the divergence is repainted, so its earlier fade no
        // longer describes what is on screen.
        for (int i = len(fadeSegments) - 1; i >= 0; i--) {
            StreamFadeSegment& s = fadeSegments[i];
            if (!(s.key == leaf.key)) {
                continue;
            }
            s.range.end = std::min(s.range.end, prefix);
            if (s.range.start >= s.range.end) {
                VecRemoveAt(fadeSegments, i);
            }
        }
        if (prefix >= leafLen) {
            continue;
        }
        if (motion.streamFadeStaggerMs <= 0) {
            VecAppend(fadeSegments,
                      StreamFadeSegment{leaf.key, Span{prefix, leafLen}, now});
            continue;
        }
        VecClear(units);
        StreamFadeUnits(leafText, prefix, leafLen, &units);
        double step = motion.StaggerStepMs(len(units)) / 1000.0;
        if (step <= 0.0) {
            VecAppend(fadeSegments,
                      StreamFadeSegment{leaf.key, Span{prefix, leafLen}, now});
            continue;
        }
        for (int u = 0; u < len(units); u++) {
            VecAppend(fadeSegments,
                      StreamFadeSegment{leaf.key, units[u], now + step * u});
        }
    }
}

int TextViewState::StreamFadeFrame(Arena* a, double now, StreamFadeRange** out,
                                   const App* app) {
    *out = nullptr;
    if (len(fadeSegments) == 0) {
        return 0;
    }
    if (MotionReduced(app) || motion.streamFadeMs <= 0) {
        VecClear(fadeSegments);
        return 0;
    }
    for (int i = 0; i < len(fadeSegments); i++) {
        StreamFadeSegment& s = fadeSegments[i];
        if (s.startedAt < kFadeAtFirstFrame / 2) {
            s.startedAt = now + (s.startedAt - kFadeAtFirstFrame);
        }
    }
    Timing timing = Timing::New(motion.streamFadeMs)
                        .Ease(motion.streamFadeEasing);
    StreamFadeRange* ranges =
        (StreamFadeRange*)Alloc(a, len(fadeSegments) * (int)sizeof(*ranges));
    int n = 0;
    for (int i = 0; i < len(fadeSegments);) {
        const StreamFadeSegment& s = fadeSegments[i];
        // saturating_duration_since: a word whose turn has not come yet is
        // sampled at its start, fully transparent.
        float elapsedMs = (float)std::max(0.0, (now - s.startedAt) * 1000.0);
        TimingSample sample = timing.Sample(elapsedMs);
        if (sample.finished) {
            VecRemoveAt(fadeSegments, i);
            continue;
        }
        if (ranges) {
            float fadeOut = 1.f - sample.directedProgress;
            ranges[n].key = s.key;
            ranges[n].range = s.range;
            ranges[n].fadeOut = std::min(std::max(fadeOut, 0.f), 1.f);
            n++;
        }
        i++;
    }
    *out = ranges;
    return n;
}

static Rgba FadeRgba(Rgba c, float fadeOut) {
    float keep = 1.f - (fadeOut < 0.f ? 0.f : (fadeOut > 1.f ? 1.f : fadeOut));
    c.a = (uint8_t)((float)c.a * keep + 0.5f);
    return c;
}

// Cuts `base`, sorted ranges that do not overlap, where the text colors of
// `paints` start and end, and lets `recolor` set the color of each piece one
// covers. The later paint wins.
template <typename T, typename Recolor>
static ArenaVec<T> LayerRangeForegrounds(Arena* a, const T* base, int count,
                                         int textLen,
                                         const RangeBackground* paints,
                                         int paintCount, int lo,
                                         Recolor recolor) {
    ArenaVec<T> out;
    int next = 0;
    for (int at = 0; at < textLen;) {
        while (next < count && base[next].hi <= at) next++;
        bool covered = next < count && base[next].lo <= at;
        int end =
            covered ? base[next].hi : (next < count ? base[next].lo : textLen);
        const RangeBackground* ink = nullptr;
        for (int i = 0; i < paintCount; i++) {
            if (!paints[i].hasForeground) continue;
            int start = paints[i].range.start - lo;
            int stop = paints[i].range.end - lo;
            if (stop <= at) continue;
            if (start > at) {
                end = std::min(end, start);
                continue;
            }
            end = std::min(end, stop);
            ink = &paints[i];
        }
        end = std::min(end, textLen);
        if (covered || ink) {
            T piece = covered ? base[next] : T{};
            piece.lo = at;
            piece.hi = end;
            if (ink) recolor(piece, ink->foreground);
            out.Append(a, piece);
        }
        at = end;
    }
    return out;
}

// inline.rs range_foreground_highlights: the text colors that range
// highlights set, layered over the highlights as an editor host's
// foregrounds are.
void RecolorRangeText(Arena* a, El* t, Rgba ink, const RangeBackground* paints,
                      int count, int lo) {
    bool any = false;
    for (int i = 0; i < count; i++) {
        any |= paints[i].hasForeground &&
               paints[i].range.start < lo + len(t->text) &&
               paints[i].range.end > lo;
    }
    if (!any) return;
    int textLen = len(t->text);
    if (t->lifecycle && t->lifecycle->highlightCount > 0) {
        auto styles = LayerRangeForegrounds(
            a, t->lifecycle->highlights, t->lifecycle->highlightCount, textLen,
            paints, count, lo, [](TextHighlight& piece, Rgba color) {
                piece.style.color = color;
                piece.style.hasColor = true;
            });
        t->Highlights(styles.Flatten(a), len(styles));
        return;
    }
    auto recolor = [](TextSpan& piece, Rgba color) { piece.color = color; };
    auto spans = LayerRangeForegrounds(a, t->spans, t->nSpans, textLen, paints,
                                       count, lo, recolor);
    t->Spans(spans.Flatten(a), len(spans));
    // A rule without a color of its own follows the text.
    if (t->nUnderlines == 1 && RgbaEq(t->underlines[0].color, ink)) {
        auto rules = LayerRangeForegrounds(a, t->underlines, 1, textLen, paints,
                                           count, lo, recolor);
        t->Underlines(rules.Flatten(a), len(rules));
    }
}

El* TextView::RangeWashes(El* t, const MdNode* leaf, int lo, int hi,
                          bool markOver, bool fadeCodeBox) {
    // fade_highlights: the streamed fade of this leaf's bytes [lo, hi),
    // rebased to lo, over whatever the run paints.
    if (t && nStreamFades > 0 && leaf && leaf->leafStart >= 0 && hi > lo) {
        TextLeafKey key{leaf->leafStart, leaf->leafOrdinal};
        int n = 0;
        for (int i = 0; i < nStreamFades; i++) {
            const StreamFadeRange& f = streamFades[i];
            if (f.key == key && f.range.start < hi && f.range.end > lo) {
                n++;
            }
        }
        TextFade* fades = n ? TextArenaArray<TextFade>(a, n) : nullptr;
        if (fades) {
            int at = 0;
            for (int i = 0; i < nStreamFades; i++) {
                const StreamFadeRange& f = streamFades[i];
                if (f.key == key && f.range.start < hi && f.range.end > lo) {
                    fades[at].lo = std::max(f.range.start, lo) - lo;
                    fades[at].hi = std::min(f.range.end, hi) - lo;
                    fades[at].fadeOut = f.fadeOut;
                    at++;
                }
            }
            t->Fades(fades, at);
        }
    }
    if (fadeCodeBox && t) {
        // fade_highlights fades the code box's background and border by the
        // same amount as the glyphs when the fade covers the span.
        int nFades = 0;
        const TextFade* fades = t->FadesGet(&nFades);
        float fadeOut = 0;
        int textLen = len(t->text);
        for (int i = 0; i < nFades; i++) {
            if (fades[i].lo <= 0 && fades[i].hi >= textLen &&
                fades[i].fadeOut > fadeOut) {
                fadeOut = fades[i].fadeOut;
            }
        }
        if (fadeOut > 0.f) {
            if (t->style.hasBg) {
                t->style.bg.color = FadeRgba(t->style.bg.color, fadeOut);
            }
            t->style.borderColor = FadeRgba(t->style.borderColor, fadeOut);
        }
    }
    if (!t || !rangeHighlights || !leaf || leaf->leafStart < 0 || hi <= lo) {
        return t;
    }
    int count = 0;
    const RangeBackground* bgs = rangeHighlights->Backgrounds(
        TextLeafKey{leaf->leafStart, leaf->leafOrdinal}, &count);
    int n = 0;
    for (int i = 0; i < count; i++) {
        if (bgs[i].range.start < hi && bgs[i].range.end > lo) {
            n++;
        }
    }
    if (n == 0) {
        return t;
    }
    RecolorRangeText(
        a, t, t->style.hasColor ? t->style.color : textViewStyle.foreground,
        bgs, count, lo);
    TextSpan* washes = TextArenaArray<TextSpan>(a, n + (markOver ? 1 : 0));
    if (!washes) {
        return t;
    }
    int at = 0;
    for (int i = 0; i < count; i++) {
        if (bgs[i].range.start < hi && bgs[i].range.end > lo) {
            washes[at].lo = std::max(bgs[i].range.start, lo) - lo;
            washes[at].hi = std::min(bgs[i].range.end, hi) - lo;
            washes[at].bg = bgs[i].color;
            at++;
        }
    }
    if (markOver) {
        // A `<mark>` background paints over a highlight; inline code's, the
        // element's own box, paints under it. The mark's box background
        // would go down first, so it moves into the washes after the
        // highlights.
        washes[at].lo = 0;
        washes[at].hi = hi - lo;
        washes[at].bg = t->style.bg.color;
        t->style.hasBg = false;
        at++;
    }
    // Painted as inline.rs paints a highlight: its glyphs' boxes.
    t->glyphWashes = true;
    return t->Washes(washes, at);
}

// REVEAL_TIMEOUT and REVEAL_ATTEMPTS: how long a reveal keeps trying, and
// how many frames whose line was painted but hidden it gets.
static const double kRevealTimeoutSeconds = 1.0;
static const int kRevealAttempts = 8;

// The scroll box a scrollable TextView puts its document in.
static uint32_t TextViewScrollKey(Entity<TextViewState> state) {
    uint32_t name = (uint32_t)(state.id.index + 1) * 1000003u +
                    (uint32_t)(state.id.gen + 1);
    return KeyedKey(name, (uint32_t)HashClickId(StrL("TextViewScrollState")));
}

void TextView::RevealFrame(TextViewState* managed) {
    TextViewReveal& reveal = managed->reveal;
    if (reveal.pending &&
        (managed->maxLines >= 0 ||
         TimeNow() - reveal.requestedAt > kRevealTimeoutSeconds ||
         reveal.attempts >= kRevealAttempts)) {
        reveal.pending = false;
    }
    if (!reveal.pending) return;
    reveal.line = {};
    reveal.hasMask = false;
    revealTarget = &reveal;
    revealOut = &reveal.line;
}

static bool RevealVisible(Bounds line, Bounds visible, bool block) {
    return block ? line.Bottom() > visible.y && line.y < visible.Bottom()
                 : line.y >= visible.y - 0.5f &&
                       line.Bottom() <= visible.Bottom() + 0.5f;
}

static float RevealScrollOffset(PaintCtx* ctx, El* element, Bounds line,
                                Bounds visible, float at) {
    float delta = line.y < visible.y ? line.y - visible.y
                                     : line.Bottom() - visible.Bottom();
    if (at >= 0.f) delta = line.y - (visible.y + visible.h * at);
    return std::min(std::max(element->PaintedScrollY(ctx) + delta, 0.f),
                    std::max(element->contentH - element->h, 0.f));
}

// Whether the scroll box is where the reveal wants it.
static bool RevealSettled(PaintCtx* ctx, El* element,
                          const TextViewReveal& reveal, Bounds line,
                          Bounds visible) {
    if (element && reveal.always && reveal.at >= 0.f) {
        float offset =
            RevealScrollOffset(ctx, element, line, visible, reveal.at);
        return fabsf(offset - element->scrollY) < 0.5f;
    }
    return RevealVisible(line, visible, reveal.block);
}

static El* FindArrangedReveal(El* element, const Bounds* report) {
    if (element->rangeOut == report || element->boundsOut == report)
        return element;
    for (El* child = element->first; child; child = child->next) {
        if (child->style.fixed) continue;
        if (El* found = FindArrangedReveal(child, report)) return found;
    }
    return nullptr;
}

void TextView::RevealArranged(PaintCtx* ctx, El* element, void* data) {
    if (!ctx || !ctx->window || LayoutInScratchPass()) return;
    auto* view = (TextView*)data;
    TextViewState* managed = view->state.Get(ctx->app);
    if (!managed || !managed->reveal.pending) return;
    // A fit-content view is laid out inside a virtual list's viewport mask.
    // Other parents can still act through OnReveal after painting.
    if (!view->scrollable && !ctx->hasHitMask) return;
    TextViewReveal& reveal = managed->reveal;
    El* target = FindArrangedReveal(element, &reveal.line);
    if (!target) return;
    Bounds line = target->rangeOut == &reveal.line
                      ? ElTextRangeBounds(ctx, target, target->rangeOutLo,
                                          target->rangeOutHi)
                      : target->Bounds();
    if (line.w <= 0 && line.h <= 0) return;
    Bounds visible = view->scrollable ? element->Bounds() : ctx->hitMask;
    if (view->scrollable && ctx->hasHitMask)
        visible = BoundsIntersect(visible, ctx->hitMask);
    if (visible.h <= 0 ||
        RevealSettled(ctx, view->scrollable ? element : nullptr, reveal, line,
                      visible))
        return;
    if (view->scrollable) {
        float offset =
            RevealScrollOffset(ctx, element, line, visible, reveal.at);
        LayoutSetScrollY(ctx, element, offset);
        managed->scrollY = offset;
        if (view->revealBounceOffset) *view->revealBounceOffset = offset;
    } else {
        WindowRequestAutoscroll(ctx->window, line);
    }
}

void TextView::RevealPainted(PaintCtx* ctx, El* element, void* data) {
    TextView* view = (TextView*)data;
    TextViewState* managed = view->state.Get(ctx->app);
    if (!managed) return;
    const WindowSelection* selection = ctx->window ? ctx->window->sel : nullptr;
    if (selection && selection->selectAllOwner == managed->self) {
        WindowSelectionSelectAll(ctx->window, managed->self, true);
    }
    if (view->selectable) {
        WindowSelectionPaintTouchHandles(ctx, managed->self,
                                         view->textViewStyle.selection);
    }
    if (!managed->reveal.pending) return;
    TextViewReveal& reveal = managed->reveal;
    Bounds line = reveal.line;
    if (line.w <= 0 && line.h <= 0) {
        WindowRequestAnimationFrame(ctx->window);
        return;
    }
    // Descendants have reported this frame's positions; the enclosing
    // content mask is still active.
    WinSize size = WindowSize(ctx->window);
    Bounds visible = reveal.hasMask    ? reveal.mask
                     : ctx->hasHitMask ? ctx->hitMask
                                       : Bounds{0, 0, size.dipW, size.dipH};
    if (RevealSettled(ctx, view->scrollable ? element : nullptr, reveal, line,
                      visible)) {
        reveal.pending = false;
        return;
    }
    reveal.attempts++;
    if (view->scrollable) {
        managed->scrollY =
            RevealScrollOffset(ctx, element, line, visible, reveal.at);
    } else {
        WindowRequestAutoscroll(ctx->window, line);
        if (view->onReveal.IsValid()) {
            TextViewRevealEvent event;
            event.line = line;
            ListenerCall(ctx->app, ctx->window, view->onReveal, &event);
        }
    }
    if (reveal.block) reveal.pending = false;
    WindowRequestAnimationFrame(ctx->window);
}

// The view reports its own box while a reveal is pending, for RevealFrame.
static El* RevealReportView(El* element, TextViewState* managed) {
    if (element && managed && managed->reveal.pending && !element->boundsOut) {
        element->BoundsOut(&managed->reveal.view);
    }
    return element;
}

bool TextView::RevealIn(const MdNode* leaf, int* offset) const {
    if (!revealTarget || !revealOut || revealTarget->block || !leaf ||
        leaf->leafStart < 0 ||
        !(TextLeafKey{leaf->leafStart, leaf->leafOrdinal} == revealTarget
                                                                 ->key)) {
        return false;
    }
    *offset = revealTarget->offset;
    return true;
}

static void RevealLineMask(PaintCtx* ctx, El*, void* data) {
    auto* reveal = (TextViewReveal*)data;
    reveal->hasMask = ctx->hasHitMask;
    reveal->mask = ctx->hitMask;
}

void TextView::RevealMark(El* t, int lo, int offset) {
    Str text = t ? t->text : Str{};
    if (len(text) <= 0 || !revealOut) {
        return;
    }
    int at = std::min(std::max(offset - lo, 0), len(text));
    // Text with no glyph of its own, a line break, reveals the line after
    // it; the end of the text the last character.
    if (at < len(text) && text.s[at] == '\n' && at + 1 < len(text)) {
        at++;
    }
    if (at >= len(text)) {
        at = len(text) - 1;
        while (at > 0 && ((uint8_t)text.s[at] & 0xc0) == 0x80) {
            at--;
        }
    }
    int hi = at + 1;
    while (hi < len(text) && ((uint8_t)text.s[hi] & 0xc0) == 0x80) {
        hi++;
    }
    t->RangeOut(at, hi, revealOut);
    if (!t->lifecycle) t->lifecycle = ArenaNew<ElLifecycle>(a);
    t->lifecycle->afterPaint = &RevealLineMask;
    t->lifecycle->user = (void*)revealTarget;
    // One element reports the line: the first to reach the offset.
    revealOut = nullptr;
}

// node.rs draws_nothing: a link definition, a break, an empty paragraph,
// or a container of only those. A surface of them draws no container.
static bool MdRunDraws(const MdRun* run) {
    if (!run) {
        return false;
    }
    if (len(run->imgSrc) > 0 || run->hasCustom) {
        return true;
    }
    for (int i = 0; i < len(run->text); i++) {
        char c = run->text.s[i];
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
            return true;
        }
    }
    return false;
}

static bool MdDrawsNothing(const MdNode* n) {
    if (!n) {
        return true;
    }
    switch (n->kind) {
        case MdKind::Definition:
            return true;
        case MdKind::Paragraph: {
            if (!n->runFirst) {
                return true;
            }
            for (const MdRun* run = n->runFirst; run; run = run->next) {
                if (MdRunDraws(run)) {
                    return false;
                }
            }
            return true;
        }
        case MdKind::Doc:
        case MdKind::Quote:
        case MdKind::Surface:
        case MdKind::Group:
            for (const MdNode* c = n->first; c; c = c->next) {
                if (!MdDrawsNothing(c)) {
                    return false;
                }
            }
            return true;
        default:
            return false;
    }
}

static Str StrTrimEndSpaces(Str s) {
    int end = len(s);
    while (end > 0 && s.s[end - 1] == ' ') end--;
    return Str(s.s, end);
}

El* TextView::Blocks(El* into, MdNode* n, int depth, bool inList,
                     El* continuation) {
    bool outer = blockDepth++ == 0;
    Str documentSource;
    if (outer) {
        flowPrev = 0;
        if (selectable && !html && n->kind == MdKind::Doc) {
            TextViewState* managed = state.Get(cx->app);
            documentSource = managed ? managed->Source() : source;
        }
    }
    ArenaVec<Str>* sourceOnly = nullptr;
    int blockIx = 0;
    for (MdNode* c = n->first; c; c = c->next, blockIx++) {
        // A surface's last visible block carries the gap, not a trailing
        // definition (node.rs is_last over draws_nothing).
        bool last = c->next == nullptr;
        if (n->kind == MdKind::Surface) {
            last = true;
            for (MdNode* rest = c->next; rest; rest = rest->next) {
                if (!MdDrawsNothing(rest)) {
                    last = false;
                    break;
                }
            }
        }
        const SelQuoteChild* savedQuote = srcQuote;
        if (selectable &&
            (n->kind == MdKind::Quote || n->kind == MdKind::Surface)) {
            SelQuoteChild* child = ArenaNew<SelQuoteChild>(a);
            child->outer = savedQuote;
            child->quote = n;
            child->blank = StrTrimEndSpaces(srcLinePre);
            srcQuote = child;
        }
        El* e = Block(c, depth, inList, last);
        srcQuote = savedQuote;
        Str blockSource;
        if (documentSource.s && c->blockStart >= 0 &&
            c->blockEnd > c->blockStart && c->blockEnd <= len(documentSource)) {
            blockSource = Str(documentSource.s + c->blockStart,
                              c->blockEnd - c->blockStart);
        }
        if (!e) {
            // Definitions have no element. Record their position before the
            // next block without adding anything to the layout or hit list.
            if (blockSource.s) {
                if (!sourceOnly) sourceOnly = ArenaNew<ArenaVec<Str>>(a);
                if (sourceOnly) sourceOnly->Append(a, blockSource);
            }
            continue;
        }
        if (c->kind != MdKind::Heading && c->kind != MdKind::Rule) {
            flowPrev = 3;
        }
        if (outer && revealTarget && revealTarget->block && revealOut &&
            revealTarget->blockIx == blockIx) {
            // RevealTarget::Block: the whole top-level block reports its box.
            e->BoundsOut(revealOut);
            revealOut = nullptr;
        }
        if (blockSource.s || sourceOnly || (outer && selectable)) {
            if (!e->lifecycle) e->lifecycle = ArenaNew<ElLifecycle>(a);
            if (e->lifecycle) {
                e->lifecycle->selectionBlockSource = blockSource;
                e->lifecycle->selectionBlockPrefix = sourceOnly;
                e->lifecycle->selectionBlockIndex = blockIx;
                e->SelectionOwner(state.id);
            }
            sourceOnly = nullptr;
        }
        bool indented = continuation &&
                        (blockIx > 0 || n->runFirst || c->kind == MdKind::List);
        (indented ? continuation : into)->Child(e);
    }
    blockDepth--;
    return into;
}

// The text a plugin's parser is given: an HTML block's raw source, and every
// other block's runs laid end to end.
Str TextView::BlockText(MdNode* n) {
    if (n->kind == MdKind::Html && len(n->raw) > 0) {
        return n->raw;
    }
    int total = 0;
    for (MdRun* r = n->runFirst; r; r = r->next) {
        total += len(r->text);
    }
    if (total <= 0) {
        return Str{};
    }
    if (!n->runFirst->next) {
        return n->runFirst->text;
    }
    char* buf = (char*)Alloc(a, total + 1);
    if (!buf) {
        return Str{};
    }
    int at = 0;
    for (MdRun* r = n->runFirst; r; r = r->next) {
        memcpy(buf + at, r->text.s, (size_t)len(r->text));
        at += len(r->text);
    }
    buf[at] = 0;
    return Str(buf, at);
}

// Every registered plugin is offered the block, in the order they were added.
El* TextView::MarkBlockPlugin(El* el, Str plain, Str markdown, bool hasSpan,
                              Span span) {
    if (!selectable || !el) {
        return hasSpan && el ? SrcAtom(el, span, 1) : el;
    }
    // The plugin's own element keeps its text. The box around it is what
    // the drag measures, and it carries the plain text and the markdown.
    El* box = Div(a)->W(kFill)->MinW(0)->Child(el);
    box->BlockPluginSelection(plain)
        ->SelectionOwner(BaseTextViewStateCurrent(cx->app));
    if (len(markdown) > 0) {
        SelSource* marks = ArenaNew<SelSource>(a);
        if (marks) {
            marks->pre = markdown;
            box->SelSrc(marks, false);
        }
    }
    el = box;
    return hasSpan ? SrcAtom(el, span, 1) : el;
}

El* TextView::PluginBlock(MdNode* n) {
    if (len(plugins) <= 0) {
        return nullptr;
    }
    Str text = BlockText(n);
    for (int i = 0; i < len(plugins); i++) {
        MdPluginNode node;
        node.name = plugins[i].name;
        if (!plugins[i].parse(cx, n, text, plugins[i].data, &node)) {
            continue;
        }
        if (El* el = plugins[i].render(cx, &node, plugins[i].data)) {
            return MarkBlockPlugin(el, node.text, node.markdown, node.hasSpan,
                                   node.span);
        }
    }
    return nullptr;
}

// The plugin element reports whether it laid out at zero height. The
// wrapper reads that on the next frame and drops the paragraph gap.
struct CustomEmptyWatch {
    Vec<TextViewState::CustomBlockEmpty>* blocks = nullptr;
    MeasurementSink* measure = nullptr;
    int key = 0;
    bool wasEmpty = false;
};

// Whether the custom blocks of one measurement drew nothing, which its second
// pass lays the gaps out by.
struct MeasurementSink {
    Vec<TextViewState::CustomBlockEmpty> blocks;
    bool changed = false;
};

static void NoteCustomBlockEmpty(PaintCtx* ctx, El* element, void* data) {
    CustomEmptyWatch* watch = (CustomEmptyWatch*)data;
    if (!watch || !watch->blocks || !element) {
        return;
    }
    Vec<TextViewState::CustomBlockEmpty>& blocks = *watch->blocks;
    bool empty = element->h <= 0;
    if (empty == watch->wasEmpty) {
        return;
    }
    TextViewState::CustomBlockEmpty* slot = nullptr;
    for (int i = 0; i < len(blocks); i++) {
        if (blocks[i].key == watch->key) {
            slot = &blocks[i];
            break;
        }
    }
    if (!slot) {
        TextViewState::CustomBlockEmpty note;
        note.key = watch->key;
        VecAppend(blocks, note);
        slot = &blocks[len(blocks) - 1];
    }
    slot->empty = empty;
    if (watch->measure) {
        watch->measure->changed = true;
    } else if (ctx) {
        ctx->wantsAnimFrame = true;
    }
}

static Vec<TextViewState::CustomBlockEmpty>* CustomBlocksEmpty(TextView* view) {
    if (view->measure) return &view->measure->blocks;
    TextViewState* state = view->state.Get(view->cx);
    return state ? &state->customBlockEmpty : nullptr;
}

static bool CustomBlockWasEmpty(TextView* view, int key) {
    auto* blocks = CustomBlocksEmpty(view);
    if (!blocks) {
        return false;
    }
    for (const TextViewState::CustomBlockEmpty& block : *blocks) {
        if (block.key == key) {
            return block.empty;
        }
    }
    return false;
}

static void WatchCustomBlockEmpty(TextView* view, El* content, int key,
                                  bool wasEmpty) {
    if (!view || !content || !view->cx) {
        return;
    }
    auto* blocks = CustomBlocksEmpty(view);
    if (!blocks) {
        return;
    }
    CustomEmptyWatch* watch = ArenaNew<CustomEmptyWatch>(view->a);
    if (!watch) {
        return;
    }
    watch->blocks = blocks;
    watch->measure = view->measure;
    watch->key = key;
    watch->wasEmpty = wasEmpty;
    if (!content->lifecycle) {
        content->lifecycle = ArenaNew<ElLifecycle>(view->a);
    }
    if (content->lifecycle) {
        content->lifecycle->afterLayout = &NoteCustomBlockEmpty;
        content->lifecycle->user = watch;
    }
}

// CustomBlockElement::prepaint: a custom inside a surface reports its box
// and asks to scroll unless the box is already inside the view, or taller
// than the view and already filling it. Asking from both edges would not
// settle.
static void SurfaceCustomPainted(PaintCtx* ctx, El* element, void* data) {
    TextView* view = (TextView*)data;
    TextViewState* managed = view && ctx ? view->state.Get(ctx->app) : nullptr;
    if (!managed || !managed->reveal.pending || !element) {
        return;
    }
    Bounds bounds = element->Bounds();
    WinSize size = ctx->window ? WindowSize(ctx->window) : WinSize{};
    Bounds visible = managed->reveal.hasMask ? managed->reveal.mask
                     : ctx->hasHitMask ? ctx->hitMask
                                       : Bounds{0, 0, size.dipW, size.dipH};
    float slack = 0.5f;
    bool inside = bounds.y >= visible.y - slack &&
                  bounds.y + bounds.h <= visible.y + visible.h + slack;
    bool fills = bounds.y <= visible.y + slack &&
                 bounds.y + bounds.h >= visible.y + visible.h - slack;
    managed->reveal.line = bounds;
    if (inside || fills) {
        managed->reveal.pending = false;
    }
}

static void HookSurfaceCustom(TextView* view, El* element, const MdNode* n) {
    if (!view || !element || !n || !n->custom.hasSpan || !view->revealTarget ||
        view->revealTarget->block || !view->revealOut) {
        return;
    }
    if (!(view->revealTarget->key == TextLeafKey{n->custom.span.start, 0})) {
        return;
    }
    element->BoundsOut(view->revealOut);
    element->lifecycle = ArenaNew<ElLifecycle>(view->a);
    if (element->lifecycle) {
        element->lifecycle->afterPaint = &SurfaceCustomPainted;
        element->lifecycle->user = view;
    }
}

El* TextView::Block(MdNode* n, int depth, bool inList, bool isLast) {
    // paragraph_gap is rems(0.75) by default, held as DIPs at a 16 px rem.
    float gap = Rems(cx, paragraphGap / 16.f);
    if (n->kind == MdKind::Custom) {
        float pad = (inList || isLast) ? 0.f : gap;
        int emptyKey = n->custom.hasSpan ? n->custom.span.start : 0;
        bool wasEmpty = CustomBlockWasEmpty(this, emptyKey);
        if (wasEmpty) {
            pad = 0;
        }
        const struct MarkdownBlockRenderer* renderer =
            markdownExtensions.Renderer(n->custom.name);
        El* content = renderer && renderer->fn
                          ? renderer->fn(cx, &n->custom, renderer->data)
                          : nullptr;
        if (!content && n->custom.text.s) {
            content = TextEl(a, n->custom.text)->Font(baseFont)->Wrap();
        }
        if (content) {
            WatchCustomBlockEmpty(this, content, emptyKey, wasEmpty);
            content =
                MarkBlockPlugin(content, n->custom.text, n->custom.markdown,
                                n->custom.hasSpan, n->custom.span);
            if (surfaceDepth > 0) {
                HookSurfaceCustom(this, content, n);
            }
        }
        El* box =
            content ? Div(a)->W(kFill)->PadB(pad)->Child(content) : nullptr;
        gpui::Style named;
        uint32_t namedFields = 0;
        if (box && textViewStyle
                       .BlockStyle(n->custom.name, &named, &namedFields)) {
            StyleApplyFields(&box->style, named, namedFields);
        }
        return box;
    }
    // A plugin's block stands in for whatever markdown made of it, and takes
    // the paragraph gap the block it replaced would have carried.
    if (El* claimed = PluginBlock(n)) {
        float pad = (inList || isLast) ? 0.f : gap;
        return Div(a)->W(kFill)->PadB(pad)->Child(claimed);
    }
    // node.rs render_block: every block but the last one in its container
    // carries the paragraph gap below it, and a block inside a list item
    // carries none.
    float mb = (inList || isLast) ? 0.f : gap;
    switch (n->kind) {
        case MdKind::Paragraph: {
            // A blockquote's text size is the inherited text style. A
            // heading and a table name their own sizes and do not take it.
            float font = baseFont;
            if (quoteOn && (quoteFields & StyleFieldFontSize) &&
                quoteStyle.fontSize > 0) {
                font = quoteStyle.fontSize;
            }
            SrcOpen({}, {});
            return Div(a)->PadB(mb)->Child(Inline(n, font, BlockFg(), 0));
        }
        case MdKind::Heading: {
            float scale = 1.f;
            float line = 1.35f;
            float section = 1.4f;
            HeadingMetrics(n->level, &scale, &line, &section);
            float font = baseFont * scale;
            gpui::Style refine;
            uint32_t refineFields = textViewStyle
                                        .Heading((uint8_t)n->level, &refine);
            if ((refineFields & StyleFieldFontSize) && refine.fontSize > 0) {
                font = refine.fontSize;
            }
            font = FontPx(cx, font);
            char hashes[8] = {};
            int nh = n->level > 0 && n->level < 8 ? n->level : 1;
            for (int i = 0; i < nh; i++) {
                hashes[i] = '#';
            }
            SrcOpen(SrcCat(a, Str(hashes, nh), StrL(" ")), {});
            // The previous block's gap counts toward the section gap. A
            // heading after a heading stays close. The first block, and one
            // inside a list, sits flush.
            float top = 0;
            bool flush = inList || depth > 0 || flowPrev == 0;
            if (!flush) {
                if (flowPrev == 1) {
                    top = font * 0.25f;
                } else if (flowPrev == 2) {
                    top = font * section - baseFont * 1.6f;
                } else {
                    top = font * section - gap;
                }
                if (top < 0) {
                    top = 0;
                }
            }
            float bottom = isLast ? 0.f : font * kHeadingBottomGap;
            Rgba fg = n->level >= 6 ? textViewStyle.mutedForeground : BlockFg();
            El* text = Inline(n, font, fg, 2);
            if (text) {
                text->LineHeight(line);
            }
            El* box = Div(a)->W(kFill)->PadT(top)->PadB(bottom)->Child(text);
            StyleApplyFields(&box->style, refine,
                             refineFields & ~(uint32_t)StyleFieldFontSize);
            flowPrev = 1;
            flowPrevLevel = n->level;
            flowPrevSpace = font * kHeadingBottomGap;
            return box;
        }
        case MdKind::Rule: {
            float space = baseFont * 1.6f;
            float top = 0;
            bool flush = inList || depth > 0 || flowPrev == 0;
            if (!flush) {
                float above = gap;
                if (flowPrev == 2) {
                    above = space;
                } else if (flowPrev == 1) {
                    above = flowPrevSpace;
                }
                top = space - above;
                if (top < 0) {
                    top = 0;
                }
            }
            flowPrev = 2;
            return Div(a)
                ->W(kFill)
                ->PadT(top)
                ->PadB(isLast ? 0.f : space)
                ->Child(Div(a)->H(1)->W(kFill)->Bg(textViewStyle.border));
        }
        case MdKind::Surface: {
            if (MdDrawsNothing(n)) {
                // A stream that has only sent the marker has nothing to hold.
                return nullptr;
            }
            El* container = markdownExtensions
                                .RenderBlockSurface(n->surfaceName, cx);
            if (!container) {
                container = Div(a);
            }
            // Unless the container sets its own width, it takes the row's, as
            // a blockquote does, so lists and tables inside wrap to the view.
            if (container->style.width == kAuto && container->style
                                                           .widthFrac == 0) {
                container->W(kFill);
            }
            if (container->style.minW == kAuto) {
                container->MinW(0);
            }
            // Nested tables measure while the children render, before the
            // container's own text style would otherwise apply. The quote
            // path is how a face and a weight reach CellFont.
            gpui::Style savedQuote = quoteStyle;
            uint32_t savedQuoteFields = quoteFields;
            bool savedQuoteOn = quoteOn;
            quoteStyle = {};
            quoteFields = 0;
            if (container->style.fontSize > 0) {
                quoteStyle.fontSize = container->style.fontSize;
                quoteFields |= StyleFieldFontSize;
            }
            if (container->style.fontWeight || container->style.fontBold ||
                container->style.fontSemibold || container->style.fontMedium) {
                quoteStyle.fontWeight = container->style.fontWeight;
                quoteStyle.fontBold = container->style.fontBold;
                quoteStyle.fontSemibold = container->style.fontSemibold;
                quoteStyle.fontMedium = container->style.fontMedium;
                quoteFields |= StyleFieldFontWeight;
            }
            if (container->style.fontMono) {
                quoteStyle.fontMono = true;
                quoteFields |= StyleFieldFontMono;
            }
            if (container->style.fontFamily) {
                quoteStyle.fontFamily = container->style.fontFamily;
                quoteFields |= StyleFieldFontFamily;
            }
            quoteOn = quoteFields != 0;
            Str savedPre = srcLinePre;
            Str savedSurface = srcSurfacePre;
            srcLinePre = SrcCat(a, srcLinePre, StrL("> "));
            // The marker is not painted. A source copy quotes under it, once,
            // whichever block of the surface the selection starts in.
            {
                StrBuilder marker(a);
                marker.Append(savedPre);
                marker.Append(StrL("> [!"));
                marker.Append(n->surfaceName);
                marker.Append(StrL("]\n"));
                srcSurfacePre = marker.TakeStr();
            }
            uint8_t savedPrev = flowPrev;
            flowPrev = 0;
            surfaceDepth++;
            Blocks(container, n, depth, false);
            surfaceDepth--;
            flowPrev = savedPrev;
            srcLinePre = savedPre;
            srcSurfacePre = savedSurface;
            quoteStyle = savedQuote;
            quoteFields = savedQuoteFields;
            quoteOn = savedQuoteOn;
            return Div(a)->W(kFill)->PadB(mb)->Child(container);
        }
        case MdKind::Quote: {
            Rgba quoteFg = textViewStyle.mutedForeground;
            if (textViewStyle.blockquoteStyleFields & StyleFieldColor) {
                quoteFg = textViewStyle.blockquoteStyle.color;
            }
            El* inner = Div(a)->FlexCol()->W(kFill)->Fg(quoteFg);
            // A right-to-left quote has its bar on the right. No Rust twin.
            if (MdBlockBidi(a, n) == 2)
                inner->BorderR(2, textViewStyle.border)->PadR(baseFont * 0.9f);
            else
                inner->BorderL(2, textViewStyle.border)->PadL(baseFont * 0.9f);
            if (textViewStyle.blockquoteStyleFields) {
                inner->Refine(textViewStyle.blockquoteStyle,
                              textViewStyle.blockquoteStyleFields);
            }
            // text_color(muted_foreground) on the quote, and nothing inside
            // it naming a colour of its own: the paragraphs and headings it
            // holds inherit the grey rather than painting themselves black.
            // An explicit blockquote colour replaces that grey. Headings
            // and tables keep the sizes they name.
            Rgba savedFg = blockFg;
            bool savedSet = blockFgSet;
            blockFg = quoteFg;
            blockFgSet = true;
            gpui::Style savedQuote = quoteStyle;
            uint32_t savedQuoteFields = quoteFields;
            bool savedQuoteOn = quoteOn;
            quoteStyle = textViewStyle.blockquoteStyle;
            quoteFields = textViewStyle.blockquoteStyleFields;
            quoteOn = quoteFields != 0;
            // node.rs prefixes every line of a selected blockquote with
            // `> ` so it round-trips; nested quotes stack the prefix.
            Str savedPre = srcLinePre;
            srcLinePre = SrcCat(a, srcLinePre, StrL("> "));
            uint8_t savedPrev = flowPrev;
            flowPrev = 0;
            Blocks(inner, n, depth, false);
            flowPrev = savedPrev;
            srcLinePre = savedPre;
            blockFg = savedFg;
            blockFgSet = savedSet;
            quoteStyle = savedQuote;
            quoteFields = savedQuoteFields;
            quoteOn = savedQuoteOn;
            return Div(a)->W(kFill)->PadB(mb)->Child(inner);
        }
        case MdKind::List: {
            El* list = Div(a)->FlexCol()->MinW(0)->PadB(mb);
            // The whole list takes one direction, so its markers line up.
            uint8_t savedListBidi = listBidi;
            if (uint8_t dir = MdBlockBidi(a, n)) listBidi = dir;
            // The containing item's continuation column supplies the indent
            // for a nested list, just as render_list_item does upstream.
            int ix = 0;
            for (MdNode* c = n->first; c; c = c->next) {
                if (c->kind != MdKind::Item) {
                    // Text HTML puts between the items: no marker, and it
                    // takes a number.
                    list->Child(Block(c, depth, true, false));
                    ix++;
                    continue;
                }
                Str marker = ListItemPrefix(
                    a, (uint32_t)ix, (uint32_t)n->start, n->ordered,
                    decimalLists && n->ordered ? 0 : depth);
                // list_selected_source restores the Markdown marker rather
                // than the bullet glyph the item is drawn with, and puts the
                // task list's checkbox after it.
                Str src = n->ordered
                              ? StrDup(a, fmt("%u. ", OrderedListOrdinal(
                                                          (uint32_t)n->start,
                                                          (uint32_t)ix)))
                              : StrL("- ");
                srcItemPad = src;
                if (c->hasCheck) {
                    // The checkbox stands where the prefix would: `when(!todo
                    // && checked.is_none())` is what draws one at all.
                    src = SrcCat(a, src,
                                 c->checked ? StrL("[x] ") : StrL("[ ] "));
                    marker = Str{};
                } else if (inTodo) {
                    marker = Str{};
                }
                srcItemMarker = src;
                El* item = Item(c, marker, depth + 1);
                if (ix > 0) {
                    item->PadT(baseFont * 0.25f);
                }
                list->Child(item);
                ix++;
            }
            listBidi = savedListBidi;
            return list;
        }
        case MdKind::Code:
            return Div(a)->W(kFill)->PadB(mb)->Child(CodeBlock(n));
        case MdKind::Table:
            return Div(a)->W(kFill)->PadB(mb)->Child(
                tableScroll ? ScrollTable(n) : Table(n));
        case MdKind::Item: {
            // Only reached for a stray list item; treat it as its contents.
            El* box = Div(a)->FlexCol()->W(kFill)->PadB(mb);
            if (n->runFirst) {
                SrcOpen({}, {});
                box->Child(Inline(n, baseFont, BlockFg(), 0));
            }
            return Blocks(box, n, depth, inList);
        }
        case MdKind::Html:
        case MdKind::Group: {
            // BlockNode::Root: the children in the parent's flow, no box.
            // The gap goes on the group rather than on its last child, so a
            // <div> of paragraphs sits the same distance from what follows it
            // as a paragraph would.
            if (!n->first) {
                return nullptr;
            }
            El* box = Div(a)->FlexCol()->W(kFill)->PadB(mb);
            if (n->indent) {
                // HTML definition descriptions use physical left padding.
                box->PadL(FontLen(cx, baseFont * 1.4f));
            }
            return Blocks(box, n, depth, inList);
        }
        case MdKind::Doc:
        case MdKind::Row:
        case MdKind::Cell:
        case MdKind::Custom:
        case MdKind::Definition:
            return nullptr;
    }
    return nullptr;
}

void TextView::PrepareInheritedColor(PaintCtx*, El* element, Rgba inherited,
                                     void* data) {
    TextView* view = (TextView*)data;
    Rgba color = (view->outerStyleFields & StyleFieldColor)
                     ? view->outerStyle.color
                     : inherited;
    if (!TextRgbaEq(element->style.color, view->textViewStyle.foreground)) {
        color = element->style.color;
    }
    element->lifecycle->prepareStyle = nullptr;
    view->outerStyle.color = color;
    view->outerStyleFields |= StyleFieldColor;
    // Rebuild palette-dependent descendants, keeping the root's identity,
    // listeners and any sizing chained onto IntoEl's result.
    El* resolved = view->IntoEl();
    // When the callback belongs to the scroll box, take its counterpart
    // inside the rebuilt bounce wrapper. Nesting it would scroll twice.
    if (view->scrollable && resolved->scrollId != element->scrollId &&
        resolved->first && resolved->first->scrollId == element->scrollId) {
        resolved = resolved->first;
    }
    element->first = resolved->first;
    element->last = resolved->last;
    IdsCollectChildren(element);
    element->style.color = resolved->style.color;
    element->style.hasColor = resolved->style.hasColor;
    element->prePaint = resolved->prePaint;
    element->customUser = resolved->customUser;
    element->lifecycle = resolved->lifecycle;
}

TextView* TextView::HostForegrounds(const RenderContext& rcx) {
    hostForegrounds = rcx.foregrounds;
    nHostForegrounds = rcx.nForegrounds;
    return this;
}

El* TextView::RenderDocument(MdNode* doc) {
    El* col = Div(a)->FlexCol()->W(kFill);
    if (doc) {
        Blocks(col, doc, 0, false);
    }
    return col;
}

// The side margins and the width cap, on the document or on one of its blocks.
static void ApplyContentInset(const TextView* view, El* el) {
    const gpui::Edges& pad = view->contentPad;
    el->PadL(pad.left)->PadR(pad.right);
    if (view->contentMaxW > 0)
        el->MaxW(view->contentMaxW + pad.left + pad.right);
}

static void ApplyDocumentInset(const TextView* view, El* root) {
    ApplyContentInset(view, root);
    root->PadT(view->contentPad.top)->PadB(view->contentPad.bottom);
}

struct TextViewAccessibilitySource {
    TextViewState* state = nullptr;
    Window* window = nullptr;
};

static AccessibilityDocumentText TextViewAccessibility(void* data) {
    auto* source = (TextViewAccessibilitySource*)data;
    return source->state->AccessibilityText(source->window);
}

struct TextViewBlockMeasurements {
    Vec<float> heights;
    Vec<uint8_t> dirty;
    float width = -1;
    float rem = 0;
    float font = 0;
    gpui::Edges pad = {};
    float maxW = 0;
    float line = 0;
    uint64_t revision = 0;
    uint64_t styleRevision = 0;
    VirtualListScrollHandle handle;
};

struct TextViewVirtualBlock {
    MdNode* node;
    MdNode* previous;
};

struct TextViewVirtualFrame {
    TextView* view = nullptr;
    TextViewState* state = nullptr;
    TextViewBlockMeasurements* measured = nullptr;
    const TextViewVirtualBlock* blocks = nullptr;
    float* bounceOffset = nullptr;
    bool projectSelection = false;
    void (*listAfterPaint)(PaintCtx*, El*, void*) = nullptr;
    void* listUser = nullptr;
};

El* TextView::RenderVirtualBlock(void* user, Ctx* cx, int index) {
    auto* frame = (TextViewVirtualFrame*)user;
    const TextViewVirtualBlock& row = frame->blocks[index];
    auto* view = ArenaNew<TextView>(cx->a);
    *view = *frame->view;
    view->cx = ArenaNew<Ctx>(cx->a);
    *view->cx = *cx;
    Str id = StrDup(cx->a, fmt("text-block-%d", index));
    view->cx->path = IdFoldName(frame->view->cx->path, id);
    view->blockDepth = 1;
    if (view->revealTarget && index != view->revealTarget->blockIx)
        view->revealOut = nullptr;
    if (row.previous) {
        if (row.previous->kind == MdKind::Heading) {
            float scale = 1;
            float line = 0;
            float section = 0;
            HeadingMetrics(row.previous->level, &scale, &line, &section);
            gpui::Style refinement;
            int level = row.previous->level;
            uint32_t fields = view->textViewStyle
                                  .Heading((uint8_t)level, &refinement);
            float font = (fields & StyleFieldFontSize) && refinement
                                                                  .fontSize > 0
                             ? refinement.fontSize
                             : view->baseFont * scale;
            view->flowPrev = 1;
            view->flowPrevSpace = FontPx(cx, font) * kHeadingBottomGap;
        } else {
            view->flowPrev = row.previous->kind == MdKind::Rule ? 2 : 3;
        }
    }
    BaseTextViewStatePush(cx->app, view->state.id);
    El* rowRoot = Div(cx->a)->Id(id)->FlexCol()->W(kFill);
    ApplyContentInset(view, rowRoot);
    if (view->bodyLine > 0) rowRoot->LineHeight(view->bodyLine);
    if (index == 0) rowRoot->PadT(view->contentPad.top);
    if (!row.node->next) rowRoot->PadB(view->contentPad.bottom);
    view->tooltipRendering = rowRoot;
    if (LayoutIsRtl(cx->app)) rowRoot->TextRight();
    if (view->textViewStyle.foreground.a)
        rowRoot->Fg(view->textViewStyle.foreground);
    El* block = view->Block(row.node, 0, false, row.node->next == nullptr);
    if (view->selectable) {
        if (!rowRoot->lifecycle)
            rowRoot->lifecycle = ArenaNew<ElLifecycle>(cx->a);
        rowRoot->lifecycle->selectionBlockIndex = index;
        Str source = frame->state->Source();
        if (!view->html && row.node->blockStart >= 0 &&
            row.node->blockEnd > row.node->blockStart &&
            row.node->blockEnd <= len(source)) {
            rowRoot->lifecycle->selectionBlockSource =
                Str(source.s + row.node->blockStart,
                    row.node->blockEnd - row.node->blockStart);
        }
        rowRoot->SelectionOwner(view->state.id);
    }
    if (block && view->revealOut && view->revealTarget->block)
        block->BoundsOut(view->revealOut);
    rowRoot->Child(block);
    BaseTextViewStatePop(cx->app);
    return rowRoot;
}

void TextView::VirtualBlocksArranged(PaintCtx* ctx, El* list, void* user) {
    if (LayoutInScratchPass()) return;
    auto* frame = (TextViewVirtualFrame*)user;
    if (frame->projectSelection) ctx->paintVirtualSelection = true;
    float offset = list->scrollY;
    RevealArranged(ctx, list, frame->view);
    if (offset != list->scrollY) {
        frame->measured->handle.offset = list->scrollY;
        WindowRequestAnimationFrame(ctx->window);
    }
    frame->state->scrollY = list->scrollY;
    if (frame->bounceOffset) *frame->bounceOffset = list->scrollY;
}

void TextView::VirtualBlocksPainted(PaintCtx* ctx, El* list, void* user) {
    auto* frame = (TextViewVirtualFrame*)user;
    frame->listAfterPaint(ctx, list, frame->listUser);
    frame->state->scrollY = frame->measured->handle.offset;
    RevealPainted(ctx, list, frame->view);
}

static bool TextBlockHasDynamicSize(const MdNode* node) {
    if (node->kind == MdKind::Custom || node->kind == MdKind::Html ||
        node->kind == MdKind::Surface)
        return true;
    for (const MdRun* run = node->runFirst; run; run = run->next) {
        if (len(run->imgSrc) || run->hasCustom) return true;
    }
    for (const MdNode* child = node->first; child; child = child->next) {
        if (TextBlockHasDynamicSize(child)) return true;
    }
    return false;
}

El* TextView::VirtualBlocks(TextViewState* managed, MdNode* doc, uint32_t key,
                            Listener scroll, TextViewVirtualFrame** out,
                            const TextSelectionReflow* drag) {
    auto* frame = ArenaNew<TextViewVirtualFrame>(cx->a);
    frame->view = ArenaNew<TextView>(cx->a);
    *frame->view = *this;
    frame->view->cx = ArenaNew<Ctx>(cx->a);
    *frame->view->cx = *cx;
    frame->state = managed;
    auto* measured = KeyedState<TextViewBlockMeasurements>(
        cx, KeyedKey(key, (uint32_t)HashClickId(StrL("text-view-rows"))));
    if (!measured) return nullptr;
    frame->measured = measured;
    MdNode* previous = nullptr;
    ArenaVec<TextViewVirtualBlock> blocks;
    for (MdNode* block = doc->first; block; block = block->next) {
        if (!blocks.Append(cx->a, {block, previous})) return nullptr;
        if (!MdDrawsNothing(block)) previous = block;
    }
    frame->blocks = blocks.Flatten(cx->a);
    int count = len(blocks);
    if (count > 0 && !frame->blocks) return nullptr;
    if (!VecResize(measured->heights, count) ||
        !VecResize(measured->dirty, count))
        return nullptr;
    // Image loads and custom renderers can change a row's intrinsic size
    // between parses, including while that row is outside the viewport.
    for (int i = 0; i < count; i++) {
        if (len(plugins) || TextBlockHasDynamicSize(frame->blocks[i].node))
            measured->dirty[i] = 1;
    }
    float rem = WindowRemSize(cx->win);
    const gpui::Edges& pad = measured->pad;
    bool sameInset =
        pad.left == contentPad.left && pad.right == contentPad.right &&
        pad.top == contentPad.top && pad.bottom == contentPad.bottom &&
        measured->maxW == contentMaxW && measured->line == bodyLine;
    bool sameStyle = measured->styleRevision == managed->selectionRevision &&
                     measured->rem == rem && measured->font == baseFont &&
                     sameInset;
    if (measured->revision != managed->committedRevision || !sameStyle) {
        const TextViewParse* parsed = managed->parsed;
        if (sameStyle && parsed && parsed->reusablePrefix >= 0 &&
            measured->revision == parsed->previousRevision) {
            for (int i = parsed->reusablePrefix; i < count; i++)
                measured->dirty[i] = 1;
        } else {
            measured->width = -1;
        }
        measured->revision = managed->committedRevision;
        measured->styleRevision = managed->selectionRevision;
        measured->rem = rem;
        measured->font = baseFont;
        measured->pad = contentPad;
        measured->maxW = contentMaxW;
        measured->line = bodyLine;
    }
    if (drag) {
        // Keep the selection's blocks in the upcoming frame, including when
        // the wheel is moving before the next pointer event. Reuse the last
        // viewport and measured row sizes to test the requested offset.
        VirtualListScrollHandle next = measured->handle;
        next.offset = managed->scrollY;
        if (measured->width < 0 || next.pending || revealTarget) return nullptr;
        VirtualListHandleLayout(&next, measured->heights.els, count, 0,
                                next.viewport);
        VirtualRange visible =
            VirtualListHandleRange(&next, measured->heights.els, count, 0);
        for (const auto& endpoint : drag->endpoints) {
            if (endpoint.block < visible.first || endpoint.block >= visible.end)
                return nullptr;
        }
    }
    measured->handle.offset = managed->scrollY;
    // Jump to the owning block before its line has geometry. Once the
    // line paints, RevealPainted can scroll precisely within a tall block.
    if (revealTarget && revealTarget->attempts == 0) {
        int ix = revealTarget->blockIx;
        if (ix >= 0 && ix < count) {
            float origin =
                VirtualListItemOrigin(measured->heights.els, count, ix);
            float end = origin + measured->heights[ix];
            const auto& handle = measured->handle;
            if (measured->heights[ix] <= 0 || end <= handle.offset ||
                origin >= handle.offset + handle.viewport) {
                VirtualListScrollToItemDeferred(&measured->handle, ix,
                                                ScrollStrategy::Top);
                // The jump may leave the line visible, but not where it goes.
                managed->reveal.always = true;
            }
        }
    }
    VirtualListOpts options;
    options.count = count;
    options.sizes = measured->heights.els;
    options.needsMeasure = measured->dirty.els;
    options.measureAllWidth = &measured->width;
    options.handle = &measured->handle;
    options.scrollId = (int)key;
    options.onScroll = scroll;
    options.axis = ScrollAxis::Vertical;
    options.row = &TextView::RenderVirtualBlock;
    options.user = frame;
    El* list = VirtualList::New(cx, StrL("text-view-blocks"), options);
    Scrollbar::Apply(cx, list, StrL("text-view-blocks"), managed->scrollY, 0,
                     scroll, ScrollAxis::Vertical)
        ->ScrollId((int)key);
    frame->listAfterPaint = list->lifecycle->afterPaint;
    frame->listUser = list->lifecycle->user;
    list->lifecycle->afterPaint = &TextView::VirtualBlocksPainted;
    list->lifecycle->afterLayout = &TextView::VirtualBlocksArranged;
    list->lifecycle->user = frame;
    *out = frame;
    return list;
}

// text_view.rs resolve_presentation, shared by rendering and measurement.
void TextView::ResolvePresentation() {
    // The style this view renders with: its own, then the application's
    // TextViewDefaults, then the Base theme's palette. A Base application
    // that installs neither still gets a readable document.
    if (!textViewStyleSet) {
        TextViewDefaults defaults = TextViewDefaults::Global(cx->app);
        TextViewStyle resolved =
            defaults.hasStyle
                ? defaults.style
                : TextViewStyle::FromTheme(base_theme::Theme::Global(cx->app));
        // Sizes named on the builder outlive the style swap: they are the
        // caller's, not the palette's.
        resolved.paragraphGap = textViewStyle.paragraphGap;
        // Follow the text color the container sets for its surface, so rich
        // text stays readable in a filled bubble or a selected row. The
        // color is supplied by PrepareInheritedColor when it is inherited.
        if (defaults.inheritTextColor && (outerStyleFields & StyleFieldColor) &&
            !TextRgbaEq(outerStyle.color, resolved.foreground)) {
            onInvertedSurface = resolved.IsInvertedBy(outerStyle.color);
            resolved = resolved.OnTextColor(outerStyle.color);
        }
        textViewStyle = resolved;
    }
    if (inlineCodeStyleSet) {
        gpui::Style merged = textViewStyle.inlineCodeStyle;
        StyleApplyFields(&merged, inlineCodeStyle, inlineCodeStyleFields);
        textViewStyle
            .WithInlineCodeStyle(merged, textViewStyle.inlineCodeStyleFields |
                                             inlineCodeStyleFields);
    }
    if (listStyleSet) {
        gpui::Style merged = textViewStyle.listStyle;
        StyleApplyFields(&merged, listStyle, listStyleFields);
        textViewStyle.WithListStyle(
            merged, textViewStyle.listStyleFields | listStyleFields);
    }
    if (blockquoteStyleSet) {
        gpui::Style merged = textViewStyle.blockquoteStyle;
        StyleApplyFields(&merged, blockquoteStyle, blockquoteStyleFields);
        textViewStyle
            .WithBlockquoteStyle(merged, textViewStyle.blockquoteStyleFields |
                                             blockquoteStyleFields);
    }
}

El* TextView::IntoEl() {
    TextView* inheritedBuilder = nullptr;
    if (!inheritedColorResolved && !textViewStyleSet &&
        TextViewDefaults::Global(cx->app).inheritTextColor) {
        inheritedBuilder = ArenaNew<TextView>(a);
        *inheritedBuilder = *this;
        // EntityRender's Ctx is a stack value; deferred construction runs
        // after it returns, so keep a frame-owned copy beside the builder.
        inheritedBuilder->cx = ArenaNew<Ctx>(a);
        *inheritedBuilder->cx = *cx;
        inheritedBuilder->inheritedColorResolved = true;
    }

    // inline.rs RetainedLayout and node.rs ParagraphRenderCache: Rust hands
    // StyledText between frames through a table keyed by InlineState, and
    // caches concatenated highlights on the paragraph, for the plain path
    // (ParagraphRender) and for a paragraph with inline code, objects or
    // images (FlowRender). This tree keeps the parsed MdRun list on MdNode
    // (MdParseCached), each run already carrying its text and marks, and
    // builds the frame's words and reshapes in paint from those runs; there
    // is no StyledText object or merged highlight list to retain. The
    // gpui::test that two copies of one document keep two layouts needs
    // TestAppContext.
    ResolvePresentation();
    if (!state.IsValid()) {
        uint32_t kind = (uint32_t)HashClickId(
            html ? StrL("TextViewStateHtml") : StrL("TextViewStateMarkdown"));
        uint32_t key = KeyedKey(KeyedName(cx, source), kind);
        state = cx->win ? KeyedEntity<TextViewState>(cx, key)
                        : EntityNewState<TextViewState>(cx->app);
        if (TextViewState* managed = state.Get(cx)) {
            if (!managed->self.IsValid()) managed->self = state.id;
            bool sameAllocation = managed->elementTextPtr == source.s &&
                                  managed->elementTextLen == len(source) &&
                                  len(managed->text) == len(source);
            if (!sameAllocation && !base::StrEq(managed->text, source)) {
                if (cx->win && cx->win->sel &&
                    cx->win->sel->selectAllOwner == managed->self) {
                    WindowSelectionClear(cx->win);
                }
                StrFree(managed->text);
                managed->text = StrDup(source);
                managed->revision++;
                managed->selectionRevision++;
                managed->updateRevision++;
                managed->fullUpdateRevision = managed->updateRevision;
            }
            managed->elementTextPtr = source.s;
            managed->elementTextLen = len(source);
            managed->format =
                html ? TextViewFormat::Html : TextViewFormat::Markdown;
        }
    }
    TextViewState* managed = state.Get(cx);
    if (managed) {
        source = managed->text;
        html = managed->format == TextViewFormat::Html;
        hitTestable = managed->hitTestable && !html;
        if (inheritedBuilder) inheritedBuilder->hitTestable = hitTestable;
        managed->selectable = selectable;
        managed->onTaskToggle = onTaskToggle;
        managed->onLinkHover = onLinkHover;
        if (onSelectionChange.IsValid() && cx->win) {
            if (managed->selectionReportWindow != cx->win) {
                managed->selectionReportWindow = cx->win;
                managed->selectionReportAttached = false;
                managed->reportedSelection = false;
            }
            managed->onSelectionChange = onSelectionChange;
            cx->win->paint.textViewSelectionReports.Append(a, state.id);
        } else if (managed->onSelectionChange.IsValid()) {
            managed->onSelectionChange = {};
            managed->selectionReportWindow = nullptr;
            managed->selectionReportAttached = false;
            managed->reportedSelection = false;
        }
        VecClear(managed->taskToggles);
        managed->selectionFormat = selFormat;
        managed->scrollable = scrollable;
        managed->maxLines = scrollable ? -1 : maxLines;
        if (motionSet) {
            managed->motion = motion;
            if (motion.streamFadeMs <= 0) {
                managed->streamFadePending = false;
                managed->streamFadeReplace = false;
                VecClear(managed->fadeSegments);
            }
        } else {
            motion = managed->motion;
        }
        // A style that moved — a theme change, most often — invalidates the
        // selection layout the last frame published.
        if (!inheritedBuilder) {
            if (!managed->textViewStyle.Equals(textViewStyle)) {
                managed->selectionRevision++;
            }
            managed->textViewStyle = textViewStyle;
        }
    }

    BaseTextViewStatePush(cx->app, state.id);
    // A state renders the parse that landed last. One that has none for its
    // text yet, or whose parser changed, starts one here: at once when it is
    // small, and otherwise in the background with copied registrations while
    // the last document stays up. A state-less caller parses through the cache.
    MdNode* doc = nullptr;
    if (managed) {
        uint64_t fingerprint =
            html ? 0 : markdownExtensions.ParserFingerprint();
        bool stale = !managed->parsed ||
                     managed->parsed->fingerprint != fingerprint ||
                     managed->committedRevision != managed->updateRevision;
        if (stale) {
            if (managed->parserFingerprint != fingerprint) {
                // A new parser parses everything again.
                managed->fullUpdateRevision = ++managed->updateRevision;
            }
        }
        // Refresh captures even when the parser shape is unchanged. The
        // next text update uses the current registrations, as Rust does.
        managed->StartParse(cx->app, cx->win, &markdownExtensions, !cx->win);
        doc = managed->parsed ? managed->parsed->doc : nullptr;
    } else {
        doc = MdParseCached(cx, a, source, html,
                            html ? nullptr : &markdownExtensions);
    }
    if (!doc) {
        doc = ArenaNew<MdNode>(a);
        doc->kind = MdKind::Doc;
    }
    rangeHighlights = nullptr;
    revealTarget = nullptr;
    revealOut = nullptr;
    revealBounceOffset = nullptr;
    blockDepth = 0;
    streamFades = nullptr;
    nStreamFades = 0;
    if (managed) {
        double now = MotionNow(cx);
        rangeHighlights = managed->rangeHighlights;
        RevealFrame(managed);
        StreamFadeRange* fades = nullptr;
        nStreamFades = managed->StreamFadeFrame(a, now, &fades, cx->app);
        streamFades = fades;
        // A streamed fade repaints at about 30 fps on a timer, not at the
        // display's refresh rate; the frame the tick paints arms the next
        // one.
        if (nStreamFades > 0 && !managed->fadeTick) {
            managed->fadeTick =
                WindowSetTimeout(cx->win, kStreamFadeTickMs,
                                 ListenTo(state, &TextViewState::OnFadeTick));
        }
    }
    // `.text_color(text_view_style.foreground())` on the root: every block
    // below names no colour of its own, so this is what they inherit.
    El* root = Root();
    tooltipRendering = root;
    if (inheritedBuilder) inheritedBuilder->tooltipRendering = root;
    // Defer palette-dependent rendering until ancestors have supplied their
    // color. In particular, do not invoke the default highlighter on an
    // inverted surface before layout has resolved it.
    TextViewVirtualFrame* virtualFrame = nullptr;
    El* virtualList = nullptr;
    const WindowSelection* selection = cx->win ? cx->win->sel : nullptr;
    // Keep geometry for a partial selection until its offscreen projection
    // can address all intervening blocks by source position.
    bool partialSelection =
        selectable && selection && !selection->selectAllOwner.IsValid() &&
        (selection->gesture.selecting || WindowSelectionHas(cx->win) ||
         (managed && (selection->pendingReflow.owner == managed->self ||
                      selection->pendingReflow.cursorOwner == managed->self)));
    const TextSelectionReflow* reflow =
        cx->win ? cx->win->paint.selectionReflow : nullptr;
    bool dragging = selection && selection->gesture.selecting;
    // CaptureSelectionCopy only keeps a projection if all selected hits
    // belong to that document. Other views can keep their virtual layout
    // until the gesture reaches them.
    bool localSelection =
        selection && reflow && reflow->owner.IsValid() &&
        reflow->deferredGesture == TextSelectionDeferredGesture::None &&
        !reflow->cursorOwner.IsValid() &&
        (selection->copyProjection.owner == reflow->owner ||
         (dragging && selection->anchor == selection->cursor));
    bool unrelatedView =
        managed && localSelection && reflow->owner != managed->self;
    bool projectSelection =
        managed && localSelection && reflow->owner == managed->self &&
        (!selection->unitHeld ||
         (reflow->unit[0].block >= 0 && reflow->unit[1].block >= 0)) &&
        reflow->replacement == managed->fullUpdateRevision &&
        reflow->endpoints[0].block >= 0 && reflow->endpoints[1].block >= 0;
    if (scrollable &&
        (!partialSelection || projectSelection || unrelatedView) &&
        !inheritedBuilder && cx->win && managed) {
        virtualList = VirtualBlocks(
            managed, doc, TextViewScrollKey(state),
            ListenTo(state, &TextViewState::OnScroll), &virtualFrame,
            dragging && projectSelection && !reflow->virtualDrag ? reflow
                                                                 : nullptr);
        if (virtualFrame) virtualFrame->projectSelection = projectSelection;
    }
    El* element =
        inheritedBuilder || virtualList ? root : Blocks(root, doc, 0, false);
    if (!virtualList) ApplyDocumentInset(this, root);
    BaseTextViewStatePop(cx->app);

    // max_lines is fit-content only: cap at body-text leading, keep the full
    // subtree laid out underneath, then let paint snap the mask to a whole
    // Inline boundary. A zero count intentionally produces an empty box.
    if (!scrollable && maxLines >= 0) {
        float cap = FontLen(cx, baseFont * LineMult()) * (float)maxLines;
        element->LineClamp(
            cap, state.IsValid() ? ListenTo(state, &TextViewState::OnLineClamp)
                                 : Listener{});
    }

    El* scrollBox = nullptr;
    if (scrollable && cx->win && managed) {
        uint32_t key = TextViewScrollKey(state);
        Listener onScroll = ListenTo(state, &TextViewState::OnScroll);
        // The integrated bar paints after the document and shares its
        // scroll offset, including when ScrollBounce shifts the content.
        scrollBox = virtualList ? virtualList
                                : Scrollbar::New(cx)
                                      ->FlexCol()
                                      ->W(kFill)
                                      ->H(kFill)
                                      ->ScrollY(managed->scrollY)
                                      ->ScrollId((int)key)
                                      ->OnScroll(onScroll)
                                      ->Child(element);
        // The document lays out only the lines it drew, so taffy's overflow
        // rect is not this box's scroll extent: layout must not clamp its
        // offset to it.
        if (cx->win) LayoutMarkOwnScrollExtent(&cx->win->paint, scrollBox);
        element = scrollBox;
        Entity<ScrollBounceMetrics> met =
            ScrollBounceMetricsEntity(cx, StrL("text-view-bounce"), true);
        ScrollBounceMetrics* m = met.Get(cx);
        if (m) {
            m->offset = managed->scrollY;
            revealBounceOffset = &m->offset;
            if (virtualFrame) virtualFrame->bounceOffset = &m->offset;
            element =
                ScrollBounce::New(cx, StrL("text-view-bounce"),
                                  PositiveScrollHandle(&m->slot), scrollBox)
                    ->Measure(&m->slot)
                    ->OnScroll(onScroll)
                    ->IntoEl();
            // The scroll box was the sized child. The bounce takes that
            // place, and the box fills it so the document still overflows.
            element->FlexCol()->W(kFill)->H(kFill)->MinH(0);
        }
    }
    if (outerStyleFields) {
        element->Refine(outerStyle, outerStyleFields);
    }
    if (hasHoverCursor) {
        element->Cursor(hoverCursor);
        element->textHoverCursor = true;
    }
    if (selectable && state.IsValid()) {
        TextViewInitKeys();
        int focus = HashClickId(
            StrDup(a, fmt("text-view-%d-%u", state.id.index, state.id.gen)));
        Listener onAction = ListenTo(state, &TextViewState::OnAction);
        element->KeyContext(StrL("TextView"))
            ->FocusId(focus)
            // A focus handle is not a tab stop of its own.
            ->TabStop(false)
            ->FocusOnPress()
            ->OnAction(input::Copy(), onAction)
            ->OnAction(input::SelectAll(), onAction);
    }
    // Reveal measures the scroll box. On the bounce, that is the child:
    // the wrapper's content height is the viewport, not the document.
    El* revealed = scrollBox ? scrollBox : element;
    revealed = RevealReportView(revealed, managed);
    if (!virtualFrame) {
        revealed->lifecycle = ArenaNew<ElLifecycle>(a);
        if (revealTarget)
            revealed->lifecycle->afterLayout = &TextView::RevealArranged;
        revealed->lifecycle->afterPaint = &TextView::RevealPainted;
        revealed->lifecycle->user = this;
    }
    if (inheritedBuilder) {
        inheritedBuilder->state = state;
        inheritedBuilder->textViewStyle = textViewStyle;
        revealed->lifecycle->prepareStyle = &TextView::PrepareInheritedColor;
        revealed->lifecycle->user = inheritedBuilder;
    }
    element->Role(AccessibilityRole::Document);
    if (managed) {
        if (!element->lifecycle) element->lifecycle = ArenaNew<ElLifecycle>(a);
        // A press on a link keeps focus on the text, for selection and copy.
        element->lifecycle->pressFocusInside = selectable;
        if (hitTestable) {
            element->SelectionOwner(state.id);
            element->lifecycle->textSourceRevision = managed->renderedRevision;
        }
        auto* access = ArenaNew<TextViewAccessibilitySource>(a);
        *access = {managed, cx->win};
        element->lifecycle->accessibilityDocument = &TextViewAccessibility;
        element->lifecycle->accessibilityDocumentData = access;
    }
    return element;
}

// text_view.rs text_view_root: shared by rendering and measurement, so a style
// that reaches one reaches the other.
El* TextView::Root() const {
    El* root = Div(a)->FlexCol();
    if (bodyLine > 0) root->LineHeight(bodyLine);
    if (LayoutIsRtl(cx->app)) root->TextRight();
    if (textViewStyle.foreground.a) {
        root->Fg(textViewStyle.foreground);
    }
    return root;
}

// measurement.rs measure_layout. Rust answers the parse error of a source that
// cannot be parsed; the parse here always makes a document.
Size TextView::Measure(float width) const {
    TextView base = *this;
    if (TextViewState* managed = state.Get(cx)) {
        base.source = managed->text;
        base.html = managed->format == TextViewFormat::Html;
    }
    // The document is laid out apart from the state a live view renders with.
    base.state = {};
    base.ResolvePresentation();
    MdNode* doc = MdParseCached(cx, a, base.source, base.html,
                                base.html ? nullptr : &base.markdownExtensions);
    // Keep padding, borders and typography; replace the outer sizing with the
    // measured box.
    base.outerStyleFields &=
        ~(uint32_t)(StyleFieldWidth | StyleFieldHeight | StyleFieldMinWidth |
                    StyleFieldMinHeight | StyleFieldMaxWidth |
                    StyleFieldMaxHeight);
    width = std::max(width, 0.f);
    MeasurementSink sink;
    base.measure = &sink;
    Size measured = {};
    // Custom blocks learn whether they are empty during layout; lay out once
    // more if a gap changed.
    for (int pass = 0; pass < 2; pass++) {
        sink.changed = false;
        TextView* view = ArenaNew<TextView>(a);
        *view = base;
        El* root = view->Root();
        if (doc) view->Blocks(root, doc, 0, false);
        ApplyDocumentInset(view, root);
        if (view->outerStyleFields)
            root->Refine(view->outerStyle, view->outerStyleFields);
        root->W(width);
        measured =
            MeasureElAtWidth(cx->win ? &cx->win->paint : nullptr, root, width);
        if (!sink.changed) break;
    }
    VecReset(sink.blocks);
    return measured;
}

// ─── builder ──────────────────────────────────────────────────────────────

TextView* TextView::New(Ctx* cx, Str source) {
    Arena* a = cx->a;
    TextView* t = ArenaNew<TextView>(a);
    t->a = a;
    t->cx = cx;
    t->source = source;
    t->renderIntoEl = [](TextView* view) { return view->IntoEl(); };
    // Left unresolved: IntoEl picks the caller's style, the application's
    // defaults or the Base palette, in that order.
    t->textViewStyle = TextViewStyle::Default();
    return t;
}

Text Text::FromStr(Str value) {
    Text out;
    out.string = value;
    return out;
}

Text Text::FromView(TextView* value) {
    Text out;
    out.view = value;
    return out;
}

Text Text::Style(const TextViewStyle& style) const {
    Text out = *this;
    if (out.view) {
        out.view->Style(style);
    }
    return out;
}

Str Text::GetText(const App* app) const {
    if (!view) {
        return string;
    }
    if (view->state.IsValid()) {
        if (TextViewState* managed = view->state.Get((App*)app)) {
            return managed->Source();
        }
    }
    return view->source;
}

El* Text::IntoEl(Ctx* cx) const {
    if (view && view->renderIntoEl) return view->renderIntoEl(view);
    return TextEl(cx->a, string);
}

TextView* MarkdownView(Ctx* cx, Str source) {
    return TextView::New(cx, source);
}

TextView* HtmlView(Ctx* cx, Str source) {
    return TextView::NewHtml(cx, source);
}

TextView* TextView::NewHtml(Ctx* cx, Str source) {
    TextView* t = TextView::New(cx, source);
    t->html = true;
    return t;
}

TextView* TextView::New(Ctx* cx, Entity<TextViewState> managed) {
    TextView* t = TextView::New(cx, Str{});
    t->state = managed;
    return t;
}

TextView* TextView::TableActions(TableActionsFn fn, void* data) {
    tableActions = fn;
    tableActionsData = data;
    return this;
}

TextView* TextView::ImageSource(ImageSourceFn fn, void* data) {
    imageSource = fn;
    imageSourceData = data;
    return this;
}

TextView* TextView::CodeBlockActions(CodeBlockActionsFn fn, void* data) {
    codeActions = fn;
    codeActionsData = data;
    return this;
}

TextView* TextView::Plugin(Str name, MdPluginParseFn parse,
                           MdPluginRenderFn render, void* data) {
    if (!parse || !render) {
        return this;
    }
    plugins.Append(a, MdPlugin{name, parse, render, data});
    return this;
}

static void RevealFootnote(TextViewState* state, Ctx* cx, const ClickEvent*,
                           int64_t rawHref) {
    auto* target = MdFindFootnoteTarget(state->ParsedDocument(),
                                        Str((const char*)(intptr_t)rawHref));
    Span range;
    if (target && state->RenderedText()
                      .RangeForSource(target->source, &range)) {
        state->RevealRange({range.start, range.start}, cx->app, cx->win);
    }
}

// Keeps the link targets of two documents under one element id apart.
uint32_t TextView::LinkTargetKey() const {
    if (state.IsValid()) {
        return IdFoldName(state.id.gen, fmt("%d", state.id.index));
    }
    return IdFoldName(0, source);
}

void TextView::BindViewLink(El* element, Str href, bool textLink) {
    if (len(href) == 0) return;
    element->Cursor(CursorKind::Pointer);
    TextViewState* managed = state.Get(cx);
    if (managed && MdFindFootnoteTarget(managed->ParsedDocument(), href)) {
        element->OnClick(ListenTo(state, &RevealFootnote, (int64_t)href.s));
    } else if (onLink.IsValid()) {
        element->OnClick(LinkListener(href));
    } else {
        element->OnClick(MkFunc0(MdOpenHref, href.s));
    }
    Rgba hover = textViewStyle.LinkHover();
    bool hoverEnabled =
        textLink && cx->win && !RgbaEq(textViewStyle.link, hover);
    if (!hoverEnabled && !linkTooltip && !onLinkHover.IsValid()) return;
    if (!element->lifecycle) element->lifecycle = ArenaNew<ElLifecycle>(a);
    if (hoverEnabled) {
        element->lifecycle->linkHoverColor = hover;
        element->lifecycle->linkHoverId = ++cx->win->paint.nextTextLinkHoverId;
    }
    if (linkTooltip) {
        auto* target = ArenaNew<LinkTooltipTarget>(a);
        *target = {href, linkTooltip, linkTooltipData, cx->self,
                   tooltipRendering};
        element->lifecycle->linkTooltip = target;
    }
    if (onLinkHover.IsValid()) {
        element->lifecycle->linkHoverUrl = href;
        element->lifecycle->linkHoverOwner = state.id;
    }
}

void TextView::BindLinkedImage(El* image, Str href) {
    if (len(href) == 0) return;
    BindViewLink(image, href);
    // Paragraphs and inline flows use the same image element. The default
    // opens on primary and middle clicks, while a custom callback also
    // receives a right click with its original button.
    image
        ->PathClick(StrDup(a, fmt("linked-image-%d-%u-%d", state.id.index,
                                  state.id.gen, nextLinkedImage++)))
        ->StopClick()
        ->AuxiliaryClick(onLink.IsValid());
}

TextView* TextView::LinkTooltip(LinkTooltipFn build, void* data) {
    linkTooltip = build;
    linkTooltipData = data;
    return this;
}

TextView* TextView::Link(TextViewLinkFn hook, void* data) {
    linkHook = hook;
    linkHookData = data;
    return this;
}

TextView* TextView::OnLink(Listener fn) {
    onLink = fn;
    onLinkContext = 0;
    onLinkHasContext = false;
    return this;
}

TextView* TextView::OnLinkHover(Listener fn) {
    onLinkHover = fn;
    return this;
}

static void ReportLinkHover(TextViewState* state, Window* win, Str url) {
    if (!state || !state->onLinkHover.IsValid() || !win) return;
    TextViewLinkHoverEvent ev;
    ev.url = url;
    ListenerCall(win->app, win, state->onLinkHover, &ev);
}

void TextViewReportLinkHover(Window* win) {
    if (!win) return;
    EntityId owner = {};
    Str url = {};
    if (win->pointerInWindow && !win->lastInputKeyboard) {
        const HitRect* hit = HitTestRect(&win->paint, win->mouseX, win->mouseY);
        if (hit && hit->linkHoverOwner.IsValid() && len(hit->linkHoverUrl)) {
            owner = hit->linkHoverOwner;
            url = hit->linkHoverUrl;
        }
    }
    TextViewState* previous =
        (TextViewState*)EntityGet(win->app, win->linkHoverView);
    if (previous && previous->linkHoverHave && win->linkHoverView == owner &&
        StrEq(previous->linkHoverReported, url)) {
        return;
    }
    if (previous && previous->linkHoverHave && win->linkHoverView != owner) {
        ReportLinkHover(previous, win, {});
        StrFree(previous->linkHoverReported);
        previous->linkHoverReported = {};
        previous->linkHoverHave = false;
    }
    TextViewState* next = (TextViewState*)EntityGet(win->app, owner);
    if (!next || !next->onLinkHover.IsValid() || len(url) == 0) {
        win->linkHoverView = {};
        return;
    }
    if (next->linkHoverHave && StrEq(next->linkHoverReported, url)) {
        win->linkHoverView = owner;
        return;
    }
    ReportLinkHover(next, win, url);
    StrFree(next->linkHoverReported);
    next->linkHoverReported = StrDup(url);
    next->linkHoverHave = true;
    win->linkHoverView = owner;
}

TextView* TextView::OnTaskToggle(Listener fn) {
    onTaskToggle = fn;
    return this;
}

TextView* TextView::OnSelectionChange(Listener fn) {
    onSelectionChange = fn;
    return this;
}

void TextViewState::OnTaskClick(TextViewState* self, Ctx* cx, const ClickEvent*,
                                int64_t arg) {
    if (!self || !cx) {
        return;
    }
    int ix = (int)arg;
    if (ix < 0 || ix >= len(self->taskToggles)) {
        return;
    }
    TaskToggleEvent ev = self->taskToggles[ix];
    // TextSelection::end, then cx.stop_propagation(), then the handler.
    TextSelection::End(cx->win, cx->app);
    WindowStopPropagation(cx);
    if (self->onTaskToggle.IsValid()) {
        ListenerCall(cx->app, cx->win, self->onTaskToggle, &ev);
    }
}

TextView* TextView::OnLinkWithContext(Listener fn, int64_t context) {
    onLink = fn;
    onLinkContext = context;
    onLinkHasContext = true;
    return this;
}

TextView* TextView::Font(float px) {
    baseFont = px;
    return this;
}

TextView* TextView::HeadingFont(float px) {
    headingFont = px;
    return this;
}

TextView* TextView::Style(const TextViewStyle& value) {
    textViewStyle = value;
    textViewStyleSet = true;
    paragraphGap = value.paragraphGap;
    return this;
}

TextView* TextView::InlineCodeStyle(const gpui::Style& style, uint32_t fields) {
    uint32_t kept = fields;
    inlineCodeStyle = NormalizeInlineCodeStyle(style, &kept);
    inlineCodeStyleFields = kept;
    inlineCodeStyleSet = true;
    return this;
}

TextView* TextView::ListStyle(const gpui::Style& style, uint32_t fields) {
    listStyle = style;
    listStyleFields = fields;
    listStyleSet = true;
    return this;
}

TextView* TextView::BlockquoteStyle(const gpui::Style& style, uint32_t fields) {
    blockquoteStyle = style;
    blockquoteStyleFields = fields;
    blockquoteStyleSet = true;
    return this;
}

TextView* TextView::CodeBlockHighlighter(CodeBlockHighlighterFn fn,
                                         void* data) {
    codeHighlighter = fn;
    codeHighlighterData = data;
    return this;
}

TextView* TextView::Refine(const gpui::Style& value, uint32_t fields) {
    StyleApplyFields(&outerStyle, value, fields);
    outerStyleFields |= fields;
    return this;
}

TextView* TextView::Selectable(bool on) {
    selectable = on;
    return this;
}
TextView* TextView::Cursor(CursorKind kind) {
    hoverCursor = kind;
    hasHoverCursor = true;
    return this;
}

TextView* TextView::SelFormat(gpui::SelectionFormat fmt) {
    selFormat = fmt;
    return this;
}

TextView* TextView::TableColumnWidth(float px) {
    tableColW = px;
    return this;
}

TextView* TextView::TableScroll(bool on) {
    tableScroll = on;
    return this;
}

TextView* TextView::CodeBlockScroll(bool on) {
    codeBlockScroll = on;
    return this;
}

TextView* TextView::BodyLineHeight(float mult) {
    bodyLine = mult > 0 ? mult : 0;
    return this;
}

TextView* TextView::DecimalLists(bool on) {
    decimalLists = on;
    return this;
}

float TextView::LineMult() const {
    return bodyLine > 0 ? bodyLine : kLineHeight;
}

TextView* TextView::ContentInset(gpui::Edges pad, float maxW) {
    contentPad = pad;
    contentMaxW = maxW;
    return this;
}

TextView* TextView::Scrollable(bool on) {
    scrollable = on;
    return this;
}

TextView* TextView::MaxLines(int count) {
    maxLines = count >= 0 ? count : 0;
    return this;
}

TextView* TextView::ParagraphGap(float px) {
    paragraphGap = px;
    textViewStyle.paragraphGap = px;
    return this;
}

TextView* TextView::MarkdownExtensionsSet(
    const MarkdownExtensions& extensions) {
    markdownExtensions.enableMdx = extensions.enableMdx;
    markdownExtensions.disableRawHtml = extensions.disableRawHtml;
    markdownExtensions.revision = extensions.revision;
    for (int i = 0; i < len(extensions.blockParsers); i++) {
        markdownExtensions.blockParsers.Append(a, extensions.blockParsers[i]);
    }
    for (int i = 0; i < len(extensions.blockRenderers); i++) {
        markdownExtensions.blockRenderers
            .Append(a, extensions.blockRenderers[i]);
    }
    for (int i = 0; i < len(extensions.inlineParsers); i++) {
        markdownExtensions.inlineParsers.Append(a, extensions.inlineParsers[i]);
    }
    for (int i = 0; i < len(extensions.inlineRenderers); i++) {
        markdownExtensions.inlineRenderers
            .Append(a, extensions.inlineRenderers[i]);
    }
    for (int i = 0; i < len(extensions.blockSurfaces); i++) {
        markdownExtensions.blockSurfaces.Append(a, extensions.blockSurfaces[i]);
    }
    return this;
}

TextView* TextView::MarkdownRawHtml(bool enabled) {
    markdownExtensions.RawHtml(enabled);
    return this;
}

TextView* TextView::MarkdownBlockParser(MarkdownBlockParserFn parser,
                                        void* data) {
    markdownExtensions.BlockParser(a, parser, data);
    return this;
}

TextView* TextView::MarkdownBlockRenderer(Str name,
                                          MarkdownBlockRenderFn renderer,
                                          void* data) {
    markdownExtensions.BlockRenderer(a, name, renderer, data);
    return this;
}

TextView* TextView::Plugin(const MarkdownPlugin& plugin) {
    markdownExtensions.Plugin(a, plugin);
    return this;
}

TextView* TextView::Plugin(const TextViewPlugin& plugin) {
    return plugin.Setup(this);
}

TextView* TextView::OnReveal(Listener fn) {
    onReveal = fn;
    return this;
}

TextView* TextView::Motion(TextViewMotion value) {
    motion = value;
    motionSet = true;
    return this;
}

// compat.rs STREAM_FADE / STREAM_FADE_STAGGER: how long a word of streamed
// text takes to reach full color, and how much later each further word of
// the same chunk starts. Measured from claude.ai: ~6 words every ~100 ms,
// transparent to solid in ~250-300 ms.
static const float kStreamFadeMs = 280.f;
static const float kStreamFadeStaggerMs = 10.f;

TextView* TextView::StreamFade(bool value) {
    return Motion(value ? TextViewMotion{}
                              .WithStreamFade(kStreamFadeMs)
                              .WithStreamFadeStagger(kStreamFadeStaggerMs)
                              .WithStreamFadeEasing(Easing::EaseOut())
                        : TextViewMotion{});
}

} // namespace gpui
