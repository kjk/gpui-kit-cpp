# Port status

What is deliberately different from the Rust, and what is still missing. Keep
it terse: one bullet per gap, the reason, and the file that owns it. When you
decide not to port something, add the bullet here instead of leaving the next
session to rediscover it. This is not a changelog — do not log what was done.

The shared story gallery pages in `crates/story` are ported. Everything in
`crates/base`, `crates/component`,
`crates/base/examples/showcase`, `crates/fps`, `crates/webview`,
`crates/shell`, `crates/component-shell` and `examples/` is ported and builds on
Windows, Linux, macOS
and wasm. The portable library also cross-compiles for iOS and Android; their
application-owned native window/paint adapters remain integration work. The
work left is mostly depth.

## Upstream revision

Processed through `22f7e12aca576f43003c23d794b5e6ff6b6c5c1d`
(2026-12-29, dialog: Focus the primary button of a custom footer
(#5299)). A custom footer now opens on its primary button, so Enter
confirms instead of running the first control. Enter and Space on a
button inside DialogClose or DialogAction run that wrapper, as a
click does. The default OK and Cancel buttons keep their layer
handles, so changing the OK variant still leaves focus on the same
button.
The current update target is
`66a90c06cde7e21e109f92ed2ffacf0f82731592`.

## Known gaps vs Rust

- **A view is not cached across frames.** `cached_unless_a11y` is not
  ported (`src/base` has no view-element cache). A screen reader cannot
  drop a subtree that is built again every frame.

- **The search's regular expressions are ours.** `src/base/regex.cpp` takes
  the syntax of the regex crate and runs a Pike VM without its literal and
  DFA prefilters. `\p{..}` knows letters, numbers, marks and the common
  scripts; another name is an invalid pattern.
- **Multi-range edits refresh folds, decorations, wrap and search once per range.**
  `InputReplaceTextInRanges` and undo/redo replay call
  `InputReplaceTextInRange` for each range (`src/base/input.cpp`). The
  document matches applying those edits one at a time. Upstream batches
  the fold, decoration, wrap and search refresh into one pass per run.
  Replace All past 64 MB of such copies (matches times bytes of text) is
  one edit from the first match to the last, which opens the folds there.

- **A text view keeps eight named custom-block styles.** The name is a
  view and must outlive the style. A ninth name is dropped.

- **A calendar time zone is a fixed UTC offset.** `CalendarState` and
  `DatePickerState` take minutes east of UTC. Unset is the system date
  (`DateToday`). Named IANA zones are not available.

- **Whole-word search treats a nonspacing mark as a word character.**
  The boundary uses the identifier-word table (`TextIsIdentifierWord`),
  which includes nonspacing marks as well as letters, digits and `_`.
  Rust's `is_alphanumeric` does not, so a match beside a combining
  accent is kept there and dropped here.

- **Debug window driver.** Selectors use the port's native accessibility
  projection and named element paths. Screenshots use the existing native
  capture adapters. The encoder reads the GPUI frame offscreen on Linux
  and macOS. Win32 uses stdin and can capture PNGs.

- **Mobile LiveRegion announcements use a window listener.**
  `WindowOnAccessibilityAnnouncement` delivers nonempty changes with the
  status node ID and priority. UIKit hosts can forward these events through
  `IosPostAccessibilityAnnouncement`. Android hosts with an
  `AccessibilityNodeProvider` use `AndroidAccessibilityLiveRegion` on the
  virtual node and `AndroidPostAccessibilityAnnouncement` to send its text
  change. The host owns the provider and maps the GPUI node ID to its virtual
  node ID. Windows, macOS, Linux and web windows deliver announcements
  through their existing native bridges.

- **TextView has content margins.** `ContentInset` puts space around the
  document and caps its width inside the scroll box, and `BodyLineHeight`
  sets the leading of its body text. `RevealRangeAt` scrolls a line to a
  chosen height of the viewport, and `DecimalLists` numbers nested lists
  1, 2, 3 instead of A, B, C. Rust offers none of these
  (`src/base/text.cpp`).
- **Padded text is measured without its padding.** Taffy names a leaf's
  border-box width when it only asks for a size. `TextMeasureWidth` uses the
  content width instead, or a padded run that wraps gets a row one line
  too short (`src/gpui/gpui.cpp`).

- **Inline objects are atomic.** A paragraph can shape its links and retain
  Markdown copy boundaries in one layout. Prose beside inline objects shares
  shaped advances and paint geometry across font, link and source-style
  ranges on each hard line, including mark backgrounds and strikethrough.
  Inline code keeps its own inset and font-size layout. Desktop wrapping
  uses the shaped cluster advances in logical order. The browser measures
  in-context grapheme ranges and uses Canvas widths for each styled span.
  Link hit targets, selection rectangles and caret positions follow visual
  order across browser font runs.
  Mobile uses the host's shaped selection rectangles to recover logical
  grapheme advances, including on mixed-direction lines. Hosts that omit
  range geometry fall back to unambiguous caret positions or isolated word
  widths (`src/base/text.cpp`, `src/gpui/gpui.cpp`).
  The word-element fallback gives each linked word its own hover region.
  Rust can color a larger link fragment on the same visual line.

- **Theme registry reloads the remembered directories.** It starts with the
  embedded defaults and reapplies both mode palettes. Its JSON reader accepts
  legacy unnamed sets and reports files over 4 MiB as load errors
  (`src/ui/theme.cpp`).

- **The Textarea demo dictionary uses simple lowercase conversion and the
  port's word classification.** App-supplied spelling checkers receive UTF-8
  and choose their own word ranges (`examples/story/textarea.cpp`,
  `src/base/input_core.h`).

- **Slider logarithmic bounds use the port's existing normalization.**
  Invalid bounds are adjusted before mapping. Custom mappings borrow caller
  data through POD callbacks (`src/base/value_mapping.h`,
  `src/base/value_mapping.cpp`).

- **Calendar keyboard navigation uses the DatePicker's positive-year keys.**
  The day cursor covers years 1 through 9999. Rust civil dates also represent
  year zero and BCE dates. The themed arrows retain independent focus, and
  callers using the stateless builders still own their keyboard behavior
  (`src/base/calendar.cpp`).

- **MessageScroller starts with estimated heights for unmeasured rows.**
  The default is 64 DIPs. A configured height takes effect immediately and
  persists across reset. Splices that grow the transcript outside the viewport
  apply it to the inserted rows through their retained heights
  (`src/ui/message_scroller.cpp`).

- **Windows additionally handles touch-screen pinch.** DirectManipulation
  supplies precision-touchpad pinch and two-finger scroll with inertia as in
  Rust. Windows also reports touch-screen zoom through `WM_GESTURE`.
  Linux and wasm do not report pinch (`src/gpui/window_win.cpp`).
- **`GestureEvent` / `El::OnGesture` have no Rust twin.** The Windows window
  reports touch-screen gestures from `WM_GESTURE`: Pan (with the system's
  inertia), Rotate, TwoFingerTap, PressAndTap. A touch on an element with
  `OnGesture` gets every gesture (`GC_ALLGESTURES`), a one-finger pan and
  rotation included, and none of its single-finger `WM_POINTER` scrolling;
  elsewhere a one-finger vertical drag scrolls through `WM_POINTER` as before
  and a pan nobody takes (two fingers) scrolls as a precise wheel. While a
  touch lasts (`GID_BEGIN`..`GID_END`) its pinches and gestures go to the
  elements where it began (`WindowGestureBegin`). Other platforms report none
  (`src/gpui/window_win.cpp`, `src/gpui/window_common.cpp`).
- **`TouchEvent` / `El::OnTouch` have no Rust twin.** The Windows window
  reports each touch-screen finger and pen contact from `WM_POINTER*` (down,
  in-contact moves, up, canceled, capture lost) as well as the gestures and
  mouse messages it makes. A contact's Started walks the chain under it; the
  handler that clears `propagate` keeps the contact until it ends, so a long
  press or a drag handle can be timed and followed alongside `OnGesture`.
  A kept pen contact makes no mouse messages (no press-and-hold right click
  or promotion delay), and `eraser` marks the pen's eraser end. The X11
  window, built with libXi (`GPUI_HAVE_XI`), selects XI 2.2 touch events,
  so the server sends it touches instead of the pointer events it emulates
  from them; it reports every finger and makes the core press, moves and
  release the server would have made of the first one (`primary`), so a
  touch acts as a mouse as before. It reports no Cancelled and no
  gestures, and a touch that begins under a pointer grab (a modal dialog)
  is only a mouse. A pen is a tablet's slave pointer (`PenToolOf`: a
  pressure valuator, or a "stylus" / "eraser" device; libinput, wacom and
  Xwayland name them so); its XI2 tip press marks the core left press of
  the same time as the contact, whose moves and release follow it and,
  when kept, make no mouse input (`PenContact`). Barrel buttons stay mouse
  buttons. Other platforms report none (`src/gpui/window_win.cpp`,
  `src/gpui/window_linux.cpp`, `src/gpui/window_common.cpp`).
- **Display pacing runs only while a window wants a frame.** Windows waits on
  `DwmFlush` like `vsync.rs`, wasm uses the browser's animation frames and X11
  counts frames at RandR's refresh rate, as Rust does. macOS uses the view's
  `CADisplayLink` from macOS 14 (Rust: `CAMetalDisplayLink`, which needs a
  Metal layer) and counts frames at the refresh rate before that (Rust:
  `CVDisplayLink`) (`WindowFrameTick`, `src/gpui/window_common.cpp`).
- **The X11 scale and partial redraw are the application's choice.** Rust
  reads the scale from `Xft.dpi` / RandR. Here one DIP is one device pixel
  unless `SetX11Options` sets a scale before the first window opens. It can
  also draw into a server pixmap and redraw only what changed, moving the
  pixels of a large opaque image that scrolled. All of it is off by default
  (`src/gpui/window_linux.cpp`, `src/gpui/scene.cpp`).
- **Window frame and placement differ from `WindowOptions` / `Window`.**
  On X11, `WindowRequestMaximize` lets session restore request maximization
  before the first map without toggling an already maximized window.
  Bounds are `ScreenBounds` in the platform's own unit (device pixels on
  Windows, points on macOS, DIPs on X11, which are device pixels unless
  `SetX11Options` sets a scale), not logical `Pixels`, and are the outer
  frame: `WindowFrameBounds` (`bounds()`), `WindowContentBounds`,
  `WindowSetFrameBounds` (Rust has only `resize()`), `WindowFrameForContent`,
  `WindowDisplayBounds` / `WindowDisplayVisibleBounds` (`PlatformDisplay`
  `bounds()` / `visible_bounds()`). `WinOpts` adds to `kind`, `focus`,
  `show`, `is_minimizable`, `window_min_size` and `window_bounds` things Rust
  lacks: `parent` (Rust's Dialog takes `GetActiveWindow()`), `frameless`
  (no frame at all), `utility` (tool caption), `maximizable`, `activatable`
  (`WS_EX_NOACTIVATE`; on macOS a frameless window that can be key) and
  `maxSize`. `WindowKind` has no `AnchoredPopup` / `LayerShell`. A Dialog
  keeps its Windows caption style (`WS_OVERLAPPED`, no
  `WS_EX_DLGMODALFRAME`), holds its parent only while shown
  (`WindowSetVisible`), and on release activates the parent if it was the
  active window; macOS bounces clicks and keys from the parent with a local
  event monitor and X11 grabs pointer and keyboard (one dialog at a time on
  both). `WindowActivateInApp` (never takes the focus from another
  application), `WindowIsEnabled`, `WindowSetFrameAppearance`,
  `WindowOnBoundsChanged`'s `MoveResizeEnded` (`WM_EXITSIZEMOVE`; macOS ends
  a live resize or polls the button after a move, X11 polls the button),
  `WindowSendNativeKey` (macOS test support) and `WindowAtPoint` (the app's
  window on top at a point, where a drag released outside its window lands)
  have no Rust twin. X11 hides
  the window manager settling a requested frame from the bounds observer
  (within 4 px, 8 configures, or the user taking over). Observers are one
  per window, and `AppOnWindowClosed` one per app, plain functions rather
  than subscriptions. A scrollbar over a `ClickWinCaption` area is not
  caption. The Windows class icon is resource 1, as Rust's `load_icon`.
  wasm, iOS and Android answer empty bounds
  (`window_frame_unsupported.cpp`; `src/gpui/window_*.cpp`).
