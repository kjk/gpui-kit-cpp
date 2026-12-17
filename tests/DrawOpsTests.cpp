/* Not a port — there is no Rust behind this one.
 *
 * `src/gpui/svg.cpp` and `cmd/svg-to-bytecode.ts` are the same converter
 * written twice: the first reads an application's own `.svg` at load time,
 * the second read `assets/icons` at build time and its output is the
 * `asset_icons.cpp` every lucide icon is drawn from. Nothing in the build
 * makes them agree, so this does: every icon in the generated table is
 * reconverted from its file and the two byte streams are compared op for op.
 *
 * Floats are compared rather than bytes. The generator works in doubles and
 * rounds to f32 at the end, so an icon whose path has an arc in it lands a
 * few ulps away from what the C++ float arithmetic produces. */

#include "Test.h"

#include <stdio.h>

// How many f32 arguments each op takes, in opcode order. The opcodes start at
// zero and run without a gap, so this is one index rather than the switch it
// was. kOpColor's one u32 is read the same way and compared as a float, which
// is exact for a byte-packed colour.
static const uint8_t kOpArgs[] = {
    0, // kOpEnd
    4, // kOpViewBox
    1, // kOpStrokeWidth
    1, // kOpColor
    0, // kOpColorReset
    4, // kOpLine
    5, // kOpRect
    5, // kOpFillRect
    4, // kOpEllipse
    4, // kOpFillEllipse
    5, // kOpArc
    2, // kOpMoveTo
    2, // kOpLineTo
    6, // kOpCubicTo
    0, // kOpClosePath
    0, // kOpFillPath
    0, // kOpStrokePath
    0, // kOpFillStrokePath
    0, // kOpText, which is as long as its string; see OpArgCount
    1, // kOpStrokeRound
    1, // kOpOpacity
};

// An opcode added to drawops.h without a row here would read the next op's
// count, which is a wrong answer rather than a missing one.
static_assert(sizeof(kOpArgs) == (size_t)kOpOpacity + 1,
              "kOpArgs must have a row per opcode");

// -1 for an opcode this reader does not know, which is what the walk stops on.
static int OpArgCount(uint16_t op) {
    if (op >= sizeof(kOpArgs) || op == kOpText) {
        return -1;
    }
    return kOpArgs[op];
}

static float ReadF(const uint8_t* p) {
    float v;
    memcpy(&v, p, 4);
    return v;
}

static uint16_t ReadOp(const uint8_t* p) {
    uint16_t v;
    memcpy(&v, p, 2);
    return v;
}

// The two streams have to say the same thing. A thousandth of a viewBox unit
// is far below a pixel at any size an icon is drawn at, and comfortably above
// what the two float paths differ by: the generator does its arc arithmetic
// in doubles and rounds once at the end, the reader does it all in floats.
static bool SameOps(const uint8_t* a, int aLen, const uint8_t* b, int bLen,
                    const char* name) {
    int i = 0, j = 0;
    while (i < aLen && j < bLen) {
        uint16_t opA = ReadOp(a + i);
        uint16_t opB = ReadOp(b + j);
        if (opA != opB) {
            printf("  %s: op %u != %u at %d\n", name, opA, opB, i);
            return false;
        }
        int n = OpArgCount(opA);
        if (n < 0) {
            printf("  %s: unknown op %u at %d\n", name, opA, i);
            return false;
        }
        i += 2;
        j += 2;
        for (int k = 0; k < n; k++) {
            float fa = ReadF(a + i + k * 4);
            float fb = ReadF(b + j + k * 4);
            if (fabsf(fa - fb) > 0.001f) {
                printf("  %s: arg %d of op %u: %g != %g\n", name, k, opA, fa,
                       fb);
                return false;
            }
        }
        i += n * 4;
        j += n * 4;
        if (opA == kOpEnd) {
            break;
        }
    }
    return true;
}

