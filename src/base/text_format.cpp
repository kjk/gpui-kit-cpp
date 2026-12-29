#include "base/text_format.h"

#include "html5ever/html5ever.h"

namespace gpui {

using namespace base;

static bool HtmlSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static int HtmlCommentEnd(Str source, int at) {
    int end = StrFind(Str(source.s + at + 4, len(source) - at - 4), "-->");
    return end < 0 ? len(source) : at + 4 + end + 3;
}

static bool HtmlTagNameEnd(char c) {
    return HtmlSpace(c) || c == '/' || c == '>';
}

// html5minify's optional paragraph end, using the next significant token
// in this source-pass minifier.
static int HtmlParagraphEndOmission(Str source, int at, bool preserveComments) {
    while (at < len(source)) {
        if (HtmlSpace(source.s[at])) {
            ++at;
        } else if (!preserveComments &&
                   StrStartsWith(Str(source.s + at, len(source) - at),
                                 "<!--")) {
            at = HtmlCommentEnd(source, at);
        } else {
            break;
        }
    }
    if (at == len(source)) return at;
    if (source.s[at] != '<') return -1;
    // The next end tag is the parent closing. Keep </p> when that parent
    // is one the parser closes a paragraph out of, including a custom
    // element. Any other parent still omits it.
    if (at + 1 < len(source) && source.s[at + 1] == '/') {
        int nameAt = at + 2;
        int nameEnd = nameAt;
        while (nameEnd < len(source) && !HtmlTagNameEnd(source.s[nameEnd])) {
            nameEnd++;
        }
        Str parent(source.s + nameAt, nameEnd - nameAt);
        if (len(parent) <= 0 || StrContains(parent, StrL("-"))) return -1;
        if (StrEqI(parent, "a") || StrEqI(parent, "audio") ||
            StrEqI(parent, "del") || StrEqI(parent, "ins") ||
            StrEqI(parent, "map") || StrEqI(parent, "noscript") ||
            StrEqI(parent, "video")) {
            return -1;
        }
        return at;
    }
    int start = at + 1;
    int end = start;
    while (end < len(source) && !HtmlTagNameEnd(source.s[end])) ++end;
    Str name(source.s + start, end - start);
    static const char* const blocks[] = {
        "address", "article", "aside", "blockquote", "div", "dl", "fieldset",
        "footer",  "form",    "h1",    "h2",         "h3",  "h4", "h5",
        "h6",      "header",  "hr",    "menu",       "nav", "ol", "p",
        "pre",     "section", "table", "ul",
    };
    for (const char* block : blocks) {
        if (StrEqI(name, block)) return at;
    }
    return -1;
}

// Whitespace, and comments this minifier drops, are not content for an
// end-tag rule. A kept comment is.
static int HtmlSkipInsignificant(Str source, int at, bool preserveComments) {
    while (at < len(source)) {
        if (HtmlSpace(source.s[at])) {
            ++at;
        } else if (!preserveComments &&
                   StrStartsWith(Str(source.s + at, len(source) - at),
                                 "<!--")) {
            at = HtmlCommentEnd(source, at);
        } else {
            break;
        }
    }
    return at;
}

// What the output keeps after an element, for its end tag rule.
enum class HtmlFollowedBy {
    Nothing,
    Element,
    Content
};

static HtmlFollowedBy HtmlFollowedByAt(Str source, int at,
                                       bool preserveComments, Str* element) {
    at = HtmlSkipInsignificant(source, at, preserveComments);
    if (at >= len(source)) return HtmlFollowedBy::Nothing;
    if (source.s[at] != '<') return HtmlFollowedBy::Content;
    if (StrStartsWith(Str(source.s + at, len(source) - at), "<!--")) {
        return HtmlFollowedBy::Content;
    }
    if (at + 1 < len(source) &&
        (source.s[at + 1] == '/' || source.s[at + 1] == '!')) {
        // A following end tag is the parent closing. In the parsed tree
        // that is no sibling, which is when these ends may be omitted.
        return source.s[at + 1] == '/' ? HtmlFollowedBy::Nothing
                                       : HtmlFollowedBy::Content;
    }
    int start = at + 1;
    int end = start;
    while (end < len(source) && !HtmlTagNameEnd(source.s[end])) ++end;
    if (element) *element = Str(source.s + start, end - start);
    return HtmlFollowedBy::Element;
}

// html5minify end_tag_may_be_omitted. The spec allows omission only in the
// situations each element lists; dropping the tag when anything else follows
// moves that content inside the element.
static bool HtmlEndTagMayBeOmitted(Str name, Str source, int after,
                                   bool preserveComments) {
    if (StrEqI(name, "basefont") || StrEqI(name, "frame") ||
        StrEqI(name, "isindex")) {
        return true;
    }
    if (StrEqI(name, "colgroup")) {
        // Omitted only when the colgroup is not immediately followed by a
        // space character or a comment.
        if (after >= len(source)) return true;
        if (StrStartsWith(Str(source.s + after, len(source) - after), "<!--")) {
            return !preserveComments;
        }
        return source.s[after] != ' ';
    }
    Str nextName = {};
    HtmlFollowedBy next =
        HtmlFollowedByAt(source, after, preserveComments, &nextName);
    if (next == HtmlFollowedBy::Content) return false;
    bool none = next == HtmlFollowedBy::Nothing;
    if (StrEqI(name, "li")) return none || StrEqI(nextName, "li");
    if (StrEqI(name, "dt")) {
        return !none && (StrEqI(nextName, "dt") || StrEqI(nextName, "dd"));
    }
    if (StrEqI(name, "dd")) {
        return none || StrEqI(nextName, "dd") || StrEqI(nextName, "dt");
    }
    if (StrEqI(name, "option")) {
        return none || StrEqI(nextName, "option") ||
               StrEqI(nextName, "optgroup");
    }
    if (StrEqI(name, "td") || StrEqI(name, "th")) {
        return none || StrEqI(nextName, "td") || StrEqI(nextName, "th");
    }
    if (StrEqI(name, "tr")) return none || StrEqI(nextName, "tr");
    if (StrEqI(name, "thead")) {
        return !none &&
               (StrEqI(nextName, "tbody") || StrEqI(nextName, "tfoot"));
    }
    if (StrEqI(name, "tbody")) {
        return none || StrEqI(nextName, "tbody") || StrEqI(nextName, "tfoot");
    }
    if (StrEqI(name, "tfoot")) return none;
    return false;
}

Minifier& Minifier::OmitDoctype(bool value) {
    omitDoctype = value;
    return *this;
}

Minifier& Minifier::CollapseWhitespace(bool value) {
    collapseWhitespace = value;
    return *this;
}

Minifier& Minifier::PreserveComments(bool value) {
    preserveComments = value;
    return *this;
}

// One character of a whitespace-collapsing copy: with `collapse`, a run of
// HTML spaces becomes one ' ' (none when `whitespace` says one was just
// written). Returns whether the copy now ends in collapsed whitespace.
static bool CollapseSpace(char* out, int* n, char c, bool collapse,
                          bool whitespace) {
    if (collapse && HtmlSpace(c)) {
        if (!whitespace) out[(*n)++] = ' ';
        return true;
    }
    out[(*n)++] = c;
    return false;
}

Str Minifier::WriteCollapseWhitespace(Arena* a, Str source) {
    if (!a || len(source) <= 0) return {};
    char* out = (char*)Alloc(a, len(source) + 1);
    if (!out) return {};
    int n = 0;
    bool whitespace = precedingWhitespace;
    for (int i = 0; i < len(source); i++) {
        whitespace = CollapseSpace(out, &n, source.s[i], true, whitespace);
    }
    precedingWhitespace = whitespace;
    out[n] = 0;
    return Str(out, n);
}

static void WriteMinifiedHtmlAttribute(StrBuilder& out, Arena* a,
                                       const html5ever::Attribute* attr,
                                       bool collapseWhitespace) {
    out.AppendChar(' ');
    out.Append(html5ever::AttributeName(a, attr));
    Str value = html5ever::AttributeValue(a, attr);
    if (collapseWhitespace) {
        int first = 0;
        int end = len(value);
        while (first < end && HtmlSpace(value.s[first])) ++first;
        while (end > first && HtmlSpace(value.s[end - 1])) --end;
        value = Str(value.s ? value.s + first : nullptr, end - first);
    }
    if (!len(value)) return;
    bool unquoted = true;
    bool hasDoubleQuote = false;
    for (int i = 0; i < len(value); ++i) {
        char c = value.s[i];
        hasDoubleQuote |= c == '"';
        unquoted &= c != '=' && c != '"' && c != '\'' && !HtmlSpace(c);
    }
    char quote = unquoted ? 0 : hasDoubleQuote ? '\'' : '"';
    out.AppendChar('=');
    if (quote) out.AppendChar(quote);
    bool whitespace = false;
    for (int i = 0; i < len(value); ++i) {
        char c = value.s[i];
        if (collapseWhitespace && HtmlSpace(c)) {
            if (!whitespace) out.AppendChar(' ');
            whitespace = true;
            continue;
        }
        whitespace = false;
        if (c == '<')
            out.Append(StrL("&lt;"));
        else if (c == '>')
            out.Append(StrL("&gt;"));
        else if (c == '&')
            out.Append(StrL("&#38;"));
        else if (c == quote)
            out.Append(c == '\'' ? StrL("&#39;") : StrL("&quot;"));
        else
            out.AppendChar(c);
    }
    if (quote) out.AppendChar(quote);
}

static bool WriteMinifiedHtmlStartTag(StrBuilder& out, Arena* scratch, Str tag,
                                      bool collapseWhitespace) {
    if (!scratch) return false;
    scratch->Reset();
    html5ever::Token start;
    html5ever::Tokenize(
        scratch, tag,
        [](void* data, const html5ever::Token* token) {
            if (token->kind == html5ever::TokenKind::StartTag)
                *(html5ever::Token*)data = *token;
        },
        &start);
    const auto* attr = html5ever::TokenAttrs(scratch, &start);
    if (!attr) return false;
    out.AppendChar('<');
    out.Append(html5ever::TokenName(scratch, &start));
    for (; attr; attr = html5ever::AttributeNext(scratch, attr))
        WriteMinifiedHtmlAttribute(out, scratch, attr, collapseWhitespace);
    if (start.selfClosing) out.Append(StrL(" /"));
    out.AppendChar('>');
    return true;
}

// crates/base/src/text/format/html5minify. Minification stays a source pass:
// serializing a DOM would insert html/head/body and normalize malformed input.
Str Minifier::Minify(Arena* a, Str source) {
    if (!a || len(source) <= 0) return {};
    StrBuilder out(a);
    if (!out.Reserve(len(source))) return {};
    Arena* scratch = nullptr;
    int at = 0;
    bool whitespace = precedingWhitespace;
    Str raw = {};
    while (at < len(source)) {
        if (StrStartsWithI(Str(source.s + at, len(source) - at), "<!--")) {
            int end = HtmlCommentEnd(source, at);
            if (preserveComments) {
                out.Append(Str(source.s + at, end - at));
                whitespace = false;
            }
            at = end;
            continue;
        }
        if (omitDoctype &&
            StrStartsWithI(Str(source.s + at, len(source) - at), "<!doctype")) {
            while (at < len(source) && source.s[at] != '>') at++;
            if (at < len(source)) at++;
            continue;
        }
        if (source.s[at] == '<') {
            int end = at + 1;
            char quote = 0;
            while (end < len(source)) {
                char c = source.s[end];
                if (quote) {
                    if (c == quote) quote = 0;
                } else if (c == '\'' || c == '"') {
                    quote = c;
                } else if (c == '>') {
                    end++;
                    break;
                }
                end++;
            }
            int nameAt = at + 1;
            bool close = nameAt < len(source) && source.s[nameAt] == '/';
            if (close) nameAt++;
            int nameEnd = nameAt;
            while (nameEnd < len(source) &&
                   ((source.s[nameEnd] >= 'a' && source.s[nameEnd] <= 'z') ||
                    (source.s[nameEnd] >= 'A' && source.s[nameEnd] <= 'Z'))) {
                nameEnd++;
            }
            Str name(source.s + nameAt, nameEnd - nameAt);
            if (!raw.s && close && len(name) && nameEnd < len(source) &&
                HtmlTagNameEnd(source.s[nameEnd])) {
                if (StrEqI(name, "p")) {
                    int next =
                        HtmlParagraphEndOmission(source, end, preserveComments);
                    if (next >= 0) {
                        at = collapseWhitespace ? next : end;
                        continue;
                    }
                    // The end tag stays. Whitespace before the parent end is
                    // not content: the parsed tree trims it.
                    if (collapseWhitespace) {
                        int skipped = HtmlSkipInsignificant(source, end,
                                                            preserveComments);
                        if (skipped + 1 < len(source) &&
                            source.s[skipped] == '<' &&
                            source.s[skipped + 1] == '/') {
                            out.Append(Str(source.s + at, end - at));
                            whitespace = false;
                            at = skipped;
                            continue;
                        }
                    }
                } else if (HtmlEndTagMayBeOmitted(name, source, end,
                                                  preserveComments)) {
                    at = collapseWhitespace ? HtmlSkipInsignificant(
                                                  source, end, preserveComments)
                                            : end;
                    continue;
                }
            }
            Str tag(source.s + at, end - at);
            bool written = false;
            if (!raw.s && !close && len(name) && nameEnd < end - 1) {
                if (!scratch) scratch = ArenaNew();
                written = WriteMinifiedHtmlStartTag(out, scratch, tag,
                                                    collapseWhitespace);
            }
            if (!close && (StrEqI(name, "pre") || StrEqI(name, "textarea") ||
                           StrEqI(name, "script") || StrEqI(name, "style"))) {
                raw = name;
            } else if (close && raw.s && StrEqI(name, raw)) {
                raw = {};
            }
            if (!written) out.Append(tag);
            whitespace = false;
            at = end;
            continue;
        }
        char c = source.s[at++];
        if (collapseWhitespace && !raw.s && HtmlSpace(c)) {
            if (!whitespace) out.AppendChar(' ');
            whitespace = true;
        } else {
            out.AppendChar(c);
            whitespace = false;
        }
    }
    ArenaDelete(scratch);
    precedingWhitespace = whitespace;
    return out.TakeStr();
}

Str HtmlMinify(Arena* a, Str source) {
    Minifier minifier;
    minifier.OmitDoctype();
    return minifier.Minify(a, source);
}

static const html5ever::Node* FirstElement(Arena* a,
                                           const html5ever::Node* node) {
    for (const html5ever::Node* at = html5ever::NodeFirst(a, node); at;
         at = html5ever::NodeNext(a, at)) {
        if (at->kind == html5ever::NodeKind::Element) return at;
        if (const html5ever::Node* child = FirstElement(a, at)) return child;
    }
    return nullptr;
}

Str HtmlAttrValue(Arena* a, Str attrs, const char* name) {
    if (!a || !attrs.s || !name) return {};
    StrBuilder source(a);
    source.Append(StrL("<x "));
    source.Append(attrs);
    source.AppendChar('>');
    Str html = source.TakeStr();
    html5ever::Node* doc = html5ever::ParseFragment(a, html);
    return html5ever::AttrValue(a, FirstElement(a, doc), Str((char*)name));
}

static uint8_t InlineMark(Str name) {
    static const char names[] =
        "b\0strong\0i\0em\0cite\0var\0code\0kbd\0samp\0tt\0u\0ins\0s\0del\0"
        "strike\0mark\0";
    static const uint8_t marks[] = {
        MdBold, MdBold, MdItalic, MdItalic,    MdItalic,    MdItalic,
        MdCode, MdCode, MdCode,   MdCode,      MdUnderline, MdUnderline,
        MdDel,  MdDel,  MdDel,    MdHighlight,
    };
    int ix = SeqStrIndexIS(names, name);
    return ix < 0 ? 0 : marks[ix];
}

TextScript HtmlScriptTag(Str name) {
    if (StrEqI(name, "sup")) return TextScript::Super;
    if (StrEqI(name, "sub")) return TextScript::Sub;
    return TextScript::None;
}

// html.rs value_to_length: a trailing % is a fraction, anything else pixels.
static void LengthValue(Str value, float* px, float* frac) {
    if (px) *px = 0;
    if (frac) *frac = 0;
    value = StrTrimAscii(value);
    float result = 0;
    bool any = false;
    int at = 0;
    while (at < len(value) && value.s[at] >= '0' && value.s[at] <= '9') {
        result = result * 10 + (float)(value.s[at++] - '0');
        any = true;
    }
    if (at < len(value) && value.s[at] == '.') {
        at++;
        float scale = 0.1f;
        while (at < len(value) && value.s[at] >= '0' && value.s[at] <= '9') {
            result += (float)(value.s[at++] - '0') * scale;
            scale *= 0.1f;
            any = true;
        }
    }
    if (!any) return;
    if (at < len(value) && value.s[at] == '%') {
        if (frac) *frac = result / 100.f;
        return;
    }
    if (px) *px = result;
}

static Str StyleDecl(Str css, const char* name);

static float ElementLength(Arena* a, const html5ever::Node* node,
                           const char* name, float* frac = nullptr) {
    Str value = html5ever::AttrValue(a, node, Str((char*)name));
    if (!value.s) {
        value = StyleDecl(html5ever::AttrValue(a, node, StrL("style")), name);
    }
    float px = 0;
    LengthValue(value, &px, frac);
    return px;
}

bool VerticalAlignFromHtml(Str value, VerticalAlign* out) {
    if (!out) return false;
    value = StrTrimAscii(value);
    if (StrEqI(value, "baseline") || StrEqI(value, "bottom")) {
        *out = VerticalAlign::Baseline;
    } else if (StrEqI(value, "middle") || StrEqI(value, "absmiddle") ||
               StrEqI(value, "center") || StrEqI(value, "abscenter")) {
        *out = VerticalAlign::Middle;
    } else if (StrEqI(value, "texttop")) {
        *out = VerticalAlign::TextTop;
    } else if (StrEqI(value, "top")) {
        *out = VerticalAlign::Top;
    } else if (StrEqI(value, "absbottom")) {
        *out = VerticalAlign::Bottom;
    } else {
        return false;
    }
    return true;
}

HtmlInlineTag HtmlParseInlineTag(Arena* a, Str tag) {
    HtmlInlineTag result;
    Str trimmed = StrTrimAscii(tag);
    if (len(trimmed) < 3 || trimmed.s[0] != '<') return result;
    int at = 1;
    if (trimmed.s[at] == '/') {
        result.close = true;
        at++;
    }
    int start = at;
    while (at < len(trimmed) &&
           ((trimmed.s[at] >= 'a' && trimmed.s[at] <= 'z') ||
            (trimmed.s[at] >= 'A' && trimmed.s[at] <= 'Z') ||
            (trimmed.s[at] >= '0' && trimmed.s[at] <= '9'))) {
        at++;
    }
    Str name(trimmed.s + start, at - start);
    if (StrEqI(name, "br")) {
        result.known = !result.close;
        result.isBreak = result.known;
        return result;
    }
    if (StrEqI(name, "a")) {
        result.known = true;
        result.mark = MdLink;
        // A close tag still clears a link. An open tag without an address
        // is decided after the attributes are read.
    } else if (StrEqI(name, "img")) {
        result.known = !result.close;
        result.isImage = result.known;
    } else {
        result.mark = InlineMark(name);
        result.known = result.mark != 0;
    }
    if (result.close || !result.known) return result;
    html5ever::Node* doc = html5ever::ParseFragment(a, tag);
    const html5ever::Node* element = FirstElement(a, doc);
    if (!element) return result;
    if (result.isImage) {
        result.alt = html5ever::AttrValue(a, element, StrL("alt"));
        result.src = html5ever::AttrValue(a, element, StrL("src"));
        result.width = ElementLength(a, element, "width", &result.widthFrac);
        result.height = ElementLength(a, element, "height", &result.heightFrac);
        VerticalAlignFromHtml(html5ever::AttrValue(a, element, StrL("align")),
                              &result.imgAlign);
    } else if (result.mark == MdLink) {
        result.href = html5ever::AttrValue(a, element, StrL("href"));
        result.linkTitle = html5ever::AttrValue(a, element, StrL("title"));
        // Without an address, as an anchor to jump to, it is no link.
        if (len(result.href) == 0) {
            result.mark = 0;
            result.linkTitle = {};
        }
    }
    return result;
}

static const char kBlockNames[] =
    "p\0dt\0dd\0summary\0figcaption\0blockquote\0ul\0ol\0li\0table\0"
    "tr\0td\0th\0div\0section\0article\0main\0header\0footer\0aside\0nav\0"
    "figure\0details\0form\0fieldset\0address\0dl\0body\0html\0center\0";
static const MdKind kBlockKinds[] = {
    MdKind::Paragraph, MdKind::Paragraph, MdKind::Group, MdKind::Paragraph,
    MdKind::Paragraph, MdKind::Quote,     MdKind::List,  MdKind::List,
    MdKind::Item,      MdKind::Table,     MdKind::Row,   MdKind::Cell,
    MdKind::Cell,      MdKind::Group,     MdKind::Group, MdKind::Group,
    MdKind::Group,     MdKind::Group,     MdKind::Group, MdKind::Group,
    MdKind::Group,     MdKind::Group,     MdKind::Group, MdKind::Group,
    MdKind::Group,     MdKind::Group,     MdKind::Group, MdKind::Group,
    MdKind::Group,     MdKind::Group,
};

// html.rs BLOCK_ELEMENTS, plus the tags parse_paragraph keeps on lines of
// their own where only inline content fits.
static const char kParagraphBlocks[] =
    "li\0pre\0center\0tr\0html\0body\0head\0address\0article\0aside\0"
    "blockquote\0details\0summary\0dialog\0div\0dl\0dt\0dd\0fieldset\0"
    "figcaption\0figure\0footer\0form\0h1\0h2\0h3\0h4\0h5\0h6\0header\0"
    "hr\0main\0nav\0ol\0p\0section\0table\0ul\0style\0script\0";

static bool ParagraphBlock(Str name) {
    return SeqStrIndexIS(kParagraphBlocks, name) >= 0;
}

static bool BlockKind(Arena* a, const html5ever::Node* node, MdKind* kind,
                      uint8_t* level) {
    *level = 0;
    Str name = html5ever::NodeName(a, node);
    if (len(name) == 2 && name.s[0] == 'h' && name.s[1] >= '1' &&
        name.s[1] <= '6') {
        *kind = MdKind::Heading;
        *level = (uint8_t)(name.s[1] - '0');
        return true;
    }
    int ix = SeqStrIndexIS(kBlockNames, name);
    if (ix < 0) return false;
    *kind = kBlockKinds[ix];
    return true;
}

HtmlQuoteMarks HtmlQuotesForDepth(int depth) {
    if (depth % 2 == 0) return {StrL("“"), StrL("”")};
    return {StrL("‘"), StrL("’")};
}

struct Project {
    Arena* a = nullptr;
    MdNode* cur = nullptr;
    MdNode* para = nullptr;
    uint8_t marks = 0;
    int quoteDepth = 0;
    TextScript script = TextScript::None;
    // The <mark> wash in force. hasHighlight is the Option, because a
    // default Rgba is opaque black.
    Rgba highlight = {};
    bool hasHighlight = false;
    Str href = {};
    Str linkTitle = {};
    bool raw = false;
    // HTML drops one line feed that is the first token after <textarea>. A
    // comment or element before that text means the line feed stays.
    bool rawDropLf = false;
    bool tableHead = false;
    // The open text block's last addition was an HTML <br>. take() drops
    // that one break; a literal line feed does not set this.
    bool endsWithBreak = false;
    // The open text block ends with a collapsible space. The space separates
    // the text from what follows in the same line, across inline tags, and
    // is dropped at the end of the line and before another space.
    bool endsWithSpace = false;
};

// A cell and a heading keep their text on the node itself. A nested block
// there cannot open a child the renderer would walk.
static bool InlineOnlyText(Project* p) {
    return p->cur &&
           (p->cur->kind == MdKind::Cell || p->cur->kind == MdKind::Heading);
}

static MdNode* NewMd(Project* p, MdKind kind) {
    MdNode* node = ArenaNew<MdNode>(p->a);
    node->kind = kind;
    node->parent = p->cur;
    if (p->cur->last)
        p->cur->last->next = node;
    else
        p->cur->first = node;
    p->cur->last = node;
    return node;
}

static bool TextKind(MdKind kind) {
    return kind == MdKind::Paragraph || kind == MdKind::Heading ||
           kind == MdKind::Cell || kind == MdKind::Code || kind == MdKind::Item;
}

// The node receiving runs, without opening a paragraph to find it.
static MdNode* OpenText(Project* p) {
    if (TextKind(p->cur->kind)) return p->cur;
    return p->para;
}

static MdNode* TextTarget(Project* p) {
    if (TextKind(p->cur->kind)) return p->cur;
    if (!p->para) p->para = NewMd(p, MdKind::Paragraph);
    return p->para;
}

static void DropLastRun(MdNode* node) {
    if (!node || !node->runFirst) return;
    if (node->runFirst == node->runLast) {
        node->runFirst = nullptr;
        node->runLast = nullptr;
        return;
    }
    MdRun* prev = node->runFirst;
    while (prev->next && prev->next != node->runLast) prev = prev->next;
    prev->next = nullptr;
    node->runLast = prev;
}

static void ShortenRun(MdRun* run) {
    if (!run || len(run->text) <= 0) return;
    run->text = Str(run->text.s, len(run->text) - 1);
}

// html.rs trim_trailing_break. A paragraph that is only the break stays,
// so Markdown's inline-HTML parser still sees a lone <br>.
static void TrimTrailingBreak(MdNode* node) {
    if (!node || !node->runLast) return;
    MdRun* only = node->runFirst;
    if (only == node->runLast && len(only->imgSrc) == 0 &&
        len(only->text) == 1 && only->text.s[0] == '\n') {
        return;
    }
    MdRun* last = node->runLast;
    if (len(last->imgSrc) > 0 || len(last->text) <= 0) return;
    if (last->text.s[len(last->text) - 1] != '\n') return;
    if (len(last->text) == 1)
        DropLastRun(node);
    else
        ShortenRun(last);
}

// The minifier treats <br> as a block, so the spaces on either side are
// not content. This pass does not minify first; it drops that one space.
static void StripTrailingSpace(Project* p) {
    if (!p->endsWithSpace) return;
    p->endsWithSpace = false;
    MdNode* node = OpenText(p);
    if (!node || !node->runLast) return;
    MdRun* last = node->runLast;
    if (len(last->imgSrc) > 0 || len(last->text) <= 0) return;
    if (last->text.s[len(last->text) - 1] != ' ') return;
    if (len(last->text) == 1)
        DropLastRun(node);
    else
        ShortenRun(last);
}

// The end of the open line of text.
static void FlushLine(Project* p) {
    StripTrailingSpace(p);
    if (!p->endsWithBreak) return;
    TrimTrailingBreak(OpenText(p));
    p->endsWithBreak = false;
}

static bool TargetEmpty(Project* p) {
    MdKind kind = p->cur->kind;
    if (kind == MdKind::Paragraph || kind == MdKind::Heading ||
        kind == MdKind::Cell || kind == MdKind::Code || kind == MdKind::Item) {
        return p->cur->runFirst == nullptr;
    }
    return !p->para || !p->para->runFirst;
}

// A new run at the end of the text target, carrying the marks, the link and
// the wash in force.
static MdRun* NewRun(Project* p) {
    MdNode* target = TextTarget(p);
    MdRun* run = ArenaNew<MdRun>(p->a);
    run->marks = p->marks;
    run->script = p->script;
    run->href = p->href;
    run->linkTitle = p->linkTitle;
    run->highlight = p->highlight;
    run->hasHighlight = p->hasHighlight;
    if (target->runLast)
        target->runLast->next = run;
    else
        target->runFirst = run;
    target->runLast = run;
    p->endsWithSpace = false;
    return run;
}

static void AddRun(Project* p, Str text) {
    if (len(text) <= 0) return;
    NewRun(p)->text = text;
    p->endsWithBreak = false;
}

// html.rs HtmlParagraph::end_line. An empty block adds no line of its own;
// a line that already ended, from a <br> or a literal newline, stays one
// line.
static void EndLine(Project* p) {
    if (TargetEmpty(p) || p->endsWithBreak) return;
    MdNode* node = OpenText(p);
    MdRun* last = node ? node->runLast : nullptr;
    if (last && len(last->text) > 0 &&
        last->text.s[len(last->text) - 1] == '\n') {
        return;
    }
    AddRun(p, StrL("\n"));
    p->endsWithBreak = true;
}

static void AddText(Project* p, Str text) {
    if (len(text) <= 0) return;
    if (p->raw) {
        if (p->rawDropLf) {
            p->rawDropLf = false;
            if (text.s[0] == '\n') {
                text = Str(text.s + 1, len(text) - 1);
            }
        }
        AddRun(p, text);
        return;
    }
    char* out = (char*)Alloc(p->a, len(text) + 1);
    int n = 0;
    bool space = false;
    for (int i = 0; i < len(text); i++) {
        space = CollapseSpace(out, &n, text.s[i], true, space);
    }
    // Of two spaces in a row, the later one stays.
    if (n > 0 && out[0] == ' ') StripTrailingSpace(p);
    bool empty = TargetEmpty(p);
    int start = empty && n > 0 && out[0] == ' ' ? 1 : 0;
    // A space after <br> is the gap the minifier trims, not a word.
    if (p->endsWithBreak) {
        while (start < n && out[start] == ' ') start++;
    }
    if (n - start == 1 && out[start] == ' ' && empty) return;
    if (n - start <= 0) return;
    out[n] = 0;
    AddRun(p, Str(out + start, n - start));
    p->endsWithSpace = out[n - 1] == ' ';
}

static void AddImage(Project* p, const html5ever::Node* node) {
    Str src = html5ever::AttrValue(p->a, node, StrL("src"));
    if (len(src) <= 0) return;
    MdRun* run = NewRun(p);
    run->imgSrc = src;
    run->text = html5ever::AttrValue(p->a, node, StrL("alt"));
    run->imgW = ElementLength(p->a, node, "width", &run->imgWFrac);
    run->imgH = ElementLength(p->a, node, "height", &run->imgHFrac);
    VerticalAlignFromHtml(html5ever::AttrValue(p->a, node, StrL("align")),
                          &run->imgAlign);
}

static uint8_t AlignValue(Str value) {
    value = StrTrimAscii(value);
    if (StrStartsWithI(value, "center")) return MdAlignCenter;
    if (StrStartsWithI(value, "right")) return MdAlignRight;
    if (StrStartsWithI(value, "left")) return MdAlignLeft;
    return MdAlignDefault;
}

uint8_t HtmlBlockAlignValue(Str value) {
    value = StrTrim(value);
    if (StrEqI(value, "left")) return MdAlignLeft;
    if (StrEqI(value, "center") || StrEqI(value, "middle")) {
        return MdAlignCenter;
    }
    if (StrEqI(value, "right")) return MdAlignRight;
    return MdAlignDefault;
}

static uint8_t CellAlign(Arena* a, const html5ever::Node* node) {
    // html.rs parse_table_cell: the cell's own align, which only HTML has.
    // `None` follows the column. block_align reads the align attribute;
    // a style text-align is this tree's extra fallback.
    uint8_t align =
        HtmlBlockAlignValue(html5ever::AttrValue(a, node, StrL("align")));
    if (align != MdAlignDefault) {
        return align;
    }
    return AlignValue(
        StyleDecl(html5ever::AttrValue(a, node, StrL("style")), "text-align"));
}

static int ListStart(Arena* a, const html5ever::Node* node) {
    // Rust's `trim().parse::<u32>()`.
    Str value = StrTrim(html5ever::AttrValue(a, node, StrL("start")));
    int i = len(value) > 1 && value.s[0] == '+' ? 1 : 0;
    if (i >= len(value)) return 1;
    uint64_t result = 0;
    for (; i < len(value); i++) {
        if (value.s[i] < '0' || value.s[i] > '9') return 1;
        result = result * 10 + (uint64_t)(value.s[i] - '0');
        if (result > UINT32_MAX) return 1;
    }
    return (int)(uint32_t)result;
}

static void ProjectNode(Project* p, const html5ever::Node* source);

static void ProjectChildren(Project* p, const html5ever::Node* source) {
    for (const html5ever::Node* child = html5ever::NodeFirst(p->a, source);
         child; child = html5ever::NodeNext(p->a, child)) {
        ProjectNode(p, child);
    }
}

// A footer is drawn after the body wherever it sits in the source, as a
// browser lays out `table-footer-group` rows.
static void ProjectTable(Project* p, const html5ever::Node* source) {
    for (bool footers : {false, true}) {
        for (const html5ever::Node* child = html5ever::NodeFirst(p->a, source);
             child; child = html5ever::NodeNext(p->a, child)) {
            bool footer = child->kind == html5ever::NodeKind::Element &&
                          StrEqI(html5ever::NodeName(p->a, child), "tfoot");
            if (footer == footers) ProjectNode(p, child);
        }
    }
}

static Str CodeClassLanguage(Arena* a, const html5ever::Node* node) {
    Str classes = StrTrim(html5ever::AttrValue(a, node, StrL("class")));
    while (len(classes) > 0) {
        int end = 0;
        while (end < len(classes)) {
            uint32_t cp = 0;
            int bytes = Utf8At(classes, end, &cp);
            if (IsUnicodeWhitespace(cp)) break;
            end += bytes;
        }
        Str token(classes.s, end);
        int prefix = StrStartsWith(token, "language-") ? 9
                     : StrStartsWith(token, "lang-")   ? 5
                                                       : 0;
        if (prefix > 0 && len(token) > prefix) {
            return Str(token.s + prefix, len(token) - prefix);
        }
        classes = StrTrim(Str(classes.s + end, len(classes) - end));
    }
    return {};
}

static Str PreLanguage(Arena* a, const html5ever::Node* pre) {
    for (const html5ever::Node* child = html5ever::NodeFirst(a, pre); child;
         child = html5ever::NodeNext(a, child)) {
        if (child->kind == html5ever::NodeKind::Element &&
            StrEqI(html5ever::NodeName(a, child), "code")) {
            Str lang = CodeClassLanguage(a, child);
            if (lang.s) return lang;
        }
    }
    return CodeClassLanguage(a, pre);
}

static void EndPreLine(StrBuilder* code) {
    if (len(*code) > 0 && code->LastChar() != '\n') {
        code->AppendChar('\n');
    }
}

static void AppendPreText(Arena* a, StrBuilder* code,
                          const html5ever::Node* node, bool dropLeadingLf) {
    if (node->kind == html5ever::NodeKind::Text) {
        Str text = html5ever::NodeData(a, node);
        if (dropLeadingLf && len(text) > 0 && text.s[0] == '\n') {
            text = Str(text.s + 1, len(text) - 1);
        }
        code->Append(text);
        return;
    }
    if (node->kind != html5ever::NodeKind::Element) return;
    Str name = html5ever::NodeName(a, node);
    if (StrEqI(name, "br")) {
        code->AppendChar('\n');
        return;
    }
    // html.rs parse_paragraph drops title, style and script wherever they
    // stand, including inside a preformatted block.
    if (StrEqI(name, "title") || StrEqI(name, "style") ||
        StrEqI(name, "script")) {
        return;
    }
    // A nested block keeps its own line. A literal newline already ended
    // the line, so the block does not add a second one.
    bool block = ParagraphBlock(name);
    if (block) EndPreLine(code);
    for (const html5ever::Node* child = html5ever::NodeFirst(a, node); child;
         child = html5ever::NodeNext(a, child)) {
        AppendPreText(a, code, child, false);
    }
    if (block) EndPreLine(code);
}

static void ProjectPre(Project* p, const html5ever::Node* node) {
    StrBuilder code(p->a);
    bool first = true;
    for (const html5ever::Node* child = html5ever::NodeFirst(p->a, node); child;
         child = html5ever::NodeNext(p->a, child)) {
        AppendPreText(p->a, &code, child, first);
        first = false;
    }
    // Code fences add their own closing newline. Keep all earlier whitespace.
    if (code.LastChar() == '\n') code.RemoveLast();
    if (!len(code)) return;
    FlushLine(p);
    p->para = nullptr;
    MdNode* block = NewMd(p, MdKind::Code);
    block->lang = PreLanguage(p->a, node);
    MdRun* run = ArenaNew<MdRun>(p->a);
    run->text = code.TakeStr();
    block->runFirst = run;
    block->runLast = run;
}

static void ProjectElement(Project* p, const html5ever::Node* source) {
    // A nested element consumes the position just after a raw text tag.
    if (p->rawDropLf) p->rawDropLf = false;
    Str name = html5ever::NodeName(p->a, source);
    if (StrEqI(name, "head") || StrEqI(name, "title") ||
        StrEqI(name, "script") || StrEqI(name, "style")) {
        return;
    }
    if (source->implicit && (StrEqI(name, "html") || StrEqI(name, "body") ||
                             StrEqI(name, "head") || StrEqI(name, "tbody"))) {
        ProjectChildren(p, source);
        return;
    }
    if (StrEqI(name, "pre")) {
        if (InlineOnlyText(p)) {
            // parse_paragraph keeps a <pre> in a cell or a heading as text.
            StrBuilder code(p->a);
            bool first = true;
            for (const html5ever::Node* child =
                     html5ever::NodeFirst(p->a, source);
                 child; child = html5ever::NodeNext(p->a, child)) {
                AppendPreText(p->a, &code, child, first);
                first = false;
            }
            StripTrailingSpace(p);
            EndLine(p);
            if (len(code)) AddRun(p, code.TakeStr());
            EndLine(p);
            return;
        }
        ProjectPre(p, source);
        return;
    }
    if (StrEqI(name, "br")) {
        StripTrailingSpace(p);
        AddRun(p, StrL("\n"));
        p->endsWithBreak = true;
        return;
    }
    if (StrEqI(name, "textarea")) {
        // html5ever keeps a textarea's line feeds. A collapsed pass would
        // turn the trailing one into a space.
        bool oldRaw = p->raw;
        bool oldDrop = p->rawDropLf;
        p->raw = true;
        p->rawDropLf = true;
        ProjectChildren(p, source);
        p->raw = oldRaw;
        p->rawDropLf = oldDrop;
        return;
    }
    if (StrEqI(name, "hr")) {
        if (InlineOnlyText(p)) {
            StripTrailingSpace(p);
            EndLine(p);
            ProjectChildren(p, source);
            EndLine(p);
            return;
        }
        FlushLine(p);
        p->para = nullptr;
        NewMd(p, MdKind::Rule);
        return;
    }
    if (StrEqI(name, "img")) {
        AddImage(p, source);
        return;
    }
    if (StrEqI(name, "q")) {
        HtmlQuoteMarks marks = HtmlQuotesForDepth(p->quoteDepth);
        AddText(p, marks.open);
        ++p->quoteDepth;
        ProjectChildren(p, source);
        --p->quoteDepth;
        AddText(p, marks.close);
        return;
    }
    if (StrEqI(name, "thead") || StrEqI(name, "tbody") ||
        StrEqI(name, "tfoot")) {
        bool oldHead = p->tableHead;
        p->tableHead = StrEqI(name, "thead");
        ProjectChildren(p, source);
        p->tableHead = oldHead;
        return;
    }
    MdKind kind = MdKind::Group;
    uint8_t level = 0;
    if (InlineOnlyText(p) && (StrEqI(name, "td") || StrEqI(name, "th"))) {
        // parse_paragraph treats a cell tag as inline, so a nested table's
        // text stays in the outer cell. The row around it keeps the line.
        ProjectChildren(p, source);
        return;
    }
    if (InlineOnlyText(p) && ParagraphBlock(name)) {
        // A block where only inline content fits, as in a table cell, keeps
        // its text on lines of its own.
        StripTrailingSpace(p);
        EndLine(p);
        ProjectChildren(p, source);
        StripTrailingSpace(p);
        EndLine(p);
        return;
    }
    if (BlockKind(p->a, source, &kind, &level)) {
        FlushLine(p);
        p->para = nullptr;
        MdNode* parent = p->cur;
        MdNode* node = NewMd(p, kind);
        node->level = level;
        if (kind == MdKind::List) {
            node->ordered = StrEqI(name, "ol");
            node->start = node->ordered ? ListStart(p->a, source) : 1;
        } else if (kind == MdKind::Row) {
            const html5ever::Node* sourceParent =
                html5ever::NodeParent(p->a, source);
            node->head =
                p->tableHead ||
                (sourceParent &&
                 StrEqI(html5ever::NodeName(p->a, sourceParent), "thead"));
        } else if (kind == MdKind::Cell) {
            node->align = CellAlign(p->a, source);
            if (StrEqI(name, "th") && node->parent) node->parent->head = true;
        } else if (kind == MdKind::Paragraph || kind == MdKind::Heading ||
                   kind == MdKind::Quote || kind == MdKind::Group) {
            node->align = HtmlBlockAlignValue(
                html5ever::AttrValue(p->a, source, StrL("align")));
        }
        bool oldRaw = p->raw;
        bool oldDropLf = p->rawDropLf;
        p->raw = false;
        p->rawDropLf = false;
        p->cur = node;
        if (kind == MdKind::Table)
            ProjectTable(p, source);
        else
            ProjectChildren(p, source);
        FlushLine(p);
        node->indent = node->first && StrEqI(name, "dd");
        p->cur = parent;
        p->para = nullptr;
        p->raw = oldRaw;
        p->rawDropLf = oldDropLf;
        return;
    }
    uint8_t oldMarks = p->marks;
    TextScript oldScript = p->script;
    TextScript script = HtmlScriptTag(name);
    if (script != TextScript::None) p->script = script;
    Str oldHref = p->href;
    Str oldLinkTitle = p->linkTitle;
    Rgba oldHighlight = p->highlight;
    bool oldHasHighlight = p->hasHighlight;
    uint8_t mark = InlineMark(name);
    if (StrEqI(name, "a")) {
        // Without an address, as an anchor to jump to, it is no link.
        Str href = html5ever::AttrValue(p->a, source, StrL("href"));
        if (len(href) > 0) {
            p->marks = (uint8_t)(p->marks | MdLink);
            p->href = href;
            p->linkTitle = html5ever::AttrValue(p->a, source, StrL("title"));
        }
    } else {
        p->marks = (uint8_t)(p->marks | mark);
        if (mark & MdHighlight) {
            // html.rs mark_color: color, then style background-color.
            p->highlight = MarkColorFromValues(
                html5ever::AttrValue(p->a, source, StrL("color")),
                html5ever::AttrValue(p->a, source, StrL("style")));
            p->hasHighlight = true;
        }
    }
    ProjectChildren(p, source);
    p->marks = oldMarks;
    p->script = oldScript;
    p->href = oldHref;
    p->linkTitle = oldLinkTitle;
    p->highlight = oldHighlight;
    p->hasHighlight = oldHasHighlight;
}

static void ProjectNode(Project* p, const html5ever::Node* source) {
    if (!source) return;
    if (source->kind == html5ever::NodeKind::Text) {
        AddText(p, html5ever::NodeData(p->a, source));
    } else if (source->kind == html5ever::NodeKind::Element) {
        ProjectElement(p, source);
    } else if (source->kind == html5ever::NodeKind::Comment) {
        if (p->rawDropLf) p->rawDropLf = false;
    } else if (source->kind == html5ever::NodeKind::Document) {
        ProjectChildren(p, source);
    }
}

void HtmlParseInto(Arena* a, MdNode* parent, Str source) {
    if (!a || !parent || !source.s || len(source) <= 0) return;
    html5ever::ParseOptions options;
    options.dropDoctype = true;
    html5ever::Node* dom =
        html5ever::ParseFragment(a, source, StrL("body"), options);
    Project project;
    project.a = a;
    project.cur = parent;
    ProjectNode(&project, dom);
    FlushLine(&project);
}

MdNode* HtmlParse(Arena* a, Str source) {
    MdNode* doc = ArenaNew<MdNode>(a);
    doc->kind = MdKind::Doc;
    if (!source.s || len(source) <= 0) return doc;
    html5ever::ParseOptions options;
    options.dropDoctype = true;
    html5ever::Node* dom = html5ever::ParseDocument(a, source, options);
    Project project;
    project.a = a;
    project.cur = doc;
    ProjectNode(&project, dom);
    FlushLine(&project);
    return doc;
}

// gpui::Rgba::try_from: #rgb, #rgba, #rrggbb, #rrggbbaa. The short forms
// duplicate each digit. Anything else is not a color.
static bool ParseMarkHex(Str value, Rgba* out) {
    value = StrTrim(value);
    if (len(value) < 2 || value.s[0] != '#') return false;
    return RgbaParseHexDigits(Str(value.s + 1, len(value) - 1), out);
}

// html.rs parse_mark_color. Hex goes through Rgba::try_from. The four
// names are the only ones Base accepts.
static bool ParseMarkColor(Str value, Rgba* out) {
    if (!out || !value.s || len(value) <= 0) return false;
    value = StrTrim(value);
    if (len(value) <= 0) return false;
    if (value.s[0] == '#') return ParseMarkHex(value, out);
    if (StrEqI(value, "black")) {
        *out = Rgba{0, 0, 0, 255};
        return true;
    }
    if (StrEqI(value, "white")) {
        *out = Rgba{255, 255, 255, 255};
        return true;
    }
    if (StrEqI(value, "blue")) {
        *out = Rgba{0x3b, 0x82, 0xf6, 255};
        return true;
    }
    if (StrEqI(value, "yellow")) {
        *out = Rgba{0xfa, 0xcc, 0x15, 255};
        return true;
    }
    return false;
}

// html.rs style_attrs, for one property. The last declaration wins, which
// is what inserting into the map does.
static Str StyleDecl(Str css, const char* name) {
    if (!css.s || !name || len(css) <= 0) return {};
    int nameLen = (int)strlen(name);
    Str found = {};
    int i = 0;
    while (i < len(css)) {
        int semi = i;
        while (semi < len(css) && css.s[semi] != ';') semi++;
        Str decl = StrTrim(Str(css.s + i, semi - i));
        int colon = 0;
        while (colon < len(decl) && decl.s[colon] != ':') colon++;
        if (colon < len(decl)) {
            Str key = StrTrim(Str(decl.s, colon));
            if (len(key) == nameLen && StrEqI(key, Str(name, nameLen))) {
                found = StrTrim(Str(decl.s + colon + 1, len(decl) - colon - 1));
            }
        }
        i = semi < len(css) ? semi + 1 : semi;
    }
    return found;
}

Rgba MarkColorFromValues(Str color, Str style) {
    Rgba parsed;
    if (ParseMarkColor(color, &parsed)) return parsed;
    if (ParseMarkColor(StyleDecl(style, "background-color"), &parsed)) {
        return parsed;
    }
    return DefaultMarkColor();
}

} // namespace gpui