- **`on_open_urls` is macOS only** and takes a plain function, not a
  closure (`AppOnOpenUrls`, `src/gpui/window_mac.cpp`).
- **`WindowCapturePngTemp` has no Rust twin.** A PNG of a window as drawn,
  for test automation without screen-recording permission: macOS
  `cacheDisplayInRect:` plus WKWebView snapshots, Windows `PrintWindow`,
  Linux the cairo back buffer (no WebKitGTK views, app windows in creation
  order). wasm answers "ERR unsupported" (`src/gpui/window_*.cpp`).
- **`WindowPrompt` (`window.prompt`) answers through a listener**, not a
  oneshot receiver; a canceled receiver is `PromptResponse::ix == -1`.
  A prompt still pending when its window closes answers -1 (macOS ends the
  sheet; Windows destroys the task dialog with its owner).
  Windows runs `TaskDialogIndirect` from the main-thread queue, not a
  dialog thread; it is centered on its
  window (`TDF_POSITION_RELATIVE_TO_WINDOW`) and needs the application's
  common-controls v6 manifest (the examples have none and draw the
  fallback). macOS is Rust's sheet `NSAlert`. Linux, wasm, iOS and Android
  draw the fallback renderer. `PromptOptions` (title, default button, RTL)
  has no Rust twin. `set_prompt_builder` takes only the fallback
  (`AppSetFallbackPrompts`); the fallback does not suppress mouse-down-out
  listeners under it (`src/gpui/window_*.cpp`).
- **`PromptForPathTemp` / `PromptForNewPathTemp` (`prompt_for_paths`,
  `prompt_for_new_path`) are synchronous** and answer a temp path, not a
  receiver. Ours, no Rust twin: file types (`PathFilters`, with the initial
  one and the one chosen), a start folder and name for open prompts, a save
  title and default extension. Windows has them all (IFileOpenDialog /
  IFileSaveDialog; only it reports the chosen type). macOS panels have no
  type menu: open takes the union of the types (anything when one is `*.*`),
  save the first type's or the default extension. Linux uses zenity/kdialog,
  not the XDG portal; the first filter listed is the initial one, and the
  default extension is added after the overwrite question. wasm answers
  empty; iOS and Android have neither (`src/gpui/window_*.cpp`).
- **`CursorImage` / `El::CustomCursor` have no Rust twin.** A pointer made
  from premultiplied RGBA pixels, owned and freed by the caller: Windows
  `CreateIconIndirect`, macOS `NSCursor initWithImage:hotSpot:`, X11
  libXcursor (soft dependency; without it, and on iOS/Android, the element's
  `CursorKind` shows), wasm a CSS `url()` cursor. The window also resolves
  the cursor after every frame, as Rust does, not only on a move
  (`src/gpui/window_*.cpp`).
- **`WindowStartDragOut` (drag out of the window) has no Rust twin.** It
  offers copy of text, an encoded image (a virtual file named
  `imageName`) and/or file paths, with an optional preview (the image
  scaled to `previewMaxEdge`, on white, framed), and reports
  `DragOutResult` through a listener, then sends the window the mouse up
  the drag ate. Windows runs `DoDragDrop` from the main-thread queue with
  its own `IDataObject` (`CF_UNICODETEXT`, `CF_HDROP`,
  `CFSTR_FILEDESCRIPTORW` + `CFSTR_FILECONTENTS`, Preferred DropEffect) and
  moves a click-through layered window under the pointer for the preview.
  The last data object stays connected until the next drag or exit, for targets
  that read it late.
  macOS begins an `NSDraggingSession` (`NSPasteboardTypeString`, file URLs,
  an `NSFilePromiseProvider` for the image; no raw PNG pasteboard type).
  `allowMove` / `allowLink` offer those effects too. Files alone go out on
  Windows as the shell's own data object (`SHCreateDataObject` plus
  `CF_HDROP`) through `SHDoDragDrop` with the shell's drag image, as
  Explorer's do. Linux (XDND source), wasm, iOS and Android answer
  `Unsupported` (`src/gpui/window_common.cpp`, `window_win.cpp`,
  `window_mac.cpp`).
- **`ClipboardSetPaths` / `ClipboardHasPaths` / `ClipboardClear` have no Rust
  twin.** Files for a file manager to paste, copied or cut, and
  `ClipboardItem::externalPathsCut` reading which. Windows `CF_HDROP` plus
  Preferred DropEffect; Linux serves `text/uri-list` and
  `x-special/gnome-copied-files`; macOS writes file URLs and marks a cut with
  the private type `org.gpui.cut-paths`, which Finder ignores. wasm answers
  false (`src/gpui/window_*.cpp`).