// A stream written by hand and read back: the viewBox is where the reader
// looks for it, and the builder lays the arguments out in the order the
// opcode says.
static void BuilderRoundTrip() {
    DrawOpsBuilder b;
    b.ViewBox(0, 0, 32, 16);
    b.StrokeWidth(1.5f);
    b.Line(1, 2, 3, 4);
    b.MoveTo(5, 6);
    b.CubicTo(7, 8, 9, 10, 11, 12);
    b.ClosePath();
    b.Op(kOpFillStrokePath);
    b.End();

    Size vb = {};
    utassert(DrawOpsViewBox(b.data.els, len(b.data), &vb));
    utassertnear(vb.w, 32.f);
    utassertnear(vb.h, 16.f);

    // Two bytes of opcode each, plus 4 + 1 + 4 + 2 + 6 floats.
    utassert(len(b.data) == 8 * 2 + 17 * 4);
    utassert(SameOps(b.data.els, len(b.data), b.data.els, len(b.data), "self"));

    // A drawing with no viewBox of its own is read in the lucide 24x24 box.
    DrawOpsBuilder plain;
    plain.Line(0, 0, 1, 1);
    plain.End();
    utassert(DrawOpsViewBox(plain.data.els, len(plain.data), &vb));
    utassertnear(vb.w, 24.f);
    utassertnear(vb.h, 24.f);
}

// A truncated stream is a stream, not a crash: the reader stops where the
// bytes do.
static void ShortStreamStops() {
    DrawOpsBuilder b;
    b.ViewBox(0, 0, 24, 24);
    b.MoveTo(1, 2);
    b.LineTo(3, 4);
    b.Op(kOpStrokePath);
    b.End();
    // The opcode plus the viewBox's four floats.
    const int kViewBoxBytes = 2 + 4 * 4;
    for (int n = 0; n <= len(b.data); n++) {
        // No PaintCtx here, so this is the reader that can be driven without
        // one; ExecuteDrawOps is exercised by every icon the examples draw.
        Size vb = {};
        bool ok = DrawOpsViewBox(b.data.els, n, &vb);
        utassert(ok == (n >= kViewBoxBytes));
        if (ok) {
            utassertnear(vb.w, 24.f);
            utassertnear(vb.h, 24.f);
        }
    }
}

// ─── the reader, on SVG that is not a lucide icon ────────────────────────
//
// The three below are what an application's own picture may carry and every
// file under assets/icons happens not to, so nothing in the table above
// covers them.

// The first point of the first MoveTo/LineTo in a stream, which is enough to
// say where a shape landed.
static bool FirstPoint(const uint8_t* d, int len, float* x, float* y) {
    int at = 0;
    while (at + 2 <= len) {
        uint16_t op = (uint16_t)(d[at] | (d[at + 1] << 8));
        int n = OpArgCount(op);
        if (n < 0 || at + 2 + n * 4 > len) {
            return false;
        }
        if (op == kOpMoveTo || op == kOpLineTo) {
            *x = ReadF(d + at + 2);
            *y = ReadF(d + at + 6);
            return true;
        }
        at += 2 + n * 4;
        if (op == kOpEnd) {
            break;
        }
    }
    return false;
}

// Whether the stream names a colour, and which.
static bool FirstColor(const uint8_t* d, int len, uint32_t* out) {
    int at = 0;
    while (at + 2 <= len) {
        uint16_t op = (uint16_t)(d[at] | (d[at + 1] << 8));
        int n = OpArgCount(op);
        if (n < 0 || at + 2 + n * 4 > len) {
            return false;
        }
        if (op == kOpColor) {
            memcpy(out, d + at + 2, 4);
            return true;
        }
        at += 2 + n * 4;
        if (op == kOpEnd) {
            break;
        }
    }
    return false;
}

static bool HasOp(const uint8_t* d, int len, uint16_t want) {
    int at = 0;
    while (at + 2 <= len) {
        uint16_t op = (uint16_t)(d[at] | (d[at + 1] << 8));
        int n = OpArgCount(op);
        if (n < 0 || at + 2 + n * 4 > len) {
            return false;
        }
        if (op == want) {
            return true;
        }
        at += 2 + n * 4;
        if (op == kOpEnd) {
            break;
        }
    }
    return false;
}

// The stroke widths a stream sets, in order, up to `max` of them.
static int StrokeWidths(const uint8_t* d, int len, float* out, int max) {
    int at = 0;
    int got = 0;
    while (at + 2 <= len) {
        uint16_t op = (uint16_t)(d[at] | (d[at + 1] << 8));
        int n = OpArgCount(op);
        if (n < 0 || at + 2 + n * 4 > len) {
            break;
        }
        if (op == kOpStrokeWidth && got < max) {
            out[got++] = ReadF(d + at + 2);
        }
        at += 2 + n * 4;
        if (op == kOpEnd) {
            break;
        }
    }
    return got;
}

