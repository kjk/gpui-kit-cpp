/* gpui's tree example, ported: zed-industries/zed,
   crates/gpui/examples/tree.rs.

   A div with a deep children hierarchy -- `GPUI_TREE_DEPTH` nested boxes,
   cycling red / blue / green / yellow, two DIPs of padding each. It is a
   layout stress case: one element per level, no content. */

#include "gpui.h"

#include <stdlib.h>

using namespace gpui;

struct Tree {
    static El* Render(Tree*, Ctx* cx) {
        int depth = 50;
        if (const char* env = getenv("GPUI_TREE_DEPTH")) {
            char* end = nullptr;
            long v = strtol(env, &end, 10);
            // Rust parses the whole value as u64, so only a complete
            // non-negative number counts; 0 is a depth of its own — one box —
            // not "unset".
            if (end && end != env && *end == '\0' && v >= 0) {
                depth = (int)v;
            }
        }
        const uint32_t colors[4] = {0xff0000, 0x0000ff, 0x00ff00, 0xffff00};
        El* inner = Div(cx->a)->Pad(2)->Bg(Background{RgbaHex(colors[0])});
        for (int i = 1; i <= depth; i++) {
            inner = Div(cx->a)
                        ->Pad(2)
                        ->Bg(Background{RgbaHex(colors[i % 4])})
                        ->Child(inner);
        }
        return inner;
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    return AppRunView(StrL("tree"), 300, 300, EntityNew<Tree>(app).id, app,
                      WinOpts{});
}
