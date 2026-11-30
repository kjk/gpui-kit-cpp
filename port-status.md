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

Processed through `0bb3783e634b107c289add39423adf2584977113` (2026-11-26,
theme: Probe the UI font after init's update, not inside it (#4157)).
The foreground queue resolves a default UI font after initialization.
An app's explicit family skips the probe. A resolved family is projected
to Base and refreshed in existing windows.
The current update target is
`0bb3783e634b107c289add39423adf2584977113`.

## Known gaps vs Rust

- **Mobile LiveRegion announcements use a window listener.**
  `WindowOnAccessibilityAnnouncement` delivers nonempty changes with the
  status node ID and priority. UIKit hosts can forward these events through
  `IosPostAccessibilityAnnouncement`. Android hosts with an
  `AccessibilityNodeProvider` use `AndroidAccessibilityLiveRegion` on the
  virtual node and `AndroidPostAccessibilityAnnouncement` to send its text
  change. The host owns the provider and maps the GPUI node ID to its virtual
  node ID. Windows, macOS, Linux and web windows deliver announcements
  through their existing native bridges.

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
- **Window frame and placement differ from `WindowOptions` / `Window`.**
  Bounds are `ScreenBounds` in the platform's own unit (device pixels on
  Windows and X11, points on macOS), not logical `Pixels`, and are the outer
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
  draws the preview with `ImageList_BeginDrag`; the last data object stays
  connected until the next drag or exit, for targets that read it late.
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
- **Disabled selection controls retain path-based focus positions.** Their
  derived IDs resolve during layout, so C++ keeps their place in the focus
  order with Tab stops off. Explicit handles on disabled controls are kept
  only while focused (`src/base/button.cpp`).
- **The table frame benchmark measures arena use.** Its memory column
  reports bytes used to build the frame in C++ (`bench/TableFrameBench.cpp`).
  The Rust benchmark reports total allocation calls and bytes.
- **Link tooltips build frame-local elements.** Rust retains its tooltip
  view entity. C++ invokes the builder on each visible frame and passes it
  the owning view context and URL (`src/base/tooltip.cpp`).
- **Button action tooltips resolve shortcuts during the button's frame.**
  The overlay retains the formatted shortcut through its show delay. As with
  C++ `Kbd::ForAction`, an omitted context looks up unscoped bindings
  (`src/ui/button.cpp`, `src/base/tooltip.cpp`).
- **Client corner radii shape the painted window.** The frame, root and
  title bar use `window.radius`. Rust also supplies the corner radii to
  its Wayland compositor integration. This port uses X11 on Linux
  (`src/ui/window_border.cpp`).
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
  on resize. Editor rows shape VT, FF, CR, NEL, LS and PS as spaces of the same
  byte length (`TextNoLineBreaks`) so the shaper keeps them in one row.
- **Media and volume keys have names.** Rust's gpui names none of them. This tree
  binds `medianext`, `mediaprev`, `mediastop`, `mediaplaypause`, `volumemute`,
  `volumedown` and `volumeup`, with the Win32 codes. X11 maps the XF86 audio
  keysyms, macOS the system-defined media key events, and Windows and the
  browser deliver the codes as they are.
- **One engine.** Upstream selects GPUI Fast with the `gpui-fast` Cargo
  feature. This tree is that engine's C++ port and has no second backend
  to switch.
- **Upstream package names.** `crates/component` remains `src/ui/` here;
  `gpui.h` and `AppNew`/`ThemeSet` provide the Kit facade and initialization.
  Rust procedural macros and Cargo publishing have no C++ runtime counterpart.
  The GPUI reference is `gpui-pre` 0.3.14 (Zed `f126950f9d3b`). Layout is
  taffy 0.15.0. The other ported dependency versions are unchanged.
- **Base Root's Tab and copy actions are the runtime's.** Base Root's Tab /
  shift-Tab / copy actions are the runtime's for every window (`FocusNext`,
  `WindowSelectionCopy`), and WindowState's tooltip overlay is the window's
  own (`src/base/root.cpp`, `src/ui/root.cpp`).
- **Scrollbar track clicks follow Windows.** A click pages; Shift+click jumps
  the thumb to the pointer. Rust jumps on every click
  (`src/gpui/window_common.cpp`).
- **Replacing an owned context menu handler cancels its queued requests.**
  Rust retains a clone of the old handler through dispatch. C++ releases
  the handler's data when it is replaced (`src/base/input.cpp`).