// A stroke that named no width was drawn 2 wide, Lucide's width, where SVG
// and every browser draw it 1 wide; and a width on a shape or a <g> was not
// read at all, so a hairline came out as thick as everything else.
static void StrokeWidthIsSvgsAndIsReadPerShape() {
    float w[4] = {};
    DrawOpsBuilder plain;
    utassert(SvgToDrawOps(StrL("<svg viewBox=\"0 0 24 24\" fill=\"none\">"
                               "<path stroke=\"currentColor\" "
                               "d=\"M2 3 L4 5\"/></svg>"),
                          &plain));
    utassert(StrokeWidths(plain.data.els, len(plain.data), w, 4) == 1);
    utassertnear(w[0], 1.f);

    DrawOpsBuilder root;
    utassert(SvgToDrawOps(StrL("<svg viewBox=\"0 0 24 24\" fill=\"none\" "
                               "stroke=\"currentColor\" stroke-width=\"2\">"
                               "<path d=\"M2 3 L4 5\"/></svg>"),
                          &root));
    utassert(StrokeWidths(root.data.els, len(root.data), w, 4) == 1);
    utassertnear(w[0], 2.f);

    // Its own width, then one a group hands down, then the root's again.
    DrawOpsBuilder mixed;
    utassert(SvgToDrawOps(StrL("<svg viewBox=\"0 0 24 24\" fill=\"none\" "
                               "stroke=\"currentColor\">"
                               "<path stroke-width=\".5\" d=\"M2 3 L4 5\"/>"
                               "<g stroke-width=\"3\"><path d=\"M6 7 L8 9\"/>"
                               "</g><path d=\"M1 1 L2 2\"/></svg>"),
                          &mixed));
    utassert(StrokeWidths(mixed.data.els, len(mixed.data), w, 4) == 4);
    utassertnear(w[0], 1.f);
    utassertnear(w[1], .5f);
    utassertnear(w[2], 3.f);
    utassertnear(w[3], 1.f);
}

// transform= was read off nothing at all before this: a <g> that moved its
// contents moved them nowhere. assets/icons/window-close.svg carries two
// translates that cancel, which is why no icon ever showed it.
static void AGroupTransformMovesWhatIsInsideIt() {
    DrawOpsBuilder plain;
    utassert(SvgToDrawOps(
        StrL("<svg viewBox=\"0 0 24 24\"><path d=\"M2 3 L4 5\"/></svg>"),
        &plain));
    float x = 0, y = 0;
    utassert(FirstPoint(plain.data.els, len(plain.data), &x, &y));
    utassertnear(x, 2.f);
    utassertnear(y, 3.f);

    DrawOpsBuilder moved;
    utassert(SvgToDrawOps(StrL("<svg viewBox=\"0 0 24 24\">"
                               "<g transform=\"translate(10, 6)\">"
                               "<path d=\"M2 3 L4 5\"/></g></svg>"),
                          &moved));
    utassert(FirstPoint(moved.data.els, len(moved.data), &x, &y));
    utassertnear(x, 12.f);
    utassertnear(y, 9.f);

    // Nested groups compose, and the pair window-close.svg uses cancels.
    DrawOpsBuilder cancels;
    utassert(SvgToDrawOps(StrL("<svg viewBox=\"0 0 24 24\">"
                               "<g transform=\"translate(-120, 0)\">"
                               "<g transform=\"translate(120, 0)\">"
                               "<path d=\"M2 3 L4 5\"/></g></g></svg>"),
                          &cancels));
    utassert(FirstPoint(cancels.data.els, len(cancels.data), &x, &y));
    utassertnear(x, 2.f);
    utassertnear(y, 3.f);

    // A group's transform stops at its close tag.
    DrawOpsBuilder after;
    utassert(SvgToDrawOps(StrL("<svg viewBox=\"0 0 24 24\">"
                               "<g transform=\"translate(10, 6)\"></g>"
                               "<path d=\"M2 3 L4 5\"/></svg>"),
                          &after));
    utassert(FirstPoint(after.data.els, len(after.data), &x, &y));
    utassertnear(x, 2.f);
    utassertnear(y, 3.f);

    // scale() and a shape's own transform, which applies after the groups'.
    DrawOpsBuilder scaled;
    utassert(SvgToDrawOps(StrL("<svg viewBox=\"0 0 24 24\">"
                               "<g transform=\"scale(2)\">"
                               "<path d=\"M2 3 L4 5\" "
                               "transform=\"translate(1, 1)\"/></g></svg>"),
                          &scaled));
    utassert(FirstPoint(scaled.data.els, len(scaled.data), &x, &y));
    utassertnear(x, 6.f);
    utassertnear(y, 8.f);
}

