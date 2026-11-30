# Rust gpui examples: what is done, what is left, and how to continue

This note has two jobs. First, it records this round of work — porting the Rust
gpui examples while putting every primitive back where Rust keeps it. Second, it
lists every example that is not ported yet, what each one is missing, why it was
left out of this round, and how it should be approached.

- Upstream: `crates/gpui/examples` from `zed-industries/zed` at the pin
  recorded in `cmd/run.ts` (`zedGpui`):
  `f126950f9d3b62666f97437ae5d4ccac2272c4db`, dated 2026-11-22
  ("Stop two clients from fighting over one remote server (#67336)"), with
  `gpui-pre` 0.3.14 as the crate version.
- Local copy: `D:\mmgame\zed-examples`. It is the contents of that directory
  copied flat (the upstream `README.md` is there; the `.rs` files sit at the
  top). It is **not** a git checkout — `git rev-parse` fails there — so the pin
  above, not the directory, is the version of record. Re-extract from
  `gh api repos/zed-industries/zed/contents/crates/gpui/examples?ref=<sha>` if
  the copy is ever in doubt.
- Evidence screenshots: `docs/gpui-*.png`
- Deliberate differences: `port-status.md`
- Per-example checklist: `zed-examples/PORT-PLAN.md`

> A note on the count. This extract has **44 `.rs` example files** in
> `crates/gpui/examples` (no subdirectories, matching the pin above). If you
> count 49, that is a different upstream revision or a count that includes
> support files. Re-check with
> `Get-ChildItem D:\mmgame\zed-examples\*.rs | Measure-Object`. Everything
> below uses the 44 names from this tree.

---

## 1. Why

### 1.1 The goal

Port every example that ships with Rust's gpui. The examples are the acceptance
surface for gpui's public API: each one uses nothing but gpui, so an example that
can be written verbatim proves the API exists in the C++ port and has the same
shape.

### 1.2 The layering rule

Rust layers these crates like this:

```
gpui                      (primitives: element tree, paint, animation,
                           springs, list elements, windows)
  └── crates/base         (unstyled component primitives)
        └── crates/ui     (themed widgets)
              └── examples / story / showcase
```

Examples depend on gpui alone. The port mirrors that with `src/gpui`,
`src/base`, `src/ui` and `examples/`, and an example includes only `gpui.h`.

### 1.3 The layering was inverted, so it was fixed first

An audit found primitives living in `src/base` because base happened to use them
first: the list elements (`UniformListEl` / `ListEl`), the easings
(`EaseQuadratic` and friends), `Animation` / `WithAnimation`, and the spring
(`Spring` / `SpringStep`). The consequence was that an example written the Rust
way had to reach into base, and gpui itself did not own what Rust says it owns.

Upstream says the same thing:

- `crates/base/src/motion.rs:8` — `use gpui::{SpringConfig, SpringState, SpringTarget};`
- `crates/base/src/animation.rs:3` — `use gpui::{Animation, AnimationExt};`

Base only *orchestrates* those primitives (policy types such as `SpringValue`
and `SpringSeed`, `EffectTransition`, the motion timeline). So the order for this
round was: move the primitives into `src/gpui`, leave base with its own curves,
`Lerp`, `EffectTransition` and spring policy, and only then write examples. Every
example in this batch is therefore "gpui primitives plus example code" — it does
not depend on base internals.

---

## 2. What is done

### 2.1 Primitives (all in `src/gpui`)