- **An `ExternalText` drag has no Rust twin.** A drag carrying no files but
  text or a link (a browser's image) arrives as drag kind `ExternalText`,
  with `DropEvent::externalText` / `externalUrl` (Windows: `CF_UNICODETEXT`
  or `CF_TEXT`, `UniformResourceLocatorW` or `UniformResourceLocator`;
  macOS: `NSPasteboardTypeString`, the first non-file URL). Unlike
  `ExternalPaths` (always offered copy, as Rust does) the OS shows it as
  refused unless an element under the pointer takes `ExternalText`. Linux
  and wasm do not report it. Windows no longer shows a copy cursor for a
  drag that has neither files nor text.

- **Oversized inline code draws a box on each line.** Glyphs, selection and
  editor hit geometry follow the horizontal insets. Vertical padding and
  flex placement still apply to the whole span, so a long span can start
  below preceding prose and reserve its full width on the final line.

- **The Markdown example renders MathJax on a background worker.** Native
  builds use Node and the optional website installation. The browser and a
  native build without that package render the same Unicode fallback as a
  formula awaiting its image (`examples/markdown.cpp`).
- **Markdown blocks take their direction from most of their words.** GPUI
  lays every block out left to right. Here a paragraph, list or quote
  whose words are mostly right to left (`MajorityBidi`, which skips
  paths and URLs) is right-aligned, a list hangs its markers on the right
  and a quote has its bar on the right. A run whose first strong character
  would choose the other direction is shaped in the block's direction
  (`El::TextDirection`, `TextFontRanges::dir`). A paragraph whose words are
  separate elements (inline code) has each line put in visual order
  (`ReorderInlineFlowLine` in `src/base/text.cpp`). One with an inline
  image or other object still shares one shaped run, which the text
  engine orders.
- **An inset box shadow draws its spread only.** The offset and the blur are
  left out (`PaintInsetShadow`, `src/gpui/gpui.cpp`).
- **Selectable text highlight font ranges cross the mobile paint adapter.**
  iOS and Android hosts can read `PaintCtx::textFontRanges` when shaping
  `TextLayoutNew`. On wasm a styled bidi line gets its visual run order
  from browser layout. Unicode joining types provide the cursive context
  across font changes in Canvas2D. Other font-specific contextual
  substitutions can still differ at the run boundaries. Core Text uses
  the italic face for an oblique highlight. Highlight strokes use
  the portable text decoration geometry (`src/gpui/gpui.cpp`).
- **The legacy C++ reduced-motion setter treats same-value writes as explicit.**
  Calls without an app set a process default. Applications can set their own
  preference and resume the shared platform reading
  (`src/base/motion.h`).
- **Empty editor placeholders use the unindented layout.** The C++ text
  origin reader reports zero there. A populated code editor reports its
  laid-out gutter, including the 6 DIP gap with line numbers hidden
  (`src/base/input.cpp`).
- **Editor diagnostic tags follow the display rows.** Byte spans are
  clipped to UTF-8 boundaries and remapped for expanded tabs before glyph
  painting. Explicit underline colors and backgrounds carry their own
  opacity (`src/base/input.cpp`).
- **Input selection snapshots own their ranges.** `InputSelections` returns
  a `Vec<InputSelection>` with the active range first and direction stored
  separately. `InputSetSelections` uses the existing UTF-8 clipping and
  cursor merge rules (`src/base/input.cpp`).
- **An auto-growing Textarea refreshes its wrap before choosing a height.**
  The themed builder can refresh at a known width when the font changes.
  Prepaint handles the first width and later width changes (`src/ui/input.cpp`).
- **Disabled selection controls retain path-based focus positions.** Their
  derived IDs resolve during layout, so C++ keeps their place in the focus
  order with Tab stops off. Explicit handles on disabled controls are kept
  only while focused (`src/base/button.cpp`).
- **The table frame benchmark measures arena use.** Its memory column
  reports bytes used to build the frame in C++ (`bench/TableFrameBench.cpp`).
  The Rust benchmark reports total allocation calls and bytes.
- **Table scroll requests use logical column IDs.** `TableScrollToCol`
  follows the same column after reorder. The visible range is relative to
  the scrolling pane. An element tree built without a window or rendered
  root still builds all columns (`src/base/data_table.cpp`, `src/ui/table.cpp`).
- **The Data Table workflows view retains its quantity editor.** The
  `InputState` stays alive through blur, and commits still address the order
  by its stable ID (`examples/data_table_workflows.cpp`).
- **Composable Table IDs come from the constructor.** The explicit
  `component::Table::New` ID scopes its header, body and cell paths
  (`src/ui/table.cpp`).
- **Hex output uses stored color bytes.** `RgbaToHex` omits the alpha suffix
  when the stored byte is opaque. Floating channels round through
  `HslaToRgbaRounded`. Paint conversions through `HslaToRgba` retain their
  existing truncation (`src/gpui/gpui.cpp`).
- **NumberInput parses trimmed decimal text with `strtod`.** It verifies
  consumption through the last byte and rejects hexadecimal forms. Bound
  checks read the unmasked value (`src/base/number_input.cpp`).
- **Link tooltips build frame-local elements.** Rust retains its tooltip
  view entity. C++ invokes the builder on each visible frame and passes it
  the owning view context and URL (`src/base/tooltip.cpp`).
- **Context-menu tooltip dismissal uses the painted trigger path.** It
  cancels the triggering hover request and retains sibling and programmatic
  overlays (`src/base/tooltip.cpp`, `src/ui/menu.cpp`).
- **Button action tooltips resolve shortcuts during the button's frame.**
  The overlay retains the formatted shortcut through its show delay. As with
  C++ `Kbd::ForAction`, an omitted context looks up unscoped bindings
  (`src/ui/button.cpp`, `src/base/tooltip.cpp`).
- **A finger shows no hover tooltips.** On Windows a tap leaves the cursor
  where the finger was, and the mouse moves Windows makes there would show
  the trigger's tooltip. `Window::pointerFromTouch` marks those moves until
  the mouse moves away, and `TooltipRequestShow` ignores requests while it is
  set (`src/gpui/window_win.cpp`, `src/base/tooltip.cpp`).
- **Keyboard-only control rings resolve at paint.** They use the final
  path-derived focus ID and the window's last input modality. A focused text
  input draws its own focus indicator (`src/gpui/gpui.cpp`, `src/ui/styled.h`).
- **Client corner radii shape the painted window.** The frame, root and
  title bar use `window.radius`. Rust also supplies the corner radii to
  its Wayland compositor integration. This port uses X11 on Linux
  (`src/ui/window_border.cpp`).
- **TitleBar follows desktop fullscreen transitions.** `WindowControls()`
  controls the client-drawn buttons. macOS traffic lights use native chrome
  visibility. Fullscreen adds `0.75rem` to the drag area on X11 and to the
  default outer padding on Windows and macOS (`src/ui/title_bar.cpp`).
- **Transition history is caller-owned.** C++ `TransitionState` copies
  carry independent history. Callers that share history pass the same
  state by address (`src/base/motion.h`).
- **`examples/gpui_perf` is the windowed showcase, not the headless suite.**
  `--auto` runs the nine gpui-fast scenarios (spinner, sidebar, components
  page, 5000-row table, 33 ms refresh, 5000-message list, workspace
  quotes, scroll and hover) against the same 245-name page list. Components
  are raw divs. The workspace keeps the 200-by-15 watchlist, quote header,
  120 candles, 10-level book, 80 trades, a donut and 12 hidden feed
  subscribers, drawn with plain elements rather than Longbridge Pro widgets.
  Allsum chat is a title only. `--retention` does nothing until view
  retention exists. Instruction counts and the headless scenario crate are
  not ported (`examples/gpui_perf`).
- **Scroll layers blit a pure scroll.** When the only change inside a scroll
  viewport is the offset, the frame copies the overlap already on the swap
  chain and redraws the strip that entered, plus a scrollbar thumb that
  moved. It is always on (`__scene=off` is the only way around it, and
  `GPUI_SCROLL_VERIFY=1` checks each blit against a from-scratch replay).
  Content that changes (a quote tick, a refresh)
  still draws whole (`src/gpui/scene.cpp`).
- **The semantic tree is collected only for a listener.** Rust hands
  AccessKit a tree every frame. Here a frame walks the element tree for
  accessibility nodes only while `PlatAccessibilityWanted` says something
  reads it: on Windows a UIA client is listening or has asked the window
  (WM_GETOBJECT); on Linux the AT-SPI bridge is ready; macOS and headless
  test windows always collect; browser windows collect for canvas fallback
  content and live announcements
  (`src/gpui/window_common.cpp`).
- **Accessibility identity follows the element path.** A named control
  retains its ID across sibling edits. Unnamed elements fall back to their
  author ID, focus handle or position under the nearest named ancestor.
  Removed IDs are retired so a cached platform provider cannot activate a
  later control at the same index (`src/gpui/window_common.cpp`).
- **Windows UIA invalidates the child list on structural changes.**
  Retained nodes report changes to their projected properties separately.
  The bridge uses AccessKit's ARIA role names and exports `level` and
  `multiline` through UIA's ARIA properties.
  Dialog open and close, focus, live announcements, text edits and
  selections have their own events (`src/gpui/accessibility_win.cpp`).
  Item selection changes announce the
  sole selected item, a deselection, or container invalidation above
  AccessKit's 20-change threshold. The portable selection containers
  currently advertise single selection.
- **Windows UIA exposes grid and table navigation.** The bridge reports
  zero-based UIA cell coordinates for both the upstream data table and
  callers of the one-based plain table API. Coordinate lookup includes
  indexed column headers. Counts include virtualized rows, and cell lookup
  is available for rows in the current frame.
- **Linux invalidates a child list when its retained children reorder.**
  The bridge can discover the AT-SPI bus through the desktop session
  when no explicit address or usable X11 address is available. It follows
  the desktop accessibility setting as it changes and republishes the tree
  after reconnecting.
  Insertions and removals report individual child references, and reparented
  nodes also report the new parent. Lazy document revisions invalidate their
  own child lists. Retained nodes send individual state, name, description,
  role, numeric-value and window-relative bounds changes.
  Selection containers report changes to their selected descendants once per
  tree update.
  Object attributes expose `placeholder-text`, one-based `posinset`, and
  the nearest enclosing `setsize`. A node's explicitly declared set size
  supplies the count when no ancestor declares one. The accessible
  description carries the node's supplementary description.
  Toggled buttons, switches and disclosure controls use the AT-SPI
  toggle-button role and report the pressed state and its transitions.
  Progress indicators without a numeric value report an indeterminate state.
  AT-SPI clients can read the current tree in a single cache request and
  receive cache updates for structural changes. Synthetic document pages
  are still queried on demand.
  Each native window has a named frame beneath the application root, and
  its controls are children of that frame. Window activation reports the
  active frame. When no control has focus, the active frame holds focus.
- **Active descendants receive desktop accessibility focus.** A focused
  semantic container can keep keyboard focus while UIA, AppKit and AT-SPI
  report its active row, cell or option. Changes take effect when the
  updated tree is published.
  AT-SPI object paths survive recollection for nodes with a unique element
  path. Nodes that share a path are matched by their collection position.
  Focus follows X11 activation and the retained widget focus handle. An
  exposed text field reports its caret and selection when it gains focus.
  See `src/gpui/accessibility_linux.cpp`.
- **A document's text can be read on demand.** Local addition for large
  read-only documents (a PDF viewer's pages): `El::AccessibilityDocument`
  gives a Document node text and selection callbacks that the bridge calls
  only when a client reads them, plus revisions that enter the tree hash.
  Windows and macOS post text/value and selection events on the document.
  Linux posts TextSelectionChanged for selection revisions and
  VisibleDataChanged for text revisions, since the lazy source has no edit
  span. Exposed inputs and eager documents send AT-SPI text edits and
  caret and selection changes in character offsets. An input whose excerpt
  moves sends VisibleDataChanged for the new excerpt.
- **A document's parts are enumerated on demand.** Local addition: an
  `AccessibilityDocumentSource` may list parts (a PDF's pages) with a name,
  text, bounds and text range each, read only when asked, so a large
  document adds no El per page per frame. Windows exposes them as UIA
  children after the node's element children (Custom control, read-only
  Value, hit testing, `RangeFromChild`). Linux exposes them as AT-SPI
  children at `.../n<id>/p<part>` (page role, read-only Text of the part's
  own text, Component extents, hit testing); AT-SPI has no
  `RangeFromChild`, so the part range is unused there. macOS exposes them as
  AppKit page children with read-only text, bounds and hit testing
  (`src/gpui/window_mac.cpp`).
- **Desktop single-line input ranges use shaped caret points.** The macOS,
  Windows and Linux adapters use that geometry for native range queries.
  Desktop multiline queries return field bounds. Wasm mirrors DOM inputs,
  and mobile range queries depend on the host adapter.
- **Painted text is not observed for tests.** Rust records each label,
  shortcut, text run and avatar name while painting when `test-support`
  is on, and `test_support::texts` returns that log (`observe.rs`,
  `test_support.rs`). The C++ test platform reads the element tree
  directly and does not keep a paint-order text log
  (`src/gpui/test_app.h`).
- **A folded line's placeholder is an element, not a prepaint root.**
  It is absolutely positioned on the last visual row and hit-tested
  from the box that row recorded (`input.cpp`). Rust prepaints it at
  the same place and `stop_propagation` keeps the press off the text.
  A click outside that box still places the caret. It is not part of
  the line's width, so a soft-wrapped row that already fills the
  column clips it, as upstream does.
- **Selection order is the caller's document order.** Rust numbers
  paint-order participants after a complete frame and refreshes once
  when a partial redraw cannot place a retained sibling
  (`text_selection.rs`). This runtime has no cached-view replay, so a
  participant that misses a frame is gone (`text_selection.cpp`).
  This also means the Shell command host builds again on an unchanged draw
  where GPUI Fast reuses the previous frame.
  Callers pass `WithDocumentOrder`. `begin_selection_frame` is a no-op
  and does not assign that order.
- **Root preparation reads window layer state.** The C++ Root owns its layer
  state and reads it during preparation without notifying an entity. Native
  frames rebuild the element tree and can reuse layout and scene data.
  GPUI Fast's retained view replay is specific to the Rust backend.
- **Font families and fallback lists share a bounded registry.** The packed
  text key can hold 127 distinct family and list combinations. Mobile hosts
  read the list through `FontFamilyFallbacks` in `src/gpui/paint.h`.
- **A dialog outside the window stack eases in on its own clock.**
  `Dialog::IntoEl` still runs the entrance when no window layer supplied
  a presence sample (`dialog.cpp`). Rust takes that clock only from the
  window dialog layer, so a trigger dialog there appears at rest and
  closes by unmounting. The window stack keeps a closing dialog mounted
  and plays the entrance back out.
- **Search uses per-character Unicode lowercasing.** Result highlights
  retain UTF-8 byte offsets and support expansions. The default item filter
  also searches across expansions, with the per-character lowercase
  mapping for Greek sigma (`src/ui/label.cpp`).
- **Mixed editor leaves report visible fragments.** Mixed paragraphs expose
  their laid-out words, atoms and empty-line caret anchors through
  `LeafGeometry` (`text.cpp`).
- **High-DPI on Windows.** A window draws at its monitor's dpi and follows
  `WM_DPICHANGED` (`window_win.cpp`, `SetDpi` in `paint_win.cpp`).
  `GPUI_DPI=<dpi>` forces a dpi for checking layout on a 100% display.
- **A transparent window is Windows only.** GPUI's
  `WindowBackgroundAppearance::Transparent` is `WinOpts::transparent`: a
  composition swap chain with premultiplied alpha and grayscale text
  (`paint_win.cpp`). X11 would need a 32-bit visual and Cocoa a non-opaque layer; there the
  option is ignored and `WindowIsTransparent` says so. `Blurred` and the
  other appearances are not ported.
- **A focused slider takes keys.** `slider.rs` leaves them to the
  accessibility layer, which this tree doesn't have: the arrows step,
  Page Up / Page Down move a tenth of the range and Home / End go to its
  ends, as an HTML range input does (`SliderKeyMove`, `src/base/slider.cpp`).
- **A browser file drop carries names, not paths.** A desktop window accepts
  an OS file drop as gpui's `ExternalPaths` (`OnDrop(StrL("ExternalPaths"))`,
  newline-separated paths on `DropEvent::externalPaths`). Windows registers
  an `IDropTarget`, macOS an AppKit dragging destination, and Linux X11
  Xdnd for `text/uri-list`. The page can read only each file's name
  (`window_wasm.cpp`).
- **Soft wrap of a large document.** The native editor caches ASCII widths by
  character count as it needs them and reuses the bounded exact-width cache
  to validate Unicode prefix sums. Rows that share a Unicode prefix and a
  space-separated fixed-width integer suffix reuse the prefix's shaped width
  after comparing it with a complete line. The wrap tree skips valid subtrees
  on resize or a font change, and as in Rust the lines on screen wrap first
  and the rest over the next frames (`InputWrapForFrame`, 4 ms a frame).
  Editor rows shape VT, FF, CR, NEL, LS and PS as spaces of the same
  byte length (`TextNoLineBreaks`) so the shaper keeps them in one row.
- **A rem size of 0 is rejected.** `WindowSetRemSize` ignores a size that is
  not positive, and `WindowRemSize` treats a non-positive rem as 16
  (`src/gpui/window_common.cpp`). Rust's `set_rem_size(px(0.))` is what the
  font-size-zero scroll test drives, so that test is not ported. The
  Linux-only native-shaper tests `a_new_font_wraps_font_spans_as_drawn` and
  the ignored `font_size_timing_on_long_prose` are not ported either.
- **Media and volume keys have names.** Rust's gpui names none of them. This tree
  binds `medianext`, `mediaprev`, `mediastop`, `mediaplaypause`, `volumemute`,
  `volumedown` and `volumeup`, with the Win32 codes. X11 maps the XF86 audio
  keysyms, macOS the system-defined media key events, and Windows and the
  browser deliver the codes as they are.
- **Deferred popups stay in their window.** The C++ runtime follows default
  GPUI placement and draws deferred surfaces in the window scene. GPUI Fast
  can host them in detached surfaces on supported desktops. C++ shares the
  area geometry and in-window fallback, and a menu's height limit is always
  the window's (`src/base/positioner.cpp`, `src/gpui/gpui.cpp`,
  `src/ui/menu.cpp`).
