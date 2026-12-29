#ifndef GPUI_COMPONENT_SHELL_MEDIA_MOD_H_
#define GPUI_COMPONENT_SHELL_MEDIA_MOD_H_

// crates/component-shell/src/shell/media/: renderable media bindings with
// closed resource and retained-state contracts. What the modules' own tests
// and the public-host probe reach.

#include "component_shell/support.h"
#include "shell/input_tokens.h"

namespace gpui::component_shell::media::image {

// asset_path: the trimmed path when it stays beneath the application asset
// root, else false with Rust's message in `error`.
bool AssetPath(Str path, Str* out, Str* error);

} // namespace gpui::component_shell::media::image

namespace gpui::component_shell::media::editor {

// Rust's `Entity<EditorState>`. The port's EditorState is the retained
// InputState in its editor mode, and the syntax language the Rust state
// carries is kept beside it, since here the Editor frame value is what binds
// a language to the state.
using EditorStateValue = shell::EditorStateValue;

// require_leaf: "Editor does not accept children".
bool RequireLeaf(int children, Str* error);

} // namespace gpui::component_shell::media::editor

namespace gpui::component_shell::media::diff {

// require_leaf: "Diff does not accept children".
bool RequireLeaf(int children, Str* error);

} // namespace gpui::component_shell::media::diff

namespace gpui {
class Capabilities;
}

namespace gpui::component_shell::media::webview {

// webview.rs `may_load`: `about:` (the engine's blank page) or a GET the
// creating script's grant would allow fetch to make. Engine navigations
// only; a script's own address goes through WebUrlAccepted.
bool MayLoadDocument(const Capabilities& capabilities, Str url);
// require_url. On refusal `error` is the message, not owned. `about:` is
// refused: a script running in one could request any address from it.
bool WebUrlAccepted(const Capabilities& capabilities, Str url,
                    const char* context, Str* error);
// require_page: script runs only in a document the grant would GET.
bool WebPageAccepted(const Capabilities& capabilities, Str url,
                     const char* context, Str* error);

} // namespace gpui::component_shell::media::webview
#endif // GPUI_COMPONENT_SHELL_MEDIA_MOD_H_