| Primitive | Location | Notes |
|---|---|---|
| `UniformListEl` / `ListEl` | `src/gpui/elements_list.cpp` | Virtualised list engine (visible rows, `ListScroll` reporting); moved out of base |
| Easings (`EaseFn`) | `src/gpui/gpui.h`, `window_common.cpp` | `EaseLinear/Quadratic/InOutQuad/OutQuint/Bounce/BounceInOut` |
| `Animation` / `WithAnimation` | same | `.Repeat()`, `.WithEasing()`, state keyed by id |
| `Spring` / `SpringState` / `SpringAdvance` | same | Analytic step, retargetable, `MotionResult` |
| `SpringConfig` / `SpringAnimation` / `WithSpring` | same | gpui's `with_spring(id, spring.to(v), apply)` |
| `SvgEl(path[, size])` | `gpui.h`, `gpui.cpp` | gpui's `svg(assetPath)`, sharing the compiled-icon cache |
| `El::Shadow2xs()` .. `Shadow2xl()` | same | Tailwind shadow scale; `Radius(kRadiusFull)` |
| `PathBuilder` (+ `PathBuilderDash`) | `src/gpui/path_builder.cpp` | Records segments, builds at paint time; SVG elliptical arcs, polygons, translate/scale, dashes, bounds |
| Public paint declarations | `gpui.h`, paths section | `PathFill` / `PathStroke` / `PathFillGradient` / `CanvasFillRect` / `CanvasLine`, so a `gpui.h`-only example can paint in a canvas |
| `WinOpts::movable` / `appOwnsTitlebarDrag` | platform files | Window movability (Windows `HTCLIENT`; macOS `setMovable:NO`; `AppDrag` refuses everywhere) |
| `AppDisplayCount` / `AppDisplayBoundsAt` | platform files | `cx.displays()` |
| `WindowResize` / `AppHide` / `AppUnhide` | platform files | `window.resize()`, `cx.hide()` / `cx.activate(false)` |

Kept in base on purpose: `CubicBezier` / `UnclampedCubicBezier` / `EaseOutCubic`
/ `EaseInCubic` / `EaseInOutCubic` / `ClampF01` / `Lerp*` / `EffectTransition`,
and the spring policy — `SpringValue` / `SpringSeed` / `MotionSlot` / `MotionNow`
/ `MotionWantsFrame`.

### 2.2 Examples (27 ported, all in `examples/gpui/`, each with a `docs/gpui-*.png`)

Ported in this round:

| Example | Rust | Notes |
|---|---|---|
| `shadow` | `shadow.rs` | Shape/preset/blur/spread/direction/multiple/inset rows, scrollable |
| `animation` | `animation.rs` | Spring retargeting, damping slider, forever-turning SVG |
| `painting` | `painting.rs` | PathBuilder shape set, pie chart, gradient band, freehand strokes, dashed/Scribble/Grid/Clear |
| `gradient` | `gradient.rs` | 15 gradient panels plus a canvas path gradient (sRGB) |
| `window_movable` | `window_movable.rs` | Four windows, four movability combinations |
| `window_positioning` | `window_positioning.rs` | Eight popups per display |
| `window` | `window.rs` | Thirteen window-option buttons, prompts, hide, resize |
| `opacity` | `opacity.rs` | Opacity cascade plus click-driven frame animation (icons stand in for the example images) |

Ported in earlier batches: `pattern`, `on_window_close_quit`, `set_menus`,
`drag_drop`, `list_example`, `popover`, `anchor`, `focus_visible`, `tab_stop`.

Ported before that: `hello_world`, `active_state_bug`, `grid_layout`,
`scrollable`, `text_layout`, `text_wrapper`, `mouse_pressure`, `ownership_post`,
`tree`, `uniform_list`.

### 2.3 Verification

- `bun cmd/test.ts -rel` → **ok: 586228 checks**. New suites: `PathBuilderTests`,
  `AnimationTests`, `FocusVisibleTests`, `TabStopTests`, `DragDropTests`,
  `UniformListTests`, `MousePressureTests`, `TextStyleTests`.
- `cmd/audit-port.ts` → 152 full / 0 partial / 11 adapters / 1 excluded.
- Every new example builds alone with `bun cmd/build.ts -rel gpui/<name>`
  (`/W4 /WX`) and was captured with `bun cmd/shot.ts`. Captures are byte-stable
  except `animation`, whose SVG is at a different phase each run.
- `story` and `showcase` still build after the `gpui.h` and `WinOpts` changes.

---

## 3. What is left

Seventeen of the 44 are not ported (there is no `.cpp` of that name in
`examples/gpui/`):

```
a11y  data_table  gif_viewer  image_gallery  image_loading  input  layer_shell
move_entity_between_windows  native_view  native_view_appkit_field  paths_bench
svg_animation  system_notifications  testing  text  toggle_headless  window_shadow
```