- **Window opening is synchronous in C++.** `WindowOpenView` and the Shell
  host return the window directly. Rust 0.13 moves its opener to an owned
  asynchronous task. The C++ runtime has no result-bearing task
  (`src/gpui/gpui.h`, `src/sys/task.h`).
- **Upstream package names.** `crates/component` remains `src/ui/` here;
  `gpui.h` and `AppNew`/`ThemeSet` provide the Kit facade and initialization.
  Rust procedural macros and Cargo publishing have no C++ runtime counterpart.
  The default Rust runtime is standalone GPUI 0.3.0 (`531fd5df2f7f`),
  recorded separately from the earlier `gpui-pre` 0.3.16 reference
  (Zed `344bcda06a42`). The C++ runtime uses its native platform adapters
  and `src/sys/http.h` for the HTTP role of Rust's new native-http crate.
  Layout remains taffy 0.16.1.
  File-backed images use the official 128 MiB regular-file limit. Remote
  image loads use 32 MiB and a 60-second deadline, with a 1 KiB error
  response prefix. A failed image uses the existing failed state and
  alternative text. Desktop and browser adapters keep their redirect
  policies, and mobile HTTP limits depend on the embedding adapter.
  The macOS content view consults the input context before dispatching
  a mouse press. Wayland-specific changes apply to the Rust backend.