- **Scroll bounce builders do not panic.** `WithTracking` and
  `WithMaxStretch` leave a non-positive or NaN value unchanged. Rust
  panics (`src/base/scroll_bounce.h`).
- **DockToggleEvent is a listener on DockState.** Rust emits
  `EventEmitter<DockToggleEvent>` on the component `DockArea`, and only
  `DockSkin`'s controls raise it. The entity here is `DockState`
  (`src/base/dock.h`), so the event is `onUserToggle`, beside `onEvent`.
  A click on a collapsed side's tab opens that side and reports it; Rust
  only opens the bottom strip.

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
  Mapped Markdown text endpoints survive reflow and can reattach after an
  enclosing virtual list omits their row. A selected TextView retains its last
  plain text, Markdown and source range while the row is absent.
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
- **The series charts share one canvas.** Rust's area, line, bar, candlestick
  and radar charts are each a `Plot` painted by `PlotElement` over gpui's
  `canvas()`. Here they build one element, a gpui canvas (`CanvasEl`,
  `src/gpui/gpui.h`) carrying a `ChartSeries`, which one painter draws
  (`src/ui/chart_paint.cpp`). `CanvasEl` takes the paint callback and its
  data; a canvas that needs `canvas()`'s prepaint half uses `El::prePaint`.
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
  MessageScrollerState or OtpState length past INT_MAX is refused, since
  this tree's int-indexed Vec cannot hold it; Rust would abort allocating
  it (`src/component_shell/compound/common.cpp`).
- **Component-shell gaps against the Rust components.** MenuItem/Menu
  `disabled` and the retained forms' `disabled()` are inert (upstream
  records them as common behaviors and drops the op — ported as-is).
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
  implementation itself. A multi-edit change past 64 edits or 64 MB of
  reconstructed per-edit text falls back to a whole-document update
  (`src/base/input.cpp`, `src/ui/highlighter.cpp`).
- **No language server.** Every seam in `input/editor/lsp` is ported —
  completion, resolve, ghost text, hover, code actions, document colours,
  semantic tokens, go-to-definition — but there is no JSON-RPC, no child
  process and no `lsp_types` (hard rule 3). A provider is a function pointer
  an application fills.
- **Syntax colouring uses a scanner.** `src/ui/syntax.cpp` in
  tree-sitter's place: comments, strings, numbers, keywords, type names, and
  what position alone settles. Nothing that needs a tree (rename, semantic
  scope) can be asked of it. Folding scans bracket pairs, SQL SELECT clauses,
  Python suites, continued Python statements, and Python operator and
  adjacent-string expressions (`src/ui/highlighter.cpp`). Other
  grammar-specific nodes still require the Rust parser. The optional `syntect` feature
  (syntect and two-face) is the same exclusion and is not vendored.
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

- **A grid template's tracks live on the layout node, not in the frame.**
  gpui's Style carries the same simplified `GridTemplate` upstream's Styled
  names — a `repeat(<n>, minmax(<min>, 1fr))` per axis, never an arbitrary
  track list — plus four `GridLine` placements (auto, a line or a span).
  taffy keeps grid-template-* as a Slice, and the style it holds lives in the
  node across frames, so the one track and the repeat() that names it are
  stored on the node's record: a Slice into the frame arena would dangle one
  frame later. A changed template is spotted by value and forces the restyle
  itself, since the node's stored style shares the storage that was just
  rewritten (`src/gpui/gpui.cpp`, ToTaffyStyle and LayoutNode).

- **`container_query`'s contents are laid out in the scratch layout.** Rust
  renders them at prepaint and lays them out with `layout_as_root`, a real
  layout of a tree that did not exist when the frame was measured. Here the
  contents are built at prepaint from the box's laid-out size and laid out by
  `LayoutEl` in the measure cache, the way `uniform_list` builds and lays out
  its rows; the box is built once per frame, so a resize switches contents on
  the same frame. A `container_query` inside another one's contents is
  therefore measured only and paints empty: its prepaint is a scratch pass and
  has no real tree to build into (`El::prePaint`, ContainerQueryEl).