Grouped by what each one is missing:

### 3.1 Needs new paint or window architecture (deliberately not touched this round)

| Example | Missing | Why it was left out |
|---|---|---|
| `window_shadow` | `WindowDecorations`, `HitboxBehavior` (per-region drag/resize/button hit testing), a frameless window with a self-drawn shadow | Touches window creation and hit testing on all four backends; not an example problem but a missing window-decoration layer |
| `svg_animation` | The retained-scene path (`gpui/scene.h`) that changes only a transform instead of rebuilding the element tree | Touches the scene cache and the paint layer. The ordinary "rebuild the element every frame" animation already works (see `animation.cpp`), but this example demonstrates the fast path |
| `layer_shell` | A Wayland layer-shell backend | The Linux port is X11-only; there is no Wayland backend |

### 3.2 Needs assets, image decoding or loading state

| Example | Missing |
|---|---|
| `gif_viewer` | Animated GIF decoding (per frame) and a repaint driver |
| `image_gallery` / `image_loading` | The example images themselves, plus asynchronous load/placeholder state (remote or large local images) |

`opacity` shows the policy for this case: when an asset is missing, stand in with
a compiled icon and record it in `port-status.md`. These three are different —
the images *are* the example, so a stand-in would remove the point. They wait for
assets and decoding.

### 3.3 Needs a public component surface

| Example | Missing |
|---|---|
| `text` | A reusable rich-text element surface in gpui (styles, wrapping, selection). The port has `TextView` in `base/text.h`, but the example includes only `gpui.h` |
| `input` | An input element/state surface in gpui (`InputState`, keys, selection, IME) |
| `data_table` | A table element surface in gpui (column widths, virtual rows, selection) |

These three are large "redraw a component using bare gpui" examples (13.7 KB,
30 KB and 17 KB of Rust). gpui needs to expose the element surface first, the way
this round did for animation, lists and paths. That is weeks of work, not
something to squeeze into an example-porting batch.

### 3.4 Platform-specific / host capability / test tooling

| Example | Missing |
|---|---|
| `native_view` / `native_view_appkit_field` | Embedding a platform native view (an AppKit control) |
| `system_notifications` | A system notification API |
| `a11y` | An accessibility tree (roles, labels, focus order) |
| `move_entity_between_windows` | Host semantics for moving an entity between windows (needs an upstream read) |
| `toggle_headless` | Headless window toggling (needs an upstream read) |
| `testing` | The test-support example (the port has `src/gpui/test_app.h`, so this can be rewritten) |
| `paths_bench` | A path stress benchmark (`PathBuilder` is ready, so this can be rewritten) |

> `move_entity_between_windows`, `toggle_headless`, `testing` and `paths_bench`
> look writable from their names and from what already exists, but the upstream
> sources have not been read line by line yet. Read them before starting.

### 3.5 Known deliberate differences (they affect visual parity)

| Difference | Where it is recorded |
|---|---|
| Gradients are sRGB only; `ColorSpace` / Oklab is not ported | `port-status.md` |
| Text decoration is `Underline()` only — no wave, thickness or colour | same |
| `Transformation` on an arbitrary subtree is not ported (rotation applies to icons/SVGs only) | same |
| Dashed strokes are drawn as lines (the backend path stroke has no dash array) | same |
| `opacity` uses icons in place of two example images | same |
| wasm display enumeration reports one screen | same |

---

## 4. How to continue

### 4.1 Order

1. **`testing`, `paths_bench`, `toggle_headless`** — small, quick to verify; write
   them if `test_app.h` and `PathBuilder` turn out to be enough.
2. **`window_shadow`** — add `WindowDecorations` and `HitboxBehavior` first, then
   the example.
3. **`svg_animation`** — add the "transform only" scene fast path first, then the
   example.
4. **`gif_viewer`, then `image_loading`, then `image_gallery`** — GIF decoding and
   assets first.
5. **`text`, `input`, `data_table`** — design the gpui-level surface for each
   before writing the example (weeks, not days).
6. **`layer_shell`** — a platform-scope decision: does the Linux port gain a
   Wayland backend?