- **Compressed SVG uses the shared gzip decoder.** Asset loading and
  `DrawOps` decode `.svgz` before parsing. SVG displacement filters remain
  an open renderer gap (`src/gpui/svg.cpp`).
- **Icon strokes can be fitted to device pixels.** Not in Rust, off by
  default. `SvgSetSnapStrokes(true)` draws an icon's strokes a whole number
  of pixels wide with its straight lines on pixel boundaries, for icons thin
  enough to look faint unfitted (`src/gpui/drawops.cpp`).
- **Base Root's Tab and copy actions are the runtime's.** Base Root's Tab /
  shift-Tab / copy actions are the runtime's for every window (`FocusNext`,
  `WindowSelectionCopy`), and WindowState's tooltip overlay is the window's
  own (`src/base/root.cpp`, `src/ui/root.cpp`).
- **Sidebar menus reveal the active row through the sidebar viewport.** The
  menu holds keyboard navigation focus. The active row draws the shared
  focus ring, and focusable custom suffixes retain their own stops
  (`src/ui/sidebar.cpp`).
- **Scrollbar track clicks follow Windows.** A click pages; Shift+click jumps
  the thumb to the pointer. Rust jumps on every click
  (`src/gpui/window_common.cpp`).
- **PopupMenu can filter by typing.** Not in Rust. `Filterable()` adds a
  compact filter row; typed text hides rows whose label does not match,
  keeping submenu rows with a matching row inside. Arrows and Enter act on
  what is left. Accessibility positions count the visible items. Backspace
  edits and Escape clears before closing. A key
  handler sets `KeyEvent::keepChar` to stop the keymap but still receive the
  character (`src/ui/menu.cpp`, `src/base/popup_menu.cpp`). With no filter
  text, Space on a `MenuWithCheck` row runs it and keeps the menu open, so
  it toggles in place. Letters filter such a menu and its submenus instead of
  highlighting the item that starts with them.
- **`PopupMenu::Danger()` applies to the latest item or link.** The option
  hangs off the C++ menu builder so callers can use it with existing row
  callbacks (`src/ui/menu.cpp`).
- **TabBar rebuilds the open tab menu during render.** Activation checks
  the chosen tab's menu. While the popup is visible, the builder supplies
  its frame-owned items. Rust retains the menu it built on open
  (`src/ui/tab.cpp`).
- **Each scroll offset is rounded to a device pixel on its own.** Rust's
  `Window::layout_bounds` rounds the sum of the offsets around an element, so
  content in nested scrollers can sit a pixel apart from it. The offset itself
  stays exact in both. The browser rounds to a CSS pixel, which is more than
  one device pixel on a dense screen. A list scrolled by a logical top item, the stretch of a
  scroll bounce and a motion's paint offset are not rounded here
  (`El::PaintedScrollY`, `src/gpui/gpui.cpp`).
- **A clamped scroll offset is reported to the view.** Rust's scroll offset
  lives in GPUI's `ScrollHandle`/element state, so `clamp_scroll_position`
  clamps the one copy the next frame reads. Here the view owns the offset and
  passes it in with `ScrollY(..)`, so layout clamps its copy for the frame and
  then reports the corrected value through the `ScrollEvent` the view already
  handles for drags, after that frame paints (`src/gpui/gpui.cpp`,
  `src/gpui/window_common.cpp`). Without it a page scrolled to the bottom kept
  its offset after the window grew, and with no scrollbar left to drag the top
  could not be reached again. Widgets whose extent they compute themselves (a
  text document, a virtual list) mark their scroller with
  `LayoutMarkOwnScrollExtent`, because taffy's overflow rect there covers only
  the rows they drew. `examples/scroll_clamp.cpp` is the smallest case, and
  `tests/ScrollbarTests.cpp` pins the clamp; Rust has the same example as
  `examples/scroll_clamp` in the reference tree.
- **Replacing an owned context menu handler cancels its queued requests.**
  Rust retains a clone of the old handler through dispatch. C++ releases
  the handler's data when it is replaced (`src/base/input.cpp`).
- **Scroll bounce builders do not panic.** `WithTracking` and
  `WithMaxStretch` leave a non-positive or NaN value unchanged. Rust
  panics (`src/base/scroll_bounce.h`).
- **A Select or Combobox menu lays out every option.** Rust's list is virtual
  and gives all options the first one's height unless `variable_item_height`
  measures them; here each option always has its own height, and
  `VariableItemHeight` only makes the title wrap instead of truncating.
- **Re-adding a panel does not select or move it.** `DockTabsAdd` and
  `PaneTree::InsertPanel` leave a panel that is already placed where it
  is. Rust `DockArea::add_panel` selects it in the same region or moves
  it from another; `set_center` / `set_dock` detach it elsewhere first;
  `split_at` is a move. There is no `DockArea` here (`src/base/dock.cpp`,
  `src/base/dock_layout.cpp`).
- **DockToggleEvent is a listener on DockState.** Rust emits
  `EventEmitter<DockToggleEvent>` on the component `DockArea`, and only
  `DockSkin`'s controls raise it. The entity here is `DockState`
  (`src/base/dock.h`), so the event is `onUserToggle`, beside `onEvent`.
- **Dock host drag payloads are borrowed.** `DockBindItemDrag` uses the
  caller-owned `AnyDrag` until release. `DockEvent::DragDrop` reports the
  stable group ID and its placement. Host drags share the tab strip and title
  highlights. The animated content placeholder follows panel drags.
- **Floating dock panels are a C++ extension.** `DockState::floatEnabled`
  lets a tab dragged out of the dock become a panel overlay. Floats share
  the dock tree. The optional `floats` array in saved layouts retains
  each floating subtree and its bounds.
- **Dock writes its preferred node sizes to the saved layout.** Flex
  distributes space among the visible panes independently. The divider takes
  space from the rendered split (`src/base/dock_area.cpp`, `src/base/dock_state.cpp`).
  A click on a collapsed side's tab opens that side and reports it; Rust
  only opens the bottom strip.

- **Shell runs Git with `core.longpaths=true`.** Rust passes no config, so on
  Windows its dependency checkouts fail once the cache root is longer than
  about 60 characters (`src/shell/dependencies.cpp`).
- **Shell stays on the portable QuickJS-NG interpreter.** Upstream Rust moved
  to the platform-specific quickjs-jit runtime in `88a1bdc8`; the C++ shell
  keeps the repository's sole vendored-source exception and identical host API
  on every target, including wasm (`src/quickjs`, `src/shell/runtime.cpp`).