// <ellipse> was on none of the reader's lists, so it drew nothing at all. It
// cannot go through AddRoundRect either: one radius for two axes makes a
// stadium of anything that is wider than it is tall.
static void AnEllipseIsDrawnAndIsNotAStadium() {
    DrawOpsBuilder b;
    utassert(SvgToDrawOps(
        StrL("<svg viewBox=\"0 0 24 24\">"
             "<ellipse cx=\"12\" cy=\"6\" rx=\"10\" ry=\"2\"/></svg>"),
        &b));
    // It starts at the rightmost point of the ellipse.
    float x = 0, y = 0;
    utassert(FirstPoint(b.data.els, len(b.data), &x, &y));
    utassertnear(x, 22.f);
    utassertnear(y, 6.f);
    // Curves, not the four lines a stadium's flat sides would be.
    utassert(HasOp(b.data.els, len(b.data), kOpCubicTo));
    utassert(!HasOp(b.data.els, len(b.data), kOpLineTo));

    // No radius is nothing to draw rather than a crash or a point.
    DrawOpsBuilder none;
    utassert(!SvgToDrawOps(
        StrL("<svg viewBox=\"0 0 24 24\"><ellipse cx=\"1\" cy=\"1\"/></svg>"),
        &none));
}

// Only fill= was read off a shape, so a picture that named the colour it is
// *drawn* with came out in the caller's instead.
static void AShapeKeepsTheColourItIsStrokedWith() {
    DrawOpsBuilder b;
    utassert(SvgToDrawOps(StrL("<svg viewBox=\"0 0 24 24\">"
                               "<path d=\"M2 3 L4 5\" fill=\"none\" "
                               "stroke=\"#ff0000\"/></svg>"),
                          &b));
    uint32_t c = 0;
    utassert(FirstColor(b.data.els, len(b.data), &c));
    // kOpColor packs r,g,b,a low byte first.
    utassert((c & 0xff) == 0xff);
    utassert(((c >> 8) & 0xff) == 0);
    utassert(((c >> 16) & 0xff) == 0);
    utassert(HasOp(b.data.els, len(b.data), kOpStrokePath));

    // Filled in one colour and drawn in another is two passes, since one op
    // carries one colour.
    DrawOpsBuilder both;
    utassert(SvgToDrawOps(StrL("<svg viewBox=\"0 0 24 24\">"
                               "<rect x=\"1\" y=\"1\" width=\"4\" height=\"4\" "
                               "fill=\"#00ff00\" stroke=\"#0000ff\"/></svg>"),
                          &both));
    utassert(HasOp(both.data.els, len(both.data), kOpFillPath));
    utassert(HasOp(both.data.els, len(both.data), kOpStrokePath));

    // A shape that names neither is still the caller's colour, which is every
    // lucide icon and what the table above already proves.
    DrawOpsBuilder plain;
    utassert(SvgToDrawOps(
        StrL("<svg viewBox=\"0 0 24 24\"><path d=\"M2 3 L4 5\"/></svg>"),
        &plain));
    uint32_t unused = 0;
    utassert(!FirstColor(plain.data.els, len(plain.data), &unused));
}

// What `<svg {root}>{body}</svg>` encodes to.
static void Encode(const char* root, const char* body, DrawOpsBuilder* out) {
    StrBuilder sb;
    sb.Append(StrL("<svg viewBox=\"0 0 24 24\" "));
    sb.Append(Str(root));
    sb.Append(StrL(">"));
    sb.Append(Str(body));
    sb.Append(StrL("</svg>"));
    utassert(SvgToDrawOps(Str(sb.els, len(sb)), out));
}