7. **Platform-specific** (`native_view*`, `system_notifications`, `a11y`,
   `move_entity_between_windows`) — schedule against host capability.

### 4.2 The per-example loop this round used 17 times

1. Read the upstream `.rs`; note only the public APIs it uses.
2. Add whatever is missing in `src/gpui` (never in base/ui), and compile it
   under `/W4 /WX`.
3. Write `examples/gpui/<name>.cpp`, including only `gpui.h`.
4. `bun cmd/build.ts -rel gpui/<name>`, then `bun cmd/shot.ts` and a second
   capture to confirm stability.
5. Update `PORT-PLAN.md` (checkbox plus screenshot path) and `port-status.md`
   (deliberate differences).
6. If a primitive is new, add `tests/<Api>Tests.cpp` and register it in
   `tests/Test.h` and `tests.cpp`.
7. Run `bun cmd/test.ts -rel` and `cmd/audit-port.ts`.
8. Commit locally before moving on: one commit per example (`examples/gpui/<name>.cpp`
   plus its `docs/gpui-<name>.png`), and a separate commit for shared primitives
   when a batch needs them. Never leave a finished example uncommitted while the
   next one is started — local history is the checkpoint that a later audit or a
   `git checkout` can fall back on.

### 4.3 Acceptance criteria

- Build: zero warnings under `/W4 /WX`.
- Run: opens, does not crash; key interactions (click, drag, typing) checked by
  hand or with `cmd/shot.ts -click`.
- Looks: layout and colours match the Rust reference (`cmd/compare-*.ts` or by
  eye); any mismatch has a stated reason in `port-status.md`.
- Docs: `PORT-PLAN.md` checkbox and screenshot; `port-status.md` entry.

---

## Appendix: the 44 upstream examples

| # | Rust | C++ | Status |
|---|---|---|---|
| 1 | hello_world | hello_world.cpp | done |
| 2 | active_state_bug | active_state_bug.cpp | done |
| 3 | grid_layout | grid_layout.cpp | done |
| 4 | scrollable | scrollable.cpp | done |
| 5 | text_layout | text_layout.cpp | done |
| 6 | text_wrapper | text_wrapper.cpp | done |
| 7 | mouse_pressure | mouse_pressure.cpp | done |
| 8 | ownership_post | ownership_post.cpp | done |
| 9 | tree | tree.cpp | done |
| 10 | uniform_list | uniform_list.cpp | done |
| 11 | pattern | pattern.cpp | done |
| 12 | on_window_close_quit | on_window_close_quit.cpp | done |
| 13 | set_menus | set_menus.cpp | done |
| 14 | drag_drop | drag_drop.cpp | done |
| 15 | list_example | list_example.cpp | done |
| 16 | popover | popover.cpp | done |
| 17 | anchor | anchor.cpp | done |
| 18 | focus_visible | focus_visible.cpp | done |
| 19 | tab_stop | tab_stop.cpp | done |
| 20 | shadow | shadow.cpp | done |
| 21 | animation | animation.cpp | done |
| 22 | painting | painting.cpp | done |
| 23 | gradient | gradient.cpp | done |
| 24 | window_movable | window_movable.cpp | done |
| 25 | window_positioning | window_positioning.cpp | done |
| 26 | window | window.cpp | done |
| 27 | opacity | opacity.cpp | done |
| 28 | a11y | — | accessibility tree |
| 29 | data_table | — | component surface |
| 30 | gif_viewer | — | GIF decoding |
| 31 | image_gallery | — | assets / loading |
| 32 | image_loading | — | assets / loading |
| 33 | input | — | component surface |
| 34 | layer_shell | — | Wayland backend |
| 35 | move_entity_between_windows | — | needs upstream read |
| 36 | native_view | — | native view embedding |
| 37 | native_view_appkit_field | — | native view embedding |
| 38 | paths_bench | — | needs upstream read (PathBuilder exists) |
| 39 | svg_animation | — | retained-scene animation |
| 40 | system_notifications | — | notification API |
| 41 | testing | — | needs upstream read (test_app.h exists) |
| 42 | text | — | component surface |
| 43 | toggle_headless | — | needs upstream read |
| 44 | window_shadow | — | window decorations |