- **`fs.stat` does not follow a symlink.** Rust follows a link that stays
  inside the grant. Here `stat` refuses a symlink and a Windows junction,
  and `lstat` describes the link. POSIX `atime` and `birthtime` stay 0;
  Windows fills them (`src/shell/filesystem_posix.cpp`,
  `src/shell/filesystem_win.cpp`).
- **Fetch sends the default User-Agent; a WebSocket handshake cannot.**
  There is no WebSocket client. `fetch` adds `User-Agent: gpui-shell/<version>`
  when the script set none (`src/shell/fetch.cpp`).
- **A window has no application id.** A packaged run knows the manifest id,
  but `WinOpts` has nowhere to put it, so a Linux desktop file is not matched
  to `<id>.desktop` (`gpui_shell/main.cpp`).
- **`dev` does not raise a debug log.** The host has no tracing subscriber.
  `Invocation::verbose` is parsed and not applied (`src/shell/host.cpp`).
- **Bundle icons are a box filter, and only 8-bit PNG.** Rust scales with
  Lanczos3. Paletted and 16-bit icons are refused (`src/shell/bundle.cpp`).
- **A Windows bundle downloads its runtime through `HttpGet`.** That client
  stops at 16 MiB. The unit test injects the zip; a release binary larger
  than the cap fails the live download (`src/sys/http.h`,
  `src/shell/bundle.cpp`).

- **A key down's held and IME flags come from the platform, not from a
  keystroke.** A key event here has no `key_char`, so
  `Keystroke::is_ime_in_progress` is the platform saying an input method
  has the key — Win32 `VK_PROCESSKEY`, the browser's keyCode 229, marked
  text on macOS, a printable X11 key that looked up no character — rather
  than "a printable key with no character", which on Windows also covers
  Enter and Tab. X11 marks the press after a dropped auto-repeat release as
  held, where Zed's X11 client drops the same release but reports every
  press as fresh (`KeyDownFlags`, `src/gpui/platform.h`).
- **TextView parser callback payloads are caller-owned.** Parser tables and
  renderer names are copied out of frame storage into state and parse-job
  arenas; callback payloads must outlive outstanding jobs and be safe to read
  on the executor. The legacy `MdPlugin` hook takes a `Ctx` and remains a
  render-time block replacement and can read the original HTML around its
  projected nodes. Markdown parser plugins run on the background
  executor for appends and large replacements. Updates arriving during a parse
  are taken up when it lands rather than bounded by
  `MAX_COALESCED_UPDATES_PER_PARSE`. Invalid Markdown events produce a
  literal paragraph. Streamed fades start on the first frame that shows them.
  `RenderedText` reads the view's index rather than retaining the parsed
  document: read and convert through a fresh snapshot, only compare old ones
  (`src/base/text.cpp`).
- **Measured soft wrap probes cached character widths first.** Line-break
  opportunities come from the full `unicode-linebreak` 0.1.5 port (Unicode
  15.0), matching Rust. `MeasuredWrapBoundaries` starts each row's search
  from the cached character widths rather than from one grapheme, changing
  how many prefixes are shaped, not which one is chosen. Wrapping, token
  validation and caret motion share Unicode 17 extended grapheme boundaries
  (`src/base/text_boundary.cpp`, `src/base/input_editor.cpp`).
- **A token's hover exit is reconciled as the field builds, not at
  prepaint.** Rust's `prepaint_tokens` compares the retained hover against
  the token elements it has just placed. The rows here are elements built
  before layout, so a field reconciles when it starts building its rows and
  reads the ones the last build placed: an exit for a token that was
  removed, replaced, masked or disabled arrives in the same frame, one for
  a token scrolled out of the built rows a frame later. Re-entry under a
  still pointer works by giving the chip a new id (`hoverEpoch`) rather than
  by resetting GPUI's retained element state (`src/base/input.cpp`,
  `src/base/input_tokens.cpp`).
- **Speech's platform halves are written against the OS, and two are
  untested on hardware.** Rust captures through cpal and reaches WinRT and
  the Speech framework through crates; `src/sys/audio_input.h` is WASAPI, an
  AudioQueue and ALSA directly, and `src/sys/speech_recognizer.h` is
  `Windows.Media.SpeechRecognition` through the SDK's ABI headers (combase
  loaded by name) and `SFSpeechRecognizer`. Both are always compiled in,
  where Rust puts them behind its `speech` feature; ALSA is a soft
  dependency (`GPUI_HAVE_ALSA`), and without it Linux has no microphone.
  The macOS microphone asks an AudioQueue for 48 kHz mono rather than
  taking the device's own format. A recognizer's results are posted to the
  main thread with `ExecPost` where Rust awaits them in a task, and a
  sink's deferred call and the stop timeout ride a window (`WindowPost`, a
  window timer) where Rust uses `cx.defer` and the executor's timer. The
  wasm build has neither half, so the Speech story feeds its demo
  recognizer a generated tone there and on a Linux build without ALSA.
  The WASAPI capture was run end to end; the Windows recognizer, the macOS
  halves and ALSA capture compile and pass their unit tests but have not
  been run against a speech pack, a granted microphone or a sound card.
- **`examples/speech` asks the tree for what Rust asks cpal and Cargo.** The
  input device's name comes from `Microphone::DeviceNameTemp()`
  (`SysAudioInputDeviceName`), which Rust's `Microphone` does not have: the
  Rust example calls cpal itself, and an example here names no audio API. On
  ALSA that name is `default`. The three extra icons are files under
  `assets/speech/icons` rather than embedded, the usage descriptions are
  `examples/speech_Info.plist`, linked into the macOS binary by
  `cmd/build.ts` where Rust has a `build.rs`, and the demo recognizer is
  `examples/speech_demo.h` so `tests/SpeechDemoTests.cpp` can reach it. The
  window has no minimum size (Rust: 760 × 520) because no window here has
  one. `speech --check` prints to stdout, which a Windows GUI build only has
  when its output is piped or redirected. The example was run on Windows
  with no input device and no speech pack, so a whole dictation — demo or
  system — has not been seen end to end.
- **A TextView's scroll layouts are flags, not `overflow` on a refinement.**
  Rust opts a table into horizontal scrolling with `overflow.x: Scroll` on
  `style.table` and a code block into vertical scrolling with `overflow.y:
Scroll` on `style.code_block`. A refinement here names no overflow field,
  so they are `TextView::TableScroll()` and `TextView::CodeBlockScroll()`;
  the max height still comes from the `code_block` refinement.
- **TextView `OnReveal` lets application-owned containers scroll.** A built-in
  TextView or an enclosing pixel-scrolled VirtualList can reveal the laid-out
  line before paint. An application handling `OnReveal` during paint applies
  its own offset on the following layout (`src/base/text.cpp`,
  `src/base/virtual_list.cpp`).
- **TextView selection mapping uses painted runs.** The window owns selection
  rather than each parsed inline node. A selection within one view uses its
  format. Selections spanning separate views use the window's fallback.
  Endpoints in separate managed views reattach to their own documents when
  a layout change shifts the window's text offsets.
  A selection confined to one managed view keeps neighboring views virtualized.
  Source mapping includes images when a selected run reaches their boundary.
  Mapped Markdown text endpoints survive reflow and reattach after a
  scrollable TextView omits their blocks. It retains its last plain text,
  Markdown and source range while they are absent.
  Select All copies from the committed document and follows appends until
  the selection moves. A painted block plugin is included whole when the
  drag starts or ends inside its box or covers it. Enclosed top-level
  Markdown blocks copy their original source spans, including rules and
  link definitions that have no text hit. This relies on the frame registering
  the block's position. Scrollable TextViews cache block heights and build
  the viewport's blocks. A reveal scrolls to its block and then uses the
  painted line to settle the offset. Finished character, word and logical
  line selections can project onto virtual blocks and copy their retained
  ranges. Shift-click in a visible block can extend a word or logical line
  while its anchor is offscreen. Finished touch selections project each
  handle from its retained endpoint, so a visible handle can be dragged even
  when the other endpoint is offscreen. Finished table-cell selections also
  keep their range and source copy in a virtualized block. Shift extension
  first resolves an offscreen anchor cell's bounds, then clamps the target
  to that cell. Active mouse drags in source-mapped text keep a virtualized
  layout when the anchor goes offscreen. They keep fragments of the anchor
  block and only assemble the intervening blocks when copying. Gestures
  that need offscreen table-cell geometry or cross into another view still
  expand the layout, as do active drags through Markdown without source
  positions.
  Clipboard copy sizes the buffer from the selected participants' text.
  Callers using the C++ bounded copy callback receive 64 KiB per participant.
  Under `-markdown=mini` the parser
  keeps no positions, so source mapping is unavailable (`src/base/text.cpp`,
  `CopyTextHitsFiltered` in `src/gpui/gpui.cpp`).
