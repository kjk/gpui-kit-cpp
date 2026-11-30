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

| example | file |
| --- | --- |
| active_state_bug | `active_state_bug.cpp` |
| anchor | `anchor.cpp` |
| animation | `animation.cpp` |
| drag_drop | `drag_drop.cpp` |
| focus_visible | `focus_visible.cpp` |
| gradient | `gradient.cpp` |
| grid_layout | `grid_layout.cpp` |
| hello_world | `hello_world.cpp` |
| list_example | `list_example.cpp` |
| mouse_pressure | `mouse_pressure.cpp` |
| on_window_close_quit | `on_window_close_quit.cpp` |
| opacity | `opacity.cpp` |
| ownership_post | `ownership_post.cpp` |
| painting | `painting.cpp` |
| pattern | `pattern.cpp` |
| popover | `popover.cpp` |
| scrollable | `scrollable.cpp` |
| set_menus | `set_menus.cpp` |
| shadow | `shadow.cpp` |
| tab_stop | `tab_stop.cpp` |
| text_layout | `text_layout.cpp` |
| text_wrapper | `text_wrapper.cpp` |
| tree | `tree.cpp` |
| uniform_list | `uniform_list.cpp` |
| window | `window.cpp` |
| window_movable | `window_movable.cpp` |
| window_positioning | `window_positioning.cpp` |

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