// The colour a file starts with, as 0xRRGGBBAA; 0 for the caller's.
static uint32_t FirstColorOf(const char* root, const char* body) {
    DrawOpsBuilder b;
    Encode(root, body, &b);
    uint32_t c = 0;
    return FirstColor(b.data.els, len(b.data), &c) ? c : 0;
}

// An icon of somebody's own may write its colour any way SVG has, on the
// shape or on what is around it. Only "#rgb" on the shape was read, so a red
// icon came out in the caller's colour.
static void ColoursAreReadHoweverTheyAreWritten() {
    const uint32_t red = 0xff0000ff;
    const char* path = "<path d=\"M2 3 L4 5\"/>";
    const char* shapes[] = {"stroke=\"#f00\"",
                            "stroke=\"red\"",
                            "stroke=\"Red\"",
                            "stroke=\"rgb(255,0,0)\"",
                            "stroke=\"rgb(100% 0 0)\"",
                            "style=\"fill:none; stroke: #f00\"",
                            "stroke=\"blue\" style=\"stroke:red !important\""};
    for (const char* attrs : shapes) {
        StrBuilder sb;
        sb.Append(StrL("<path d=\"M2 3 L4 5\" "));
        sb.Append(Str(attrs));
        sb.Append(StrL("/>"));
        utassert(FirstColorOf("fill=\"none\"", StrDupTemp(Str(sb.els, len(sb)))
                                                   .s) == red);
    }
    utassert(FirstColorOf("fill=\"none\" stroke=\"red\"", path) == red);
    utassert(FirstColorOf("fill=\"red\"", path) == red);
    utassert(FirstColorOf("",
                          "<g fill=\"red\"><g><path d=\"M2 3 L4 5\"/></g>"
                          "</g>") == red);
    // A shape can go back to the caller's colour, and black on a container is
    // the caller's: the title bar's icons say it.
    utassert(FirstColorOf("fill=\"red\"",
                          "<path fill=\"currentColor\" "
                          "d=\"M2 3 L4 5\"/>") == 0);
    utassert(FirstColorOf("", "<g fill=\"#000\"><path d=\"M2 3 L4 5\"/></g>") ==
             0);
    utassert(FirstColorOf("", "<path fill=\"#000\" d=\"M2 3 L4 5\"/>") == 0xff);
    utassert(FirstColorOf("fill=\"rgba(255, 0, 0, .5)\"", path) == 0xff000080);

    DrawOpsBuilder faded;
    Encode("", "<path fill-opacity=\".5\" d=\"M2 3 L4 5\"/>", &faded);
    utassert(HasOp(faded.data.els, len(faded.data), kOpOpacity));
}

// A line ends where it says unless the file asks for round ends.
static void LineEndsAreRoundOnlyWhenAsked() {
    const char* path = "<path d=\"M2 3 L4 5\"/>";
    DrawOpsBuilder flat, round;
    Encode("fill=\"none\" stroke=\"red\"", path, &flat);
    Encode("fill=\"none\" stroke=\"red\" stroke-linecap=\"round\"", path,
           &round);
    utassert(HasOp(flat.data.els, len(flat.data), kOpStrokeRound));
    utassert(!HasOp(round.data.els, len(round.data), kOpStrokeRound));
}

static void ShapePaintOverridesRootPaint() {
    DrawOpsBuilder b;
    utassert(SvgToDrawOps(StrL("<svg viewBox=\"0 0 24 24\" fill=\"none\" "
                               "stroke=\"currentColor\">"
                               "<path d=\"M2 3 L4 5\" fill=\"#ff0000\" "
                               "stroke=\"none\"/>"
                               "<path d=\"M6 7 L8 9\" fill=\"none\" "
                               "stroke=\"currentColor\"/></svg>"),
                          &b));
    utassert(HasOp(b.data.els, len(b.data), kOpFillPath));
    utassert(HasOp(b.data.els, len(b.data), kOpStrokePath));

    DrawOpsBuilder none;
    utassert(SvgToDrawOps(StrL("<svg viewBox=\"0 0 24 24\" fill=\"none\" "
                               "stroke=\"none\">"
                               "<path d=\"M2 3 L4 5\"/></svg>"),
                          &none));
    utassert(!HasOp(none.data.els, len(none.data), kOpFillPath));
    utassert(!HasOp(none.data.els, len(none.data), kOpStrokePath));
}