- **Selected rows that scroll out of a virtual list keep copied text.** Rust
  projects the selection onto the row's document. The painted runs end with
  their frame here, so the row's text is copied before the frame that may
  drop it, whole and on either side of each end that is level with it
  (`src/base/text_selection_scrolled_out.cpp`). While a drag goes on, a
  pointer level with a row that left by the side of a horizontal list takes
  all of that row or none, where Rust would cut it at the pointer. An end
  already out of view is not compared with other lists that scroll on their
  own, as Rust does to give up rows between the two.
  Rows without a unique element id are not followed: nothing else tells them
  apart from one frame to the next, and Rust asks for an id where it is
  optional here.
- **A selection within one text is a range of its document.** Between texts it
  is what the two window points cover, as in Rust
  (`TextSelectionRangesUpdate`). Within one, an end in a margin keeps the
  nearest offset, so a TextView's own side-by-side blocks, such as table
  cells, copy in document order (`src/base/text_selection.cpp`).
- **Markdown inline HTML uses the existing run marks.** The full parser's
  inline projection stores link attributes with the run. The mini parser
  displays the tags as literal text (`src/base/text.cpp`).
- **HTML block alignment is stored on the projected blocks.** Markdown
  appends reparse from the document start when the tail needs an enclosing
  aligned div (`src/base/text.cpp`, `src/base/text_format.cpp`).
- **Mixed inline rows align after flex layout.** The text, inline code and
  atomic objects share an offset that also applies to hit testing and editor
  geometry. Oversized code spans retain their internal wrapping
  (`src/base/text.cpp`).
- **Trailing spaces hang in word-by-word inline flow.** A word's trailing
  spaces may extend past the line end, as they do in a browser, so adding a
  space or a styled run at a paragraph's end doesn't rewrap the earlier text.
  This uses a taffy style field that upstream taffy doesn't have,
  `Style::flexHangEnd`: the end of the last item on a wrapping flex line may
  overflow by that much without breaking the line or shrinking its items
  (`src/taffy/compute_flexbox.cpp`, `PrepareInlineHang` in
  `src/gpui/gpui.cpp`, `src/base/text.cpp`).
- **Failed images stay single selection targets.** The inline image fallback
  displays the icon and alt text inside the original image bounds and keeps
  the image's link target. Image-only paragraphs, headings and cells reuse
  the fallback with their declared dimensions (`src/base/text.cpp`).
- **The window's selection of painted text needs no layer.** A participant
  registers only while a `TextSelectionLayer` is rendering, as Rust's
  `WindowSelectionState::existing` asks, but the selection of the runs the
  frame paints is the window's own and works in a window with no layer,
  which Rust's would not. Participants register as their view builds rather
  than at prepaint, so a registration made before the layer renders on a
  window's first frame is dropped. A run under no `text_selection_scope`
  takes its focus trap as its scope, which is what confines a dialog's text:
  the dialogs name no scope of their own (`src/base/text_selection.cpp`,
  `ElSelectionScope` in `src/gpui/gpui.cpp`).
  TextView paints touch handles at the shaped selection endpoints and clips
  them to the same content mask as the selected text.
- **A chart's tooltip datum is what `Data(..)` gave it.** The charts hold
  numbers rather than mapping a `data: Vec<T>`, so the datum the tooltip
  closures receive is an item of what `Data(..)` gave the chart, or the
  chart's own number for the point (`ChartTooltipContent::Datum`,
  `src/ui/chart.h`).
- **The series charts share one canvas.** Rust's area, line, bar, candlestick,
  radar and scatter charts are each a `Plot` painted by `PlotElement` over
  gpui's `canvas()`. Here they build one element, a gpui canvas (`CanvasEl`,
  `src/gpui/gpui.h`) carrying a `ChartSeries`, which one painter draws
  (`src/ui/chart_paint.cpp`). `CanvasEl` takes the paint callback and its
  data; a canvas that needs `canvas()`'s prepaint half uses `El::prePaint`.
  Candlestick and bar charts share a stack band scale within that paint
  call, with geometry indexed directly by datum position.
- **Base plot values are float.** The scales take `float` domains, so
  Rust's `PlotValue` bound (f32, f64, Decimal) has no counterpart, and a
  range is a pointer and count read as its first two entries. There is no
  `PlotElement` or `Plot` trait: charts track hover with `TrackHover` and
  their appear with `TrackAppear` under their own id scope
  (`src/base/plot.cpp`), and `Plot::interactive` / `appear_generation` are
  `PlotInteractive` / `AppearGeneration` on each chart. A gradient stroke
  on a line or area runs over the box of the points the path passes
  through, where GPUI's spans the tessellated path's bounds; a natural
  curve's overshoot between two points is outside it.
- **The shell window host follows root.rs.**
  `ShellRootOf` is `window.root::<ShellRoot>()`, the root owns its own tooltip layer
  (`Window::rootTooltip`), a background press blurs the focused field, and
  an application mounts with the default policy. A focusable element taking
  a press marks it `pressTookFocus`, which `WindowDefaultPrevented` reports
  as GPUI's focus handler preventing the default does, but which still
  lets the field under it place its caret.
- **Registered typed parts can render twice.** A typed part is rendered
  standalone and again by its parent. A retained InputState hands a change
  to at most 16 components rendering it in one frame (`src/component_shell/`).
- **Shell scrollbars use the viewport's integrated bar.** Scroll and
  Scrollbar share current-frame axis and visibility settings regardless of
  sibling order, but `viewport_from_layout` uses the Scroll viewport's box
  rather than a separately laid-out overlay (`src/component_shell/scroll/`).
- **Settings text and number fields have no getter or setter.** The field's
  own InputState holds the value, seeded once from the item. It is keyed by
  the item's place, so it keeps its text when another setting takes that
  place (`src/ui/setting.cpp`).
- **Registered-component counts are held to INT_MAX, which reads the same.**
  The registry reads a usize as 64 bits and checks it as Rust does, and the
  numbers a script can see are 64-bit: a Badge's count and max,
  Pagination's pages, a chart's values (f64 for its tooltip and labels) and
  a listener's argument. The other usizes reach components that count in
  `int` and are clamped to INT_MAX, which behaves as Rust's value does for
  any input a window can show: a selected index (tabs, toggle groups,
  steppers, a settings page) or a span past the last item selects or spans
  the same; a tick margin past the data labels the same points; and a count
  that is rendered (Rating stars, OTP groups, calendar months, radar grid
  levels, textarea rows) hangs at either size, as Rust's would. A
  MessageScrollerState length past INT_MAX is refused, since this tree's
  int-indexed Vec cannot hold it; Rust would abort allocating
  it (`src/component_shell/compound/common.cpp`).
- **A start or middle ellipsis measures off the shaped run.** It measures
  characters off the shaped run where Rust sums each one's advance, which
  differs only by kerning (`src/shell/style.cpp`,
  `TruncateTextStartOrMiddle`).
- **Font features are one flag, and the browser ignores it.** GPUI's
  `FontFeatures` is any list of OpenType (tag, value) pairs; here it is
  `FontFeatures::TabularFigures` or none — `tnum`, the one gpui-kit names —
  carried as a bit of the text weight word. Canvas2D has no
  `font-variant-numeric`, so in the browser the TimeField's digits stay
  proportional (`kFontTabularNums`, `src/gpui/paint.h`).

- **The highlighter state has no factory.** The themed layer installs the
  implementation itself. A multi-edit change past 64 MB of reconstructed
  per-edit text falls back to a whole-document update
  (`src/base/input.cpp`, `src/ui/highlighter.cpp`).
- **No language server.** Every seam in `input/editor/lsp` is ported —
  completion, resolve, ghost text, hover, signature help, rename, code
  actions, document highlights, document colours, semantic tokens, go-to-definition — but there is
  no JSON-RPC, no child process and no `lsp_types` (hard rule 3). A provider
  is a function pointer an application fills. Signature help providers answer
  synchronously, and an edit or a caret move asks again on the next frame.
  Rename providers do too, so the field never shows that it is loading
  (`src/base/input_rename.cpp`).
- **Editor hover uses a synchronous provider and a caret word range.**
  `HoverProvider` returns Markdown immediately. The editor anchors it to
  the word at the caret and invalidates a response if the provider moved
  the caret or changed the document while running. Rust's provider can
  return asynchronously with its own range (`src/base/input.cpp`).