- **MousePressure is one platform's event, as upstream.** `PressureStage`,
  `MousePressureEvent`, `El::OnMousePressure` and the capture/bubble dispatch
  are platform-free; the macOS window builds the event from a Force Touch
  trackpad's `pressureChangeWithEvent:` (NSEvent's stage 0/1/2 and pressure
  0..1), which is the only source Rust has. The Windows, Linux and wasm
  windows never send one, so an example that displays the stage stays at Zero
  on those platforms — Rust's do too. Only one listener per element is kept,
  with the pass it was registered for, the way `on_mouse_down` works here;
  Rust allows a bubble and a capture listener on the same element
  (`src/gpui/window_common.cpp`, `tests/MousePressureTests.cpp`).

- **Text wraps only where white_space names it.** Rust's `TextStyle` defaults
  to `WhiteSpace::Normal`, so a string in a narrow box wraps; here an element
  wraps only through `El::Wrap()` or the cascading `WhitespaceNormal()`, and
  the default is nowrap. That keeps every existing screen where it was
  measured, and it means a port of a Rust example must name
  `WhitespaceNormal()` where the Rust source leans on the default. The
  ellipsis has the same shape: this tree has one truncation — one line, an
  ellipsis at the end — where Rust has `TextOverflow::Ellipsis` and
  `Truncate(<string>)` per line. `TextEllipsis()` and `Truncate()` draw the
  fixed end ellipsis; a custom truncation string (Rust's `Truncate("")`) has
  no port, so a box that needs one wraps and clips at its edge instead.
  `LineClamp` clamps a box height, so `LineClampLines(n)` — styled.rs's
  `line_clamp(lines)` — turns the count into line height times n plus the
  padding and border the text is framed by. Text decoration cascades from the
  box that names it, as upstream (`src/gpui/gpui.cpp`, PrepareEl).

- **`uniform_list` keeps its scroll position in element state.** Rust's
  UniformList owns a `UniformListScrollHandle` unless the caller tracks one,
  and the element state carries the offset either way; here the offset and
  the row height live in an entity keyed by the list's id under the view that
  rendered it (`ElementStateEntity`), and the wheel reports into it through
  `VirtualList`'s `onScroll`. The rows come from one row builder rather than
  Rust's range closure — the port has no closures — and the row height is
  item 0's, measured on every prepaint with the list's inherited text style,
  exactly as `measure_item(None, ..)` measures it upstream. The element draws
  no scrollbar, as upstream (`src/base/virtual_list.cpp`, UniformListEl).

- **A pattern background is drawn as bands, not in a shader.** Rust's
  `pattern_slash` packs its stripe width and interval into the float a
  gradient keeps its angle in — here `Background::angle` carries the same
  packed number, so a Background keeps its layout — and the renderer's quad
  shader paints the stripes. This tree's painter has no shader: `FillBackground`
  walks one 45-degree band per period inside the box's clip, anchored at the
  box's top-left, which is what makes two boxes of the same height line up.
  The stripes are exact only for a clip rectangle — a rounded pattern box is
  clipped square, where the shader follows the corners — and the band edges
  are antialiased by the path fill rather than the shader's step
  (`src/gpui/gpui.cpp`, FillBackground).

- **Actions and the keymap are on the public surface.** Rust's `KeyBinding`,
  `actions!` and `cx.bind_keys` are gpui's own API; here `ActionOf`,
  `KeyBinding` and `KeymapBind` are declared in gpui.h so an example or an
  application can reach them with nothing but `#include "gpui.h"`, while
  keymap.h keeps the matcher and the rest (`src/gpui/keymap.h`).

- **A window closes with `AppQuit`, and the last one ends the loop.** Rust's
  `window.remove_window()` and `cx.quit()` are one call here for closing a
  window (`AppQuit`) and no call for quitting: `AppRun` returns once no window
  is open, so an `on_window_closed` observer that calls `cx.quit()` has
  nothing extra to do. `AppOnWindowClosed` still reports every closure, and
  the window a hook sees is not yet marked closed (`src/gpui/window_common.cpp`,
  WindowClosed).

- **`:focus-visible` is `El::FocusVisible`.** The refinement is kept beside
  the plain focus one and applied in PrepareEl only while the window's last
  input was the keyboard — the same `lastInputKeyboard` that
  `WindowLastInputWasKeyboard` reports, cleared by a press. The example-facing
  spellings are `FocusBorder` / `FocusVisibleBorder`, since gpui.h alone has no
  `StateStyle`; `Focus` / `FocusVisible` take one for callers inside the port.
  Tab order is read from the elements (`TabIndex`, `TabStop`), where Rust keeps
  it on the `FocusHandle` — the walk (`FocusNext`) is the same
  (`src/gpui/gpui.cpp`, PrepareEl).

- **`snap_to_window_with_margin` is `El::AnchorMargin`.** An anchored box
  keeps 4 DIPs from the window edge by default, which is
  `Positioner::snap_to_window`'s own margin; the setter moves it to the
  example's 8. Deferred priority is `DeferredLayer(n)`, and a nested deferred
  inside a higher layer paints above its parent (`src/gpui/gpui.cpp`,
  PlaceAnchored).

- **A corner anchor is `AnchorCorner`, and the anchor example is flex, not
  grid.** `AnchorCorner(anchor, margin, offset)` puts the popup's named corner
  on the opposite edge of its *parent* box — the port's reading of
  `anchored().anchor(corner)`, matching `AnchorPosition`'s "opposite edge"
  rule — so a top-left button's label is anchored by its bottom-left and sits
  above it. Rust computes a `position` by hand and passes it; the corner choice
  replaces that. `anchor.cpp` arranges its nine buttons in a flex column of
  three rows rather than `grid().grid_cols(3)`, so the example is the same 3x3
  whatever the grid's auto-placement does with nine definite-width items in a
  128-DIP box (`src/gpui/gpui.cpp`, PlaceAnchored).

- **A menu row with no rows under it is a row, not a submenu.** Rust's
  `MenuItem::submenu(Menu::new(label).disabled(true))` with an empty menu has
  no rows to open, so the port draws it as a disabled row carrying the label;
  every other row kind (`separator`, `checked`, `disabled`, `os_submenu`'s
  `MenuRole`) maps one to one. The bar itself is installed with `AppSetMenus`
  and only reaches the screen where the platform has one
  (`src/gpui/window_common.cpp`, AppSetMenus).

- **`ListState` is `ListEl` plus a `ListScroll` the view owns.** Rust's list
  element keeps `ListState` (offset, content size, viewport, per-item heights)
  in an `Rc` the caller clones; here `ListEl` builds the visible rows out of a
  size per item and writes the three numbers back into the caller's
  `ListScroll` after each layout, which is what a hand-drawn scrollbar reads.
  A caller that starts the list scrolled to the bottom seeds a large offset and
  the first layout clamps it — `ListAlignment::Bottom`'s effect — and
  `measure_all()` is not needed because the sizes are handed in. The list is
  gpui's own engine, in `src/gpui/elements_list.cpp`, the way Rust's list is
  gpui's: `UniformListEl` and `ListEl` were first built on crates/base's
  `VirtualList`, which made a gpui element depend on the base crate, and were
  moved out of it. base keeps its own `VirtualList` for the components that use
  it, and the two share no rows or state.

- **A tab group is one stop the walk enters where it left.** `El::TabGroup`
  marks an element; its stops are collected with the group's id and the
  group's tab index, so the group sorts where its own index puts it, and
  `FocusNext` enters at the child `WindowSetFocusId` last focused in it
  (`WinOpts`-independent window state, pruned when the group is not in the
  frame) — Rust's `last_focused_child` on the group's element state. The tab
  index and the stop flag live on the element here, where Rust keeps them on
  the `FocusHandle` (`src/gpui/gpui.cpp`, CollectFocus / FocusNext).

- **A drag has no view of its own.** Rust's `on_drag(payload, render)` returns
  a view that gpui paints under the pointer for the life of the drag; an
  element here carries a payload (`OnDrag`) and no view, so the view that
  started the drag draws the preview itself while `WindowActiveDrag` is
  non-null, from `WindowPointerPosition`. A drag start invalidates the window
  so that frame happens, and the drag's payload is picked up from the
  innermost box on the hit chain, so `on_drag` on a row still works when the
  press lands on the row's label (`src/gpui/window_common.cpp`,
  DispatchMouseDown). Because the shot harness's synthetic press has no real
  button state, the preview is covered by `tests/DragDropTests.cpp` rather than
  by a screenshot.