// The badges at the top of the story's README are their labels and nothing
// else: three plates of colour and a word on each. Nothing under
// assets/icons has a <text>, so a run of glyphs had no way through the
// converter at all and a badge came out as an empty plate.
static bool FirstText(const uint8_t* p, int len, float* x, float* y,
                      float* size, float* textLen, uint32_t* flags, char* out,
                      int outN) {
    const uint8_t* end = p + len;
    while (p + 2 <= end) {
        uint16_t op;
        memcpy(&op, p, 2);
        p += 2;
        if (op == kOpEnd) {
            return false;
        }
        if (op == kOpText) {
            if (p + 18 > end) {
                return false;
            }
            memcpy(x, p, 4);
            memcpy(y, p + 4, 4);
            memcpy(size, p + 8, 4);
            memcpy(textLen, p + 12, 4);
            memcpy(flags, p + 16, 4);
            uint16_t n;
            memcpy(&n, p + 20, 2);
            int copy = n < outN - 1 ? n : outN - 1;
            memcpy(out, p + 22, (size_t)copy);
            out[copy] = 0;
            return true;
        }
        if (op >= sizeof(kOpArgs)) {
            return false;
        }
        p += kOpArgs[op] * 4;
    }
    return false;
}

static void ATextRunIsReadAndPlaced() {
    // shields.io's shape: the presentation is on the groups around the
    // element that holds the word, and scale(.1) is what turns a font-size of
    // 110 into eleven pixels.
    DrawOpsBuilder b;
    utassert(SvgToDrawOps(
        StrL("<svg width=\"102\" height=\"20\">"
             "<g fill=\"#fff\" text-anchor=\"middle\" font-size=\"110\">"
             "<g transform=\"scale(.1)\">"
             "<text x=\"295\" y=\"140\" textLength=\"470\">crates.io</text>"
             "</g></g></svg>"),
        &b));
    float x = 0, y = 0, size = 0, tlen = 0;
    uint32_t flags = 0;
    TempStr text = AllocStrTemp(63);
    text.s[0] = 0;
    utassert(FirstText(b.data.els, len(b.data), &x, &y, &size, &tlen, &flags,
                       text.s, len(text) + 1));
    utassert(StrEq(Str(text.s), StrL("crates.io")));
    utassertnear(x, 29.5f);
    utassertnear(y, 14.f);
    utassertnear(size, 11.f);
    utassertnear(tlen, 47.f);
    utassert((flags & kTextAnchorMask) == kTextAnchorMiddle);

    // The word may sit in a <tspan> and the colour on the <text> around it,
    // which is the GitHub Actions badge.
    DrawOpsBuilder nested;
    utassert(SvgToDrawOps(StrL("<svg width=\"90\" height=\"20\">"
                               "<g font-size=\"11\">"
                               "<text fill=\"#FFFFFF\">"
                               "<tspan x=\"22\" y=\"14\">CI</tspan>"
                               "</text></g></svg>"),
                          &nested));
    utassert(FirstText(nested.data.els, len(nested.data), &x, &y, &size, &tlen,
                       &flags, text.s, len(text) + 1));
    utassert(StrEq(Str(text.s), StrL("CI")));
    utassertnear(x, 22.f);
    utassertnear(y, 14.f);
    utassertnear(size, 11.f);
    // The <text> named a colour, so the run carries it rather than the
    // caller's.
    uint32_t c = 0;
    utassert(FirstColor(nested.data.els, len(nested.data), &c));

    // A run under a filter is a drop shadow this cannot blur: drawing it
    // sharp would print the word twice.
    DrawOpsBuilder shadow;
    utassert(!SvgToDrawOps(
        StrL("<svg width=\"90\" height=\"20\">"
             "<g font-size=\"11\">"
             "<text x=\"1\" y=\"2\" filter=\"url(#blur)\">CI</text>"
             "</g></svg>"),
        &shadow));

    // A <text> that only wraps another element contributes no run of its own.
    DrawOpsBuilder wrapper;
    utassert(SvgToDrawOps(StrL("<svg width=\"90\" height=\"20\">"
                               "<g font-size=\"11\"><text x=\"1\" y=\"2\">\n  "
                               "<tspan x=\"5\" y=\"6\">CI</tspan>\n"
                               "</text></g></svg>"),
                          &wrapper));
    utassert(FirstText(wrapper.data.els, len(wrapper.data), &x, &y, &size,
                       &tlen, &flags, text.s, len(text) + 1));
    utassert(StrEq(Str(text.s), StrL("CI")));
    utassertnear(x, 5.f);
    utassertnear(y, 6.f);
}