- **Syntax colouring uses a scanner.** `src/ui/syntax.cpp` in
  tree-sitter's place: comments, strings, numbers, keywords, type names, and
  what position alone settles. Nothing that needs a tree (rename, semantic
  scope) can be asked of it. Folding scans bracket pairs, SQL SELECT clauses,
  Python suites, continued Python statements, Python operator and
  adjacent-string expressions, and ATX Markdown sections
  (`src/ui/highlighter.cpp`). Each section ends before the next heading at
  its level or above. Setext and other grammar-specific heading forms remain
  covered by the Rust parser. The editor scans
  supported Markdown fences with their language scanner. Unknown languages
  and Markdown inside Markdown fences stay literal. Rust budgets and defers
  Tree-sitter injection queries. The editor's lexical scan runs over the
  document and filters styles to the requested range. Grammar-specific nodes
  still require the Rust parser. The optional `syntect` feature (syntect and
  two-face) is the same exclusion and is not vendored. Bracket matching asks
  the scanner what is a string or a comment, so brackets in an interpolation
  don't count and those in a regular expression do.
- **Bracket outlines are painted over the text.** The row that draws the text
  draws its selection too, and the outlines have to be over that
  (`PaintBracketOutlines` in `src/base/input.cpp`). A host that parses in the
  background calls `InputRefreshBracketMatches` when it is done; Rust searches
  again when the highlighter applies its fold candidates.
- **Diff owns its selection and painted geometry.** `src/ui/diff.cpp`
  uses source-byte endpoints for text and a separate line range for review.
  The focused diff handles copy and its paint runs provide glyph bounds.
  The window's touch handles extend the diff's retained source-byte selection
  and scroll the diff when held near the vertical viewport edge. Pointer and
  touch drags track each endpoint's file. Source copy is available while the
  endpoints share a file.
  Rebuilding a disclosure preserves measured heights before and after the
  changed rows. Switching display modes measures the new column geometry.
  The diff body handles arrow, page and endpoint scrolling independently
  of the Shift-arrow review selection.
  Inline emphasis and built-in syntax scanning are prepared one file at a
  time on the background executor.
  Character and word comparisons use Unicode 17 grapheme and word boundaries
  and the same Myers search and edit compaction as Rust.
  Character hover and click
  (`OnTextHover`, `OnTextClick`) use the same painted run geometry as diff
  selection. Unwrapped text remains targetable across the row height.
  Application highlighters run once per hunk side. The owned callback API
  prepares spans on the background executor. The borrowed callback API
  keeps its UI-thread contract.
  Without soft wrap, both modes use the runtime's horizontal scrollbar
  around the vertical list. The source scrolls inside fixed
  gutters and headers. The initial scroll range ranks lines by Unicode
  display-cell width, and wider painted lines extend the range using
  their actual shaped width.
  The gutter marker lane is one row square inside the fill-width row.
  An outside press clears the gutter range and reports the change.
  `SetSelectedLines` updates the range programmatically. The story page
  shows every example patch from `diff_story.rs`
  (the pull request is the review, added, deleted, and mode files
  together), previous/next, and the options menu (example, mode,
  context, inline, separator, indicator, tint, hover, and wrap). The
  Alex review comment is on the pull request. The Rust scanner resets
  between hunks and recognizes generic function declarations.
- **`tig` uses the native process runner.** The desktop example captures Git
  output up to the representable string size (`examples/tig.cpp`).
- **The Base showcase colors the Rust scanner's captures.** It uses the
  showcase's syntax palette and brace folding rules. Syntect supplies
  more detailed captures upstream (`examples/showcase/editor.cpp`).
- **Process CPU %** is a Win32/procfs times delta, not `sysinfo`. First sample
  is 0; values are in the same ballpark, not bit-identical.
- **The scene graph is still smaller than GPUI's.** `src/gpui/scene.h`
  collects, orders and culls through per-element stacking contexts. It caches
  offscreen coverage bitmaps for solid fills and round-cap strokes up to 160
  device pixels per side; gradients, other strokes and larger paths keep the
  retained geometry path. Every paint backend records; the renderer half of
  GPUI's scene graph was ported as two more Windows backends and removed
  (`obsolete-windows-backends.md`).
- **A repaint rebuilds the whole element tree.** `Notify` picks the right
  windows (see AGENTS.md), but an `El` is arena-allocated per frame, so hover,
  focus and animation are resolved while the tree is built. Layout _is_ kept
  across frames.
- **Dialogs, sheets and notifications draw inside their window** — which is
  where Rust draws them too; they are `Root` layers, not windows. Real second
  windows do exist (`StoryOpenWindow`).
- **Text selection is character-accurate through the platform hit-test.**
  A `Scrollbar` pairs by element id; the shared-slot `SharedScroll` enum and
  its scroll-area-versus-list collision warning have no counterpart.
- **Icons fall back.** `assets/icons/*.svg` are Lucide's own files; where the
  folder is missing, `DrawIcon`'s stroke sketches cover every `IconName`.
- **Colours in an SVG icon are drawn.** Rust's `svg()` is a mask in the
  text colour; here a colour a shape or its container names is kept, except
  plain black on `<svg>` or `<g>`, which stays the caller's.
- **wasm is not a desktop** — one window, `AppRun` never returns, no threads,
  no blocking `HttpGet`, browser-async HTTP subject to CORS, async image
  decode, clipboard mirror, and `sysinfo` reports the tab. The portable
  accessibility tree is mirrored into canvas fallback content for roles,
  labels, state, focus and supported actions. Exposed text fields mirror the
  caret and selection in both directions, including bounded text excerpts.
  Bounded sliders expose a native range input and send browser value
  actions through the same slider setter used by desktop bridges. The story page
  accepts `?story=slug&dark=1` for Rust's embedded story shape. Keyboard and
  paste stay scoped to its canvas, which can sit anywhere on a host page.
  The host changes appearance live with
  `Module.set_theme(dark)`. An opaque manual redirect is refused because the
  browser hides the target that the shell must capability-check.
  See the browser section of AGENTS.md.
- **Native webviews are child surfaces.** Desktop hosts clip the child
  to the content mask and keep the page's full size and scroll position.
  Linux and macOS also prepare full document bounds on a hidden child
  when its clip is empty.
  Omitting its element hides the native child while retaining the loaded page.
  macOS composites deferred GPUI layers above the live WKWebView. Linux
  blends them in an ARGB X11 window when a compositor is available.
  Windows uses a layered overlay above WebView2 and a DirectComposition
  layer when the host is translucent. Both use a separate input region.
  The same native layers are used when scene recording is disabled.
  On X11 without a compositor, XComposite keeps a live pixmap of the host
  and its webviews. XDamage refreshes the blended overlay without a GPUI frame.
  When XDamage is unavailable, the X11 event loop refreshes the same live
  pixmap while the overlay is visible. Servers without the compositing
  extensions use drawing and input cutouts with asynchronous snapshots
  (`src/webview/webview.cpp`).
- **WebView2 file drops release the OLE storage medium after each read.**
  Windows uses the Shell item array when `CF_HDROP` is unavailable, including
  for long paths, and copies the paths before releasing their native storage
  (`src/wry/wry_win.cpp`).
- **Linux webviews use the GPUI scale for X11 geometry.** The wrapper
  sends device-pixel bounds and overlay regions to the X11 child. GTK's
  own scale converts those bounds to its widget allocation. Page zoom
  is `WebViewMatchPageScale`, which multiplies the script's zoom
  so a later scale match does not reset it. Wayland is unsupported here
  as upstream: the window is X11, which is the backend WebKitGTK can
  embed into. A failed create whose reason names X11 tells the script
  to start the shell with `WAYLAND_DISPLAY=` empty.
  The GtkPlug forwards keys to the host before GTK chooses a focused inner
  widget. This also covers a page that has yet to receive focus
  (`src/wry/wry_linux.cpp`).
- **macOS webview drag positions account for the child view.** The pinned
  Wry backend flips a window-relative point using the view's height; this
  port first converts it into the child view, then normalizes the top-left
  origin (`src/wry/wry_mac.cpp` emitDrag).
- **No webview on wasm.** `src/wry/wry_unsupported.cpp` answers. The Linux one,
  `wry_linux.cpp` over WebKitGTK 4.1 (a soft dependency), requires
  `libwebkit2gtk-4.1-dev` at build time. Without it the same file supplies
  stubs. `src/wry/readme.md` has both.

- **A grid repetition with the wrong number of line-name sets does not
  abort.** Rust panics unless `line_names` is empty or exactly one set
  per line (`track count + 1`). This tree has no exceptions, so a
  mismatch contributes no names and the tracks are still counted
  (`compute_grid.cpp`).

## Not ported, on purpose

Per-crate exclusion lists live with the crate: `src/taffy/readme.md`,
`src/markdown/readme.md`, `src/markdown-mini/readme.md`,
`src/html5ever/readme.md`, `src/html5ever-mini/readme.md`, `src/wry/readme.md`
and `src/autocorrect/readme.md`. `.claude/skills/update-port/crates.md` lists
the dependencies we replace rather than port.