- **Easings, `Animation`, `WithAnimation` and the spring are gpui's.**
  crates/gpui owns `ease_in_out`, `bounce`, `percentage`, the
  `Animation`/`with_animation` combinator and `SpringConfig`/`SpringState`/
  `SpringTarget`; here `EaseFn`, `EaseLinear`, `EaseQuadratic`, `EaseInOutQuad`,
  `EaseOutQuint`, `EaseBounce`, `EaseBounceInOut`, `Animation`,
  `WithAnimation`, `MotionResult`, `kDefaultSpringEpsilon`, `Spring`,
  `SpringState`, `SpringStep` and `SpringAdvance` are declared in gpui.h and
  implemented in `src/gpui/window_common.cpp`. base keeps what is base's own:
  `cubic_bezier`, the cubic easings, `Lerp`, `EffectTransition`, the motion
  timeline/keyframes/stagger, and the *policy* around a spring
  (`SpringValue`/`SpringSeed`, which add the window-keyed slot and the
  reduced-motion check). `src/base/motion.h` aliases the gpui names into
  `motion::`, so the components built on the base crate are unchanged.

- **Still to go up into gpui for the zed examples (Batch 4).** With the list
  elements, the easings, `Animation`/`WithAnimation` and the spring now gpui's,
  what the remaining zed examples still want and this tree spells differently
  or not at all: `PathBuilder`/`PathStyle`/`StrokeOptions`/`LineJoin` (the port
  has `Path` + `PathStroke(width, colour, roundCaps)`), `ColorSpace` (sRGB vs
  Oklab gradient interpolation), an `svg(path)` element (Base's `Icon` draws a
  path icon, `src/gpui/svg.h` has the painter), and
  `HitboxBehavior`/`WindowDecorations`/`TitlebarOptions` (the window border and
  `WinOpts` cover the parts the port draws).