// Every icon in the generated table, reconverted from its file.
static void GeneratedTableMatchesReader() {
    AssetsAddDefaultRoots({});
    if (AssetsRootCount() == 0) {
        // Built somewhere without the tree beside it; the table is still
        // compiled in and the examples still draw, there is just nothing to
        // compare it against.
        return;
    }
    utassert(kAssetIconsCount > 0);
    // The names run parallel to the table; a name without a row, or a row
    // without a name, would put every icon after it on the wrong bytes.
    utassert(SeqStrCount(kAssetIconNames) == kAssetIconsCount);
    int checked = 0;
    Str prev = {};
    for (int i = 0; i < kAssetIconsCount; i++) {
        const AssetIcon& e = kAssetIcons[i];
        Str name = SeqStrByIndex(kAssetIconNames, i);
        utassert(len(name) > 0);
        // Name order, which is what makes the generated file's diff readable.
        if (i > 0) {
            utassert(StrCmp(prev, name) < 0);
        }
        prev = name;
        utassert(e.offset >= 0 && e.len > 0 &&
                 e.offset + e.len <= kAssetIconsDataLen);
        // And the run answers for itself: the name at i finds row i.
        int found = 0;
        utassert(AssetIconFind(name, &found) == kAssetIconsData + e.offset);
        utassert(found == e.len);

        TempStr path = fmt("icons/%s.svg", name);
        TempStr xml = AssetsLoadTextTemp(path);
        if (!xml.s) {
            continue;
        }
        DrawOpsBuilder b;
        utassert(SvgToDrawOps(xml, &b));
        utassert(SameOps(kAssetIconsData + e.offset, e.len, b.data.els,
                         len(b.data), name.s));
        checked++;
    }
    // The table came from that directory; if none of it could be read the
    // comparison above proved nothing.
    utassert(checked == 0 || checked == kAssetIconsCount);
}

// An arc's two flags are single characters that may run into the number
// after them, as Lucide's book-open.svg writes "a2 2 0 0022 17"; read as
// numbers, "0022" swallowed the end point and the path stopped there.
static void ArcFlagsMayRunIntoTheNextNumber() {
    DrawOpsBuilder packed;
    utassert(SvgToDrawOps(StrL("<svg viewBox=\"0 0 24 24\"><path "
                               "d=\"M20 19a2 2 0 0022 17V5\"/></svg>"),
                          &packed));
    DrawOpsBuilder spaced;
    utassert(SvgToDrawOps(StrL("<svg viewBox=\"0 0 24 24\"><path "
                               "d=\"M20 19a2 2 0 0 0 22 17V5\"/></svg>"),
                          &spaced));
    utassert(len(spaced.data) > 0);
    utassert(SameOps(spaced.data.els, len(spaced.data), packed.data.els,
                     len(packed.data), "arc flags"));
}

// gpui/src/svg_renderer.rs renders_gzip_compressed_svg. Compare the
// portable draw stream for a compressed and an uncompressed SVG.
static void GzipCompressedSvgPreservesTheDrawing() {
    Str svg = StrL(
        "<svg width=\"3\" height=\"2\"><rect width=\"3\" "
        "height=\"2\"/></svg>");
    Str compressed;
    utassert(base::ZlibDeflate(svg, true, &compressed));
    if (!compressed.s) {
        return;
    }

    DrawOpsBuilder plain;
    DrawOpsBuilder inflated;
    utassert(SvgToDrawOps(svg, &plain));
    utassert(SvgToDrawOps(compressed, &inflated));
    utassert(SameOps(plain.data.els, len(plain.data), inflated.data.els,
                     len(inflated.data), "gzip SVG"));

    // Files compressed by the gzip utility may carry a file name or comment.
    compressed.s[3] = 8 | 16;
    StrBuilder named;
    named.Append(Str(compressed.s, 10));
    named.Append(StrL("image.svg\0comment\0"));
    named.Append(Str(compressed.s + 10, len(compressed) - 10));
    DrawOpsBuilder namedOps;
    utassert(SvgToDrawOps(Str(named.els, len(named)), &namedOps));
    utassert(SameOps(plain.data.els, len(plain.data), namedOps.data.els,
                     len(namedOps.data), "gzip SVG with name"));

    named.els[len(named) - 1] ^= 0x01;
    DrawOpsBuilder invalid;
    utassert(!SvgToDrawOps(Str(named.els, len(named)), &invalid));
    StrFree(compressed);
}

