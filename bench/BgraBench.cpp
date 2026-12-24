// bun cmd/bench.ts -n=61 bgra
// Compare the same pixels against the original portable loops with the
// compiler's normal auto-vectorization enabled. Exclude image allocation.
#define GPUI_INCLUDE_PRIVATE_API 1
#include "Bench.h"

namespace {
struct BgraCase {
    int w;
    int stride;
    BgraFormat format;
    uint8_t* src;
    uint8_t* dst;
};

void Convert(BgraCase* c) {
    PaintCopyBgraRows(c->dst, c->w * 4, c->src, c->stride, c->w, c->w,
                      c->format);
}

void Portable(BgraCase* c) {
    int w = c->w;
    int stride = c->stride;
    BgraFormat format = c->format;
    const uint8_t* src = c->src;
    uint8_t* dst = c->dst;
    for (int y = 0; y < w; y++) {
        const uint8_t* s = src + y * stride;
        uint8_t* d = dst + y * w * 4;
        if (format == BgraFormat::Bgr24) {
            for (int x = 0; x < w; x++, s += 3, d += 4) {
                d[0] = s[0];
                d[1] = s[1];
                d[2] = s[2];
                d[3] = 255;
            }
        } else {
            for (int x = 0; x < w; x++, s += 4, d += 4) {
                int a = s[3];
                d[0] = (uint8_t)((s[0] * a + 127) / 255);
                d[1] = (uint8_t)((s[1] * a + 127) / 255);
                d[2] = (uint8_t)((s[2] * a + 127) / 255);
                d[3] = s[3];
            }
        }
    }
}
} // namespace

void BenchBgra() {
    const char* group = "bgra";
    if (!BenchWanted(group, "")) return;
    for (int w = 512; w <= 2048; w *= 4) {
        Vec<uint8_t> src, dst, expected;
        int bytes = w * w * 4;
        if (!VecResize(src, bytes) || !VecResize(dst, bytes) ||
            !VecResize(expected, bytes)) {
            abort();
        }
        for (int i = 0; i < bytes; i++) src.els[i] = (uint8_t)(i * 73 + i / 4);
        for (int bpp = 3; bpp <= 4; bpp++) {
            bool bgr = bpp == 3;
            BgraCase c = {w, w * bpp, bgr ? BgraFormat::Bgr24 : BgraFormat::Straight,
                          src.els, dst.els};
            auto portable = MkFunc0(Portable, &c);
            auto convert = MkFunc0(Convert, &c);
            c.dst = expected.els;
            Portable(&c);
            c.dst = dst.els;
            Convert(&c);
            if (memcmp(expected.els, dst.els, bytes) != 0) abort();
            BenchCase(group, bgr ? "BGR24 portable" : "straight portable",
                      "width", w, {}, portable);
            BenchCase(group, bgr ? "BGR24 GPUI" : "straight GPUI",
                      "width", w, {}, convert);
        }
        VecReset(src);
        VecReset(dst);
        VecReset(expected);
    }
}