- **`svg(assetPath)` is `SvgEl`, and the shadow scale is on `El`.** gpui's
  `svg(..)` draws an asset from the source at the box layout gives it; here
  `SvgEl(a, path)` / `SvgEl(a, path, size)` is the same element a compiled
  `IconEl` is, so the path resolver and the bytecode cache are shared. gpui's
  `Styled::shadow_2xs` .. `shadow_2xl` are `El::Shadow2xs()` .. `Shadow2xl()`,
  carrying tailwind's values (two BoxShadows for sm..xl); `rounded_full` is
  `Radius(kRadiusFull)`, which the painter clamps to half the box
  (`src/gpui/gpui.cpp`).

- **An SVG has no `Transformation` beyond a turn and an alpha.** GPUI's
  `svg().with_transformation(Transformation { scale, translate, rotate, alpha })`
  maps here to `El::Rotate` (turns, icon/SVG painters only) and `El::Opacity`
  (alpha, the same cascade every element has). `scale` and `translate` are not
  ported: they need a non-layout field on `El`, whose size the header asserts,
  and no gpui-kit crate asks for them. A caller that needs the drawing shifted
  or scaled inside its box moves the box or uses the size the element already
  has; `port-status.md` records the gap rather than paying the element size for
  it. `SvgElExternal` covers `svg().external_path(..)`; `SvgElData` covers
  `svg().data(..)`.

- **`with_spring` and `SpringConfig`/`SpringAnimation` are gpui's, and rotation
  is an icon property.** `SpringConfig` (stiffness/damping/mass) and
  `SpringAnimation` (`To`, `WithEpsilon`) are declared in gpui.h, and
  `WithSpring(cx, el, id, animation, apply, user)` runs the port's
  `SpringAdvance` on a keyed state, applies the value and asks for a frame
  while it moves — Rust's `element.with_spring`. `SpringFromConfig` maps
  stiffness/mass to the `Spring`'s response time, and the damping ratio is the
  same number `canonical()` reports. gpui's `Transformation` has no port: a
  rotate is `Style::rotate`, which only the icon painter reads, so an SVG (an
  icon element) turns and an arbitrary subtree cannot (`src/gpui/gpui.h`,
  `src/base/motion.h`'s `SpringValue` is the reduced-motion policy over the
  same spring).

- **`is_movable` and `app_owns_titlebar_drag` are `WinOpts::movable` and
  `WinOpts::appOwnsTitlebarDrag`.** A caption the platform must not drag is
  reported as client area on Windows (`HTCLIENT` from `WM_NCHITTEST`), macOS
  gets `[window setMovable:NO]`, and `AppDrag` — the port's
  `window.start_window_move()` — refuses on every platform. X11 has no way to
  turn off the window manager's caption drag, so there only `AppDrag` is
  affected. `WinOpts::clientTitleBar` is the `TitlebarOptions` that makes the
  view draw the caption; it is also how `titlebar: None` is spelled, since
  dropping the native caption is what the two share — a view that draws no
  titlebar leaves it bare (`window_positioning.cpp`)
  (`src/gpui/window_win.cpp`, `window_mac.cpp`, `window_linux.cpp`, AppDrag).