// The wasm suite runs under node, which has no canvas to draw on.
#if !GPUI_OS_WASM
// The pixels of `svg` in white on nothing, drawn `px` square.
static void DrawSquare(PaintApp* pa, Str svg, int px, bool snap,
                       Vec<uint8_t>* out) {
    VecReset(*out);
    VecAppendBlanks(*out, px * px * 4);
    SvgSetSnapStrokes(snap);
    utassert(SvgRasterizeXml(pa, svg, px, Rgba{255, 255, 255, 255}, out->els));
    SvgSetSnapStrokes(false);
}

// A 1 unit stroke of a 24 unit icon drawn 20 wide is 0.83 of a pixel and lies
// across two of them, so it came out faint. Fitted, each line covers whole
// pixels: one at 1x, two at 2x.
static void SnappedStrokesCoverWholePixels() {
    Str svg = StrL(
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" "
        "stroke-width=\"1\"><path d=\"M4 5H20M4 12H20M4 19H20\"/></svg>");
    PaintApp* pa = PaintAppNew();
    utassert(pa);
    Vec<uint8_t> bits;
    for (int scale = 1; scale <= 2; scale++) {
        int px = 20 * scale;
        for (int snap = 0; snap < 2; snap++) {
            DrawSquare(pa, svg, px, snap != 0, &bits);
            int full = 0, partial = 0;
            for (int y = 0; y < px; y++) {
                int a = bits[(y * px + px / 2) * 4 + 3];
                full += a >= 250 ? 1 : 0;
                partial += a > 5 && a < 250 ? 1 : 0;
            }
            if (snap) {
                utassert(full == 3 * scale && partial == 0);
            } else {
                utassert(partial > 0);
            }
        }
    }
    // A small circle stays round, also when a straight line shares a side
    // with it (Tabler's device-floppy).
    Str floppy = StrL(
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" "
        "stroke-width=\"1\"><path d=\"M10 14a2 2 0 1 0 4 0a2 2 0 1 0 -4 "
        "0\"/><path d=\"M14 4v4h-6v-4\"/></svg>");
    DrawSquare(pa, floppy, 40, true, &bits);
    double sum = 0, mx = 0, my = 0, xx = 0, yy = 0;
    for (int y = 17; y < 40; y++) {
        for (int x = 0; x < 40; x++) {
            double a = bits[(y * 40 + x) * 4 + 3];
            sum += a;
            mx += a * x;
            my += a * y;
            xx += a * x * x;
            yy += a * y * y;
        }
    }
    utassert(sum > 0);
    double spreadX = xx / sum - (mx / sum) * (mx / sum);
    double spreadY = yy / sum - (my / sum) * (my / sum);
    utassert(fabs(spreadX / spreadY - 1) < 0.05);
    PaintAppFree(pa);
}
#endif

void TestDrawOps() {
    TestSuite("DrawOps");
#if !GPUI_OS_WASM
    SnappedStrokesCoverWholePixels();
#endif
    BuilderRoundTrip();
    ShortStreamStops();
    AGroupTransformMovesWhatIsInsideIt();
    AnEllipseIsDrawnAndIsNotAStadium();
    AShapeKeepsTheColourItIsStrokedWith();
    ShapePaintOverridesRootPaint();
    ColoursAreReadHoweverTheyAreWritten();
    LineEndsAreRoundOnlyWhenAsked();
    StrokeWidthIsSvgsAndIsReadPerShape();
    ATextRunIsReadAndPlaced();
    ArcFlagsMayRunIntoTheNextNumber();
    GzipCompressedSvgPreservesTheDrawing();
    GeneratedTableMatchesReader();
}
