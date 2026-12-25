#ifndef GPUI_SHELL_MATERIALIZE_H_
#define GPUI_SHELL_MATERIALIZE_H_

#include "shell/runtime.h"

namespace gpui {

// Replays one immutable script snapshot into the ordinary native element
// tree. This function does not enter QuickJS; callbacks only carry ids back
// to ScriptView for a later event dispatch.
El* ShellMaterialize(Ctx* cx, ShellRuntime* runtime,
                     const RenderSnapshot* snapshot,
                     ShellError* error = nullptr, bool retainSpinners = false);
El* ShellMaterializeSpec(Ctx* cx, ShellRuntime* runtime,
                         const shell::SpecArena* specs, shell::SpecId root,
                         ShellError* error = nullptr);
// materialize.rs `try_materialize`: the same eager tree, for a source check.
// A registered component that fails still leaves its "Failed to render X"
// stand-in, but the first such failure is also answered in `error` as
// "failed to materialize `X`: why", and the result is null.
El* ShellTryMaterialize(Ctx* cx, ShellRuntime* runtime,
                        const RenderSnapshot* snapshot, ShellError* error);
// A node's own style methods and motions, applied to `target`: what a
// registered component takes as its style.
void ShellApplyNodeStyle(Ctx* cx, const shell::SpecArena* specs,
                         shell::SpecId id, El* target,
                         ShellError* error = nullptr);

// The order a `list` looks for the item that was at `index` after the count
// went from `oldCount` to `newCount`: that index, then the index shifted by
// how many items were added or removed, then outward. Every index below
// `newCount` comes up once. `ListKeySearchNext` returns -1 when it is done.
struct ListKeySearch {
    int index = 0;
    int newCount = 0;
    int shifted = -1;
    int phase = 0;
    int distance = 1;
    int maxDistance = 0;
    int side = 0;
};

void ListKeySearchInit(ListKeySearch* search, int index, int oldCount,
                       int newCount);
int ListKeySearchNext(ListKeySearch* search);

namespace shell {

// path.rs NativePath::new's dash array. Each `dash_array` call replaces the
// one before, as on GPUI's PathBuilder, so the last call decides the pattern;
// empty is a solid stroke.
void PathDashArray(Arena* a, const SpecNode* node, ArenaVec<float>* out);

// materialize/text_view.rs, the seams its tests reach.

// image_url: whether a document image at `url` may be requested at all — an
// absolute http(s) URL with no credentials that the grant allows a GET to.
bool TextViewImageUrl(const Capabilities& capabilities, Str url);

struct TextViewImageResponse {
    bool ok = false;
    // Borrowed for the callback.
    Str bytes = {};
};

// IMAGE_TIMEOUT: one deadline over a document image's whole load, every
// redirect hop included.
constexpr double kTextViewImageTimeoutSecs = 30;

// request_image: GETs `url` without its fragment, re-authorizing every
// redirect, and answers the body of a success status within the 8 MiB limit.
// False, with no callback and no request, for a URL TextViewImageUrl refuses.
// The walk fails once TimeNow() passes `deadline` (which may be negative,
// see FetchRequest::deadline); 0 means kTextViewImageTimeoutSecs from now.
bool TextViewImageRequest(const Capabilities& capabilities, Str url,
                          Func1<TextViewImageResponse> done,
                          double deadline = 0);

// refuse_svg_file_references: an SVG with an `<image>` naming anything but a
// data URL, which a document image is refused for.
bool TextViewSvgReferencesFile(Str bytes);

} // namespace shell
} // namespace gpui
#endif // GPUI_SHELL_MATERIALIZE_H_
