# gpui's own examples, ported

zed-industries/zed ships a set of examples under `crates/gpui/examples` that use
nothing but gpui itself: no component library, no theme. This directory ports
them, one file per example, so the runtime can be exercised on its own terms.

Build and run one with:

```sh
bun cmd/build.ts -rel gpui/<name>
bun cmd/run.ts -rel gpui/<name>
```

Screenshots live in `docs/gpui-<name>.png` (dashes for underscores).

## Ported (27)

| example | file | screenshot |
| --- | --- | --- |
| active_state_bug | `active_state_bug.cpp` | `docs/gpui-active-state-bug.png` |
| anchor | `anchor.cpp` | `docs/gpui-anchor.png` |
| animation | `animation.cpp` | `docs/gpui-animation.png` |
| drag_drop | `drag_drop.cpp` | `docs/gpui-drag-drop.png` |
| focus_visible | `focus_visible.cpp` | `docs/gpui-focus-visible.png` |
| gradient | `gradient.cpp` | `docs/gpui-gradient.png` |
| grid_layout | `grid_layout.cpp` | `docs/gpui-grid-layout.png` |
| hello_world | `hello_world.cpp` | `docs/gpui-hello-world.png` |
| list_example | `list_example.cpp` | `docs/gpui-list-example.png` |
| mouse_pressure | `mouse_pressure.cpp` | `docs/gpui-mouse-pressure.png` |
| on_window_close_quit | `on_window_close_quit.cpp` | `docs/gpui-on-window-close-quit.png` |
| opacity | `opacity.cpp` | `docs/gpui-opacity.png` |
| ownership_post | `ownership_post.cpp` | headless; prints `ok` |
| painting | `painting.cpp` | `docs/gpui-painting.png` |
| pattern | `pattern.cpp` | `docs/gpui-pattern.png` |
| popover | `popover.cpp` | `docs/gpui-popover.png` |
| scrollable | `scrollable.cpp` | `docs/gpui-scrollable.png` |
| set_menus | `set_menus.cpp` | `docs/gpui-set-menus.png` |
| shadow | `shadow.cpp` | `docs/gpui-shadow.png` |
| tab_stop | `tab_stop.cpp` | `docs/gpui-tab-stop.png` |
| text_layout | `text_layout.cpp` | `docs/gpui-text-layout.png` |
| text_wrapper | `text_wrapper.cpp` | `docs/gpui-text-wrapper.png` |
| tree | `tree.cpp` | `docs/gpui-tree.png` |
| uniform_list | `uniform_list.cpp` | `docs/gpui-uniform-list.png` |
| window | `window.cpp` | `docs/gpui-window.png` |
| window_movable | `window_movable.cpp` | `docs/gpui-window-movable.png` |
| window_positioning | `window_positioning.cpp` | `docs/gpui-window-positioning.png` |

`tree` reads `GPUI_TREE_DEPTH` for its nesting depth; `ownership_post` opens no
window at all, it is about entity ownership and prints its result.

## Not ported (17 of 44)

| example | why |
| --- | --- |
| text | needs the rich `StyledText` element and its measurement |
| data_table | needs the table/virtualised grid surface |
| input | needs the input element and its editor state |
| window_shadow | needs client-side decorations and the platform resize paths |
| svg_animation | needs animated SVG, which `docs/port-status.md` records as unported |
| move_entity_between_windows | needs two windows with entity hand-off |
| image_gallery | needs the example's own `image/` assets and the asset source |
| image_loading | needs async image fetch through an asset source |
| gif_viewer | needs animated GIF decode |
| a11y | needs the accessibility tree exposed for introspection |
| testing | the `#[gpui::test]` harness already exists here as `src/gpui/test_app.h` and `tests/` |
| toggle_headless | the headless window harness above covers it |
| paths_bench | a benchmark; `bench/` already measures path work |
| layer_shell | Wayland layer-shell protocol only |
| native_view | embeds a native OS view (AppKit / HWND) |
| native_view_appkit_field | the same, AppKit `NSView` |
| system_notifications | OS notification API |

The first six are the ones worth doing next: each needs a gpui feature ported
first, the way this batch needed stroke styles, dashed paths, SVG sources, the
display work area and client-side scroll containers.