- **`PathBuilder` records segments and builds the path when it paints.** A
  `Path` here is recorded into the paint context that draws it, so the builder
  cannot hold one: `src/gpui/path_builder.cpp` keeps the segments in the
  builder's arena (which is why a view builds a path once and paints it every
  frame) and `PathBuilderBuild` turns them into a backend path at paint time.
  `PathBuilderArcTo` takes SVG's elliptical-arc parameters; equal radii are a
  circle (the port's `PathArcTo`), unequal ones are cubic-approximated.
  `PathBuilderBounds` is the control-point/centre hull, not the tight curve —
  a gradient across a path is a couple of pixels wider than the shape. gpui.h
  declares the path and canvas paint calls a view needs, because an example
  includes nothing but gpui.h (`src/gpui/gpui.h`, paths section). A dashed
  stroke is flattened into lines and dash-walked, because the backends take no
  dash array of their own (`PathBuilderDash`, `PathBuilderDashArray`). The
  `StrokeStyle` type (cap, join, miter limit) lives in gpui.h and travels
  through the scene; all four backends set it — Direct2D through
  `ID2D1StrokeStyle`, cairo through `cairo_set_line_cap/join/miter_limit`, Core
  Graphics through `CGContextSetLineCap/Join/MiterLimit`, Canvas2D through the
  context's `lineCap`/`lineJoin`/`miterLimit`. The painting example leaves out
  the lyon rust logo it draws from
  `lyon_extra::rust_logo`, which is a lyon path and not a gpui one.

- **The opacity example substitutes assets and its underline style.**
  `opacity.cpp` has no `app-icon.png` or `black-cat-typing.gif` to load, so two
  compiled icons stand in; the wavy 2-DIP red text decoration becomes the
  port's plain `Underline()` (the decoration wave, width and colour are not
  element properties here); and the emoji row's hover fade is left out, as
  there is no per-element hover opacity on text. The opacity cascade and
  click animation are gpui's own (`examples/gpui/opacity.cpp`).

- **`window.resize` and `cx.hide()` are `WindowResize` and `AppHide`/`AppUnhide`.**
  Windows resizes by `AdjustWindowRectExForDpi` around the content box;
  macOS uses `setContentSize`, X11 `XResizeWindow`, wasm the canvas. Neither
  Win32 nor X11 has a hidden application, so hiding is the app's windows
  (`ShowWindow(SW_HIDE)` / `XUnmapWindow`); macOS uses `[NSApp hide:]`, wasm
  does nothing (`window.cpp` uses both).

- **`cx.displays()` is `AppDisplayCount` + `AppDisplayBoundsAt`.** Each
  platform answers in the screen units `WindowFrameBounds` and
  `WinOpts::bounds` take: Windows walks `EnumDisplayMonitors`, macOS reads
  `[NSScreen screens]` (turned top-left by `FromMac`), X11 reports its one
  screen, and wasm the canvas. Rust's `DisplayId` is not carried — a
  window's bounds name the display it goes on, which is what
  `window_positioning.cpp` uses. Screen units are whole numbers, so the
  example rounds its placements (`src/gpui/window_win.cpp`, `window_mac.cpp`,
  `window_linux.cpp`, `window_wasm.cpp`).

- **Gradient interpolation is sRGB.** gpui's `ColorSpace` picks sRGB or Oklab
  per gradient; the paint backends here interpolate in sRGB, which is the
  default Rust uses. Oklab needs a multi-stop gradient in each backend
  (D2D, cairo, Core Graphics, Canvas2D), so `gradient.cpp` draws the same
  matrix without the toggle.

## Not ported, on purpose

Per-crate exclusion lists live with the crate: `src/taffy/readme.md`,
`src/markdown/readme.md`, `src/markdown-mini/readme.md`,
`src/html5ever/readme.md`, `src/html5ever-mini/readme.md`, `src/wry/readme.md`
and `src/autocorrect/readme.md`. `.claude/skills/update-port/crates.md` lists
the dependencies we replace rather than port.
