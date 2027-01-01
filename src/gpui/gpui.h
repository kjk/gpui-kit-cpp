#ifndef GPUI_GPUI_GPUI_H_
#define GPUI_GPUI_GPUI_H_
/* C++ GPUI subset used by system_monitor. Frame-rebuilt element tree. */

#include "base.h"
#include "base/value_mapping.h"
#include "taffy/taffy_tree.h"

#if GPUI_OS_ANDROID
#include <jni.h>
#endif

// The base lives in `namespace base` so that `src/taffy` and `src/markdown` —
// ports of crates that have never heard of gpui — can be written against it
// and nothing else. gpui is the one module that treats it as its own
// vocabulary, so it takes the whole namespace in: `Str`, `Vec`, `Arena`,
// `fmt` and the rest are spelled unqualified below, and qualified lookup
// still finds them, so `gpui::Str` outside names what it always did.
namespace gpui {
using namespace base;
}

namespace base {
int StrToIntUnchecked(Str s);
}

// ─── color ────────────────────────────────────────────────────────────────

namespace gpui {

struct App;
struct Window;

using WindowShouldCloseFn = bool (*)(void* data, Window* win);
struct KeyChord;

// Which edge of a window or editor something hangs off.
enum class Side : uint8_t {
    Left,
    Right
};

// Editor gutter lanes from the text outward, on either side.
enum class GutterColumn : uint8_t {
    FoldIcons,
    LineNumbers,
    Icons,
    Decorations,
};

inline constexpr GutterColumn kDefaultGutterOrder[] = {
    GutterColumn::FoldIcons, GutterColumn::LineNumbers, GutterColumn::Icons,
    GutterColumn::Decorations};
inline constexpr int kGutterColumnCount =
    sizeof(kDefaultGutterOrder) / sizeof(kDefaultGutterOrder[0]);

enum class InputHitArea : uint8_t {
    Text,
    Gutter
};

// A point in the last painted input. Gutter margins have no column, and
// gutter hits on ghost lines or past the document have no buffer row.
struct InputHit {
    InputHitArea area = InputHitArea::Text;
    int row = -1;
    bool spacer = false;
    int offset = -1;
    GutterColumn column = GutterColumn::LineNumbers;
    bool hasColumn = false;
};

// gpui::ClipboardItem, flattened for the port's POD boundary. Every field is
// borrowed from the Arena passed to ClipboardGetItem: text is UTF-8, image is
// an encoded image stream accepted by ImageSource::FromImage, and external
// paths are UTF-8 separated by newlines. A platform fills every representation
// it can read from one clipboard snapshot. externalPathsCut: the files were
// cut, so a paste moves them (ClipboardSetPaths).
struct ClipboardItem {
    Str text = {};
    const uint8_t* imageBytes = nullptr;
    int imageBytesLen = 0;
    Str externalPaths = {};
    bool externalPathsCut = false;

    bool HasImage() const { return imageBytes && imageBytesLen > 0; }
    bool HasExternalPaths() const { return len(externalPaths) > 0; }
    bool IsEmpty() const {
        return len(text) <= 0 && !HasImage() && !HasExternalPaths();
    }
};

using InputPasteFn = bool (*)(void* data, const ClipboardItem& item, App* app,
                              Window* win);

struct Rgba {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;
};

inline Rgba Rgb(uint8_t r, uint8_t g, uint8_t b) {
    return Rgba{r, g, b, 255};
}
inline Rgba Rgba8(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return Rgba{r, g, b, a};
}
inline bool RgbaEq(Rgba a, Rgba b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}
// The grey a colour turns into when an image or icon is drawn grayscale:
// Rec. 709 luma in 8.8 fixed point.
inline uint8_t RgbLuma709(uint8_t r, uint8_t g, uint8_t b) {
    return (
        uint8_t)(((uint32_t)r * 54 + (uint32_t)g * 183 + (uint32_t)b * 19) >>
                 8);
}
inline Rgba RgbaHex(uint32_t hex) {
    // 0xRRGGBB or 0xAARRGGBB if top byte set
    if (hex > 0xFFFFFFu) {
        return Rgba{(uint8_t)((hex >> 16) & 0xff), (uint8_t)((hex >> 8) & 0xff),
                    (uint8_t)(hex & 0xff), (uint8_t)((hex >> 24) & 0xff)};
    }
    return Rgba{(uint8_t)((hex >> 16) & 0xff), (uint8_t)((hex >> 8) & 0xff),
                (uint8_t)(hex & 0xff), 255};
}
// The digits of a hex colour (no `#`; 3, 4, 6 or 8 of them) as an Rgba:
// base's ParseHexRgba, `gpui::Rgba::try_from(&str)`.
inline bool RgbaParseHexDigits(Str digits, Rgba* out) {
    uint32_t v = 0;
    if (!ParseHexRgba(digits, &v)) {
        return false;
    }
    *out = Rgba{(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8),
                (uint8_t)v};
    return true;
}
// The same with its leading "#": `gpui::Rgba::try_from(&str)`. A caller that
// takes fewer forms checks the length first.
inline bool RgbaParseHex(Str s, Rgba* out) {
    if (len(s) < 2 || s.s[0] != '#') {
        return false;
    }
    return RgbaParseHexDigits(Str(s.s + 1, len(s) - 1), out);
}
Rgba RgbaOpacity(Rgba c, float a01);
// A plain per-channel blend, weighted toward `a`. Not Colorize::mix — that is
// RgbaMixHsl below. This is the arithmetic `default_title_bar_background`
// writes out by hand on the two colours' channels.
Rgba RgbaMix(Rgba a, Rgba b, float t);

// gpui::Hsla — color.rs. Four floats 0..1, which is how GPUI carries a colour
// from the theme all the way to the GPU. This tree carries `Rgba` bytes
// instead, so an Hsla here is the *working* form: the shape a colour is put
// into for the operations Rust does in HSL — lightness, hue, `Colorize::mix`,
// the animation Lerp — and converted straight back out of.
//
// The cost of the difference is quantisation. Rust does a chain of these on
// floats and rounds once at the end; every step here goes back through eight
// bits a channel, so a long chain can drift a byte from what Rust computes.
// That is the same trade the rest of the palette makes (see ToByte in
// gpui.cpp), not a new one.
struct Hsla {
    float h = 0;
    float s = 0;
    float l = 0;
    float a = 0;
};

// gpui::hsla(): the four clamped into 0..1. Rust clamps here and nowhere
// else, so a hue computed past 1 is pinned rather than wrapped.
Hsla HslaNew(float h, float s, float l, float a);
// `impl From<Rgba> for Hsla`. A colour with no lightness left, or all of it,
// reports no saturation — Rust's `l == 0. || l == 1.` arm.
Hsla HslaFromRgba(Rgba c);
// `impl From<Hsla> for Rgba`. Nothing on the way in is clamped; the three
// channels are clamped on the way out, which is what lets a saturation or a
// lightness that ran past 1 land on a colour rather than on nonsense.
Rgba HslaToRgba(Hsla c);
// Colorize::to_hex and color_picker hex_string round each channel to the
// nearest byte after clamping.
Rgba HslaToRgbaRounded(Hsla c);
// The two together, for a caller that has four numbers and wants a colour:
// `hsla(h, s, l, a).to_rgb()`.
Rgba RgbaHsla(float h, float s, float l, float a01);
// Colorize::hue: the same color turned to a new hue, keeping its saturation,
// lightness and alpha.
Rgba RgbaWithHue(Rgba c, float h01);
// Colorize::mix: the two colours interpolated in HSL, weighted toward `b`,
// with the hue taking the shorter way round the circle — so red mixed with
// blue is magenta and not the grey the same mix in RGB gives.
Rgba RgbaMixHsl(Rgba a, Rgba b, float factor);

// ─── background ───────────────────────────────────────────────────────────
//
// gpui::Background. A fill is one colour or a two-stop linear gradient, and
// every place that paints a surface takes one — GPUI's `Style::background` is
// a `Fill`, and `.bg(..)` accepts anything that converts into one. A theme
// file spells the gradient the way CSS does:
//
//     "primary.background": "linear-gradient(180deg, #1E293B, #0F172A)"
//
// so the type has to survive from `theme/color.rs`'s parser all the way to
// the D2D / cairo / Core Graphics brush. `color` is the solid fill and, for a
// gradient, its representative colour — the first stop, which is what Rust's
// `try_parse_theme_color` keeps for the flat `ThemeColor` field beside the
// renderable token. Reading `bg.color` off a gradient is therefore never
// wrong, only flat.
struct ColorStop {
    Rgba color = {};
    // Where along the gradient line this stop sits, 0..1.
    float percentage = 0;
};

struct Background {
    Rgba color = {};
    ColorStop from = {};
    ColorStop to = {};
    // CSS degrees: 0 points at the top of the box and turns clockwise, so 90
    // is `to right` and 180 — the default, and what a two-argument
    // `linear-gradient` means — is `to bottom`.
    float angle = 180.f;
    bool gradient = false;

    Background() = default;
    // Implicit, so the several hundred `->Bg(theme.foo)` calls that mean one
    // colour go on saying so. Rust gets the same from `impl From<Hsla> for
    // Background`.
    Background(Rgba c) : color(c) {}
};

// gpui::BoxShadow. The source style owns a Vec of these; a frame element
// borrows an arena copy through Style::shadows below. Keeping the primitive
// in gpui (rather than in Base's theme-token facade) lets ordinary elements
// paint the same multi-layer shadows the Rust Styled API carries.
struct BoxShadow {
    float x = 0;
    float y = 0;
    float blur = 0;
    float spread = 0;
    Rgba color = {};
    bool inset = false;
};

// gpui::linear_gradient(angle, from, to).
Background BackgroundLinear(float angle, ColorStop from, ColorStop to);
inline ColorStop ColorStopAt(Rgba c, float pct) {
    return ColorStop{c, pct};
}
// Background::opacity: every stop scaled by the same factor, which is what
// fading a whole element does to its fill.
Background BackgroundOpacity(Background b, float factor);
// Each stop's alpha capped independently at `max` — theme/color.rs's
// `try_parse_background_clamped`. Unlike scaling, a bright `to` stop cannot
// push the rendered highlight past the cap.
Background BackgroundClampAlpha(Background b, float max);
inline bool BackgroundIsSolid(const Background& b) {
    return !b.gradient;
}

// The text-field engine, in the input section below. El and HitRect name one
// before it is defined, the way they name SliderState.
struct InputState;
struct InputContextMenuJob;
// Boundary displacement for a scrolling field. base/scroll_bounce.h defines it.
struct ScrollOverscroll;
// An editor's range decoration store, which base/input_editor.cpp defines.
struct RangeDecorationsState;
struct DecorationCollectionsState;
// Gutter and overview-ruler stores (base/input_editor.cpp). Empty ranges are
// line boundaries and are kept.
struct GutterDecorationsState;
struct EditorSpacers;
struct OverviewRulerDecorationsState;
struct InputInlayHints;
// An editor's retained syntax context provider (base/input_editor.cpp).
struct InputSyntaxCache;

constexpr float kAuto = -1.f;
constexpr float kFill = -2.f;
constexpr float kPi = 3.14159265358979f;

// ─── Colorize (crates/ui/src/theme/color.rs) ─────────────────────────────
//
// The colour maths every theme fallback is written in. They are here rather
// than beside the registry because the palettes in code derive their own
// tokens with them.

// gpui::transparent_black(), which every `mix_oklab` toward nothing takes.
Rgba RgbaTransparent();
// Hsla::blend: `over` composited onto `base` by its own alpha. The result
// keeps the base's alpha, which is why `background.blend(x)` is opaque
// however faint `x` is.
Rgba RgbaBlend(Rgba base, Rgba over);
// Colorize::lighten / ::darken, which scale the HSL lightness rather than
// mixing toward white or black.
Rgba RgbaLighten(Rgba c, float amount);
Rgba RgbaDarken(Rgba c, float amount);
// Colorize::invert: each RGB channel subtracted from 1, so red becomes cyan.
// The alpha is kept.
Rgba RgbaInvert(Rgba c);
// Colorize::to_hex: format the stored channels as `#RRGGBB`, or
// `#RRGGBBAA` when alpha is below 255. Use HslaToRgbaRounded when
// starting with float channels.
Str RgbaToHex(Arena* a, Rgba c, bool upper = true);

// Colorize::mix_oklab, which is CSS `color-mix(in oklab, a factor%, b)`: the
// alpha is interpolated first and the Oklab channels are premultiplied by it,
// so mixing toward transparent fades without dragging the hue to black.
Rgba RgbaMixOklab(Rgba a, Rgba b, float factor);
// Cylindrical Oklab: lightness 0..1, chroma in Oklab units, hue in degrees.
Rgba RgbaOklch(float lightness, float chroma, float hueDegrees);

// The semantic token layer is `base/theme_tokens.h`, and the word and
// line boundaries `base/text_boundary.h`: both are gpui-base modules that
// read a `Theme` or a `Str` and are used from `src/base` and up.

// ─── geometry ───────────────────────────────────────────────────────────
//
// crates/gpui/src/geometry.rs. Rust spells these `Point<T>`, `Size<T>`,
// `Bounds<T>` and `Edges<T>`, where `T` is not an element type but a *unit* —
// `Pixels`, `ScaledPixels`, `DevicePixels`, `Rems`, `Length` — so the compiler
// refuses to add device pixels to logical ones. Everything above Paint.h here
// is DIPs and always has been, which leaves that generic with one instantiation
// (`Point<Pixels>` is 170 of the 185 `Point<T>` in gpui-kit), so these
// are plain float structs and the arithmetic is written out once. The units
// that are not DIPs get their own named struct instead of a parameter:
// `WinSize` carries both the DIP and the device-pixel size of a window, and the
// backends scale on the way to Direct2D / cairo / Core Graphics.
//
// They are values: aggregates, no constructors, copied by the byte. Code that
// reads or writes one component at a time — the layout pass over `El`, a mouse
// event's position — keeps its flat fields; these are for what is produced,
// returned or passed as a unit.

// gpui::Axis, from the same file. `Along` is the field it picks out.
enum class Axis : uint8_t {
    Horizontal,
    Vertical
};

enum class ScrollWheelAxis : uint8_t {
    Any,
    Horizontal,
    Vertical
};

// The three float shapes are `base::PointF` / `SizeF` / `RectF`, shared with
// the taffy port — one definition, no conversion at the seam. gpui keeps its
// own names for them: `Size` and `Edges` read better in a widget than `SizeF`
// and `RectF` do, and `Edges<Pixels>` is what Rust calls the second one.
//
// `Size` keeps the `.w` / `.h` it always had. `Edges` does not keep its field
// *order*: the shared one is left, right, top, bottom, where Rust's
// Edges<Pixels> is top, right, bottom, left, so a braced `Edges{...}` means
// something different than it used to. `Edges::New(l, r, t, b)` says which.
using Point = base::PointF;
using Size = base::SizeF;
using Edges = base::RectF;

// Bounds<Pixels>. Rust composes it from an origin and a size; here the four
// floats are the struct, so there is no `.origin` or `.size` to reach for.
struct Bounds {
    float x = 0, y = 0, w = 0, h = 0;

    float Right() const { return x + w; }
    float Bottom() const { return y + h; }
    float CenterX() const { return x + w * 0.5f; }
    float CenterY() const { return y + h * 0.5f; }
    // Bounds::contains: the top and left edges are inside, the bottom and
    // right ones are not, so abutting boxes never both claim a point.
    bool Contains(Point p) const {
        return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h;
    }
    // Bounds::inset, which is Bounds::dilate with the amount negated, so a
    // positive amount shrinks the box.
    Bounds Inset(float d) const { return {x + d, y + d, w - d - d, h - d - d}; }
    // Bounds::extend, negated the same way: the content box inside padding.
    Bounds Inset(Edges e) const {
        return {x + e.left, y + e.top, w - e.HorizontalAxisSum(),
                h - e.VerticalAxisSum()};
    }
};

// Bounds::new(origin, size), for the callers that hold the two apart.
inline Bounds BoundsAt(Point origin, Size size) {
    return {origin.x, origin.y, size.w, size.h};
}

// Where a CSS `linear-gradient` puts its two ends inside a box. The gradient
// line runs through the centre at `angle`, and is long enough that the two
// corners it points between land exactly on 0% and 100% — which is what makes
// a 45-degree gradient reach the corners rather than stopping short of them.
// The points come back at the stops' own percentages, so the caller hands the
// backend two colours and two positions and nothing else: all three clamp
// beyond their ends (D2D's default extend, cairo's PAD, Core Graphics' draws-
// before/after), so a stop at 25% still paints the quarter behind it.
void BackgroundLine(const Background& b, Bounds box, Point* p0, Point* p1);

// ─── entities ─────────────────────────────────────────────────────────────
//
// GPUI keeps view state in `App` and hands out `Entity<T>` handles; a view
// implements `Render` and mutates itself through `Context<T>`. The same shape
// here, minus the refcounting: `App` owns the state, `Entity<T>` is a POD
// generational handle, and `Ctx` is the one context type (GPUI splits it into
// `&mut App` / `&mut Window` / `&mut Context<T>` only to satisfy the borrow
// checker).

struct Window;
struct Ctx;
struct El;
struct SliderState;
// The shaped run a text element measured to; Paint.h owns the type.
struct TextLayout;

struct EntityId {
    int32_t index = -1;
    uint32_t gen = 0; // 0 == null handle

    bool IsValid() const { return index >= 0 && gen != 0; }
};

inline bool operator==(EntityId a, EntityId b) {
    return a.index == b.index && a.gen == b.gen;
}
inline bool operator!=(EntityId a, EntityId b) {
    return !(a == b);
}

using RenderFn = El* (*)(void* self, Ctx* cx);
using DropFn = void (*)(void* self);

struct EntitySlot {
    void* ptr = nullptr;
    uint32_t gen = 0;
    RenderFn render = nullptr;
    DropFn drop = nullptr;
};

// Where one transition has got to, kept per window and per id. Separate from
// KeyedSlot because the lifetime is GPUI's element state rather than Rust's
// keyed state: a slot nothing asked for while the frame was built is dropped,
// so a dialog that closes and opens again animates its way in a second time.
struct MotionSlotRec {
    uint32_t key = 0;
    // The frame that last asked for it. `frameSeq` at the time, so the sweep
    // is a comparison rather than a flag to clear.
    uint64_t frame = 0;
    void* ptr = nullptr;
};

// window.use_keyed_state: per-window state owned by a RenderOnce element that
// has nowhere else to keep it.
struct KeyedSlot {
    uint32_t key = 0;
    void* ptr = nullptr;
    DropFn drop = nullptr;
    // Set when the slot was taken through KeyedEntity: the app owns the
    // memory then, and the window only remembers which entity the key means.
    EntityId entity = {};
    // WindowFrameKeyedState: the last frame that asked for the slot, which
    // WindowKeyedSweep drops the slot after the first frame that does not.
    uint64_t frame = 0;
    bool frameScoped = false;
};

// ─── mouse input ──────────────────────────────────────────────────────────
// crates/gpui/src/interactive.rs, field for field, minus the four things a
// C++ struct cannot say the same way:
//   * `MouseButton::Navigate(NavigationDirection)` carries its direction; a
//     C++ enumerator cannot, so the two directions are their own constants.
//   * `Option<MouseButton>` on a move is a `pressed` flag plus the button.
//   * `ScrollDelta::Pixels | Lines` is a delta plus `precise`. Rust defers the
//     multiply to `pixel_delta(line_height)`; the three windows here turn a
//     notch into DIPs at the seam, so nothing downstream needs a line height.
//   * `Point<Pixels>` is `x` and `y`. There is a `Point` above, but an
//     event's position is read a component at a time, and flattening it
//     spares every handler a `.position`.
// What is missing outright: pressure, which none of these three windows
// report. Pinch comes from macOS and Windows (PinchEvent
// below); the other touch gestures only from Windows (GestureEvent).

enum class MouseButton : uint8_t {
    Left,
    Right,
    Middle,
    NavigateBack,
    NavigateForward
};

// GPUI's Modifiers. `platform` is the Windows key, X11's Super and macOS's
// Command; `function` is Fn, which only macOS reports.
struct Modifiers {
    bool control = false;
    bool alt = false;
    bool shift = false;
    bool platform = false;
    bool function = false;

    bool Modified() const {
        return control || alt || shift || platform || function;
    }
    // The semantically secondary modifier: Command on macOS, Control on the
    // other targets — Modifiers::secondary().
    bool Secondary() const {
        return PlatSecondaryIsCommand() ? platform : control;
    }
    int Count() const {
        return (int)control + (int)alt + (int)shift + (int)platform +
               (int)function;
    }
};

// The phase of a scroll gesture. A wheel notch is one Moved; a trackpad on
// macOS runs Started -> Moved -> Ended.
enum class TouchPhase : uint8_t {
    Started,
    Moved,
    Ended,
    Cancelled
};

// What WindowTouchBegin/Move/End classified the finger as. Pending until
// the long-press timer fires or the finger travels past the slop. A press
// that starts on a selection handle is HandleDrag from the first sample.
enum class TouchHostKind : uint8_t {
    None,
    Pending,
    LongPress,
    Scroll,
    BarDrag,
    HandleDrag,
    // A pan that started on a slider's track, which claims it as a
    // TouchDrag rather than letting it scroll the page (slider.rs).
    SliderDrag
};

// gpui::OngoingScroll. Precise scrolling is a gesture rather than a series of
// unrelated wheel notches, so the axis chosen by its first delta stays chosen
// while a trackpad wobbles. A strong turn (twice as much motion on the other
// axis) releases the lock, matching GPUI's filter used by
// gpui-base::OngoingScrollExt.
struct OngoingScroll {
    Axis axis = Axis::Horizontal;
    bool active = false;

    void Filter(Point* delta, TouchPhase phase);
};

// DispatchPhase, from GPUI's `Window::dispatch_event`. A mouse event is
// offered to the chain of elements under the pointer twice: outside-in in the
// Capture phase, where an ancestor can pre-empt what is inside it, and then
// inside-out in the Bubble phase, which is where a handler that only cares
// about its own element sits. `WindowStopPropagation` is `cx.stop_propagation`
// — the rest of the chain does not hear it.
enum class DispatchPhase : uint8_t {
    Capture,
    Bubble
};

// What a press and a release both carry: the button, where it was, the box
// of the element that heard it, the modifiers, the run of clicks it is in
// and the pass of the chain.
struct MouseButtonEvent {
    MouseButton button = MouseButton::Left;
    float x = 0;
    float y = 0;
    // The box of the element the press landed on (or that heard the
    // release), when it has an identity — the same thing ClickEvent::el
    // carries, and what a handler needs to place something where the press
    // was inside it. A Rust hitbox has the bounds too; the event does not,
    // because the closure already has them. The chain fills it in as the
    // event walks.
    Bounds el = {};
    Modifiers modifiers = {};
    // How many presses this one is in an unbroken run: 1, 2, 3… What Rust's
    // on_double_click tests — `on_click(|ev, ..| ev.click_count() == 2)`.
    int clickCount = 1;
    // Which pass of the chain this is. A handler registered for one phase only
    // ever sees that phase; the field is there for one that took both.
    DispatchPhase phase = DispatchPhase::Bubble;

    // MouseDownEvent::is_focusing.
    bool IsFocusing() const { return button == MouseButton::Left; }
};

struct MouseDownEvent : MouseButtonEvent {
    // The press that also activated the window. Windows knows from
    // WM_MOUSEACTIVATE; X11 has no such notion and a Cocoa view does not
    // accept the first mouse, so it is false on those two.
    bool firstMouse = false;
    // A native child already received this press before forwarding it.
    bool fromNativeSurface = false;
};

struct MouseUpEvent : MouseButtonEvent {
    bool canceled = false;
};

struct MouseMoveEvent {
    float x = 0;
    float y = 0;
    // Filled for an element-level on_mouse_move listener. Window-level moves
    // leave it empty, as GPUI's window subscription does.
    Bounds el = {};
    // Rust's Option<MouseButton>: `pressed` is the Some, `pressedButton` its
    // value. With no button down, pressedButton means nothing.
    bool pressed = false;
    MouseButton pressedButton = MouseButton::Left;
    Modifiers modifiers = {};

    // MouseMoveEvent::dragging.
    bool Dragging() const {
        return pressed && pressedButton == MouseButton::Left;
    }
};

// What a drag carries. Rust's `on_drag(payload, ..)` takes a value of any
// type and `DragMoveEvent<T>` only reaches the handlers that named that type;
// there is no type to match on here, so the payload says what kind of thing
// is being dragged by name and which one of that kind by index.
struct DragPayload {
    Str kind = {};
    int ix = 0;
    void* data = nullptr;

    bool IsValid() const { return kind.s != nullptr; }
};

// The typed data carried by a drag with kDraggedPathsKind. The window
// copies it into storage that survives successive frames of the drag.
inline constexpr Str kDraggedPathsKind = StrL("DraggedPaths");
struct DraggedPaths {
    const Str* paths = nullptr;
    int count = 0;
};

// DragMoveEvent<T>: what is being dragged, and the move that carried it.
struct DragMoveEvent {
    DragPayload drag = {};
    MouseMoveEvent event = {};
    // The dragged element's box, which is `bounds` on the entity the drag
    // names in Rust. It is the box the last frame laid out, so a handler that
    // moves the element reads its own answer back on the next move.
    Bounds el = {};
};

// on_drop::<T>: a drag that let go over this element. Rust matches the drop
// handler by the payload's type; here the element says which `kind` it takes,
// and a drag carrying anything else passes over it as if it were not there.
//
// An OS file drop is that drag with kind "ExternalPaths" — gpui's
// ExternalPaths. Take it with OnDrop(StrL("ExternalPaths"), ...).
struct DropEvent {
    DragPayload drag = {};
    // Where the button came up, in window coordinates.
    float x = 0;
    float y = 0;
    // The box of the element that took the drop, so a handler can work out
    // where inside itself the drop landed.
    Bounds el = {};
    // Set for an OS file drop. Newline-separated UTF-8 paths, borrowed for
    // this call. A desktop drop is a filesystem path; a page drop is the
    // file's name, which is all the browser will say.
    Str externalPaths = {};
    // Set for an "ExternalText" drop (no Rust twin): text or a link dragged
    // in from another application, a browser's image for one. UTF-8,
    // borrowed for this call; either may be empty.
    Str externalText = {};
    Str externalUrl = {};
};

// GPUI's PinchEvent: a pinch-to-zoom gesture, typically on a trackpad, with
// (x, y) its center. `delta` is this event's zoom change: positive zooms in,
// 0.1 is 10% bigger. Precision touchpads on Windows report a change relative
// to the previous scale. macOS and Windows touch screens report additive
// deltas from the initial scale. `propagate` is
// cx.propagate(), as for ScrollWheelEvent: an `El::OnPinch` handler that
// clears it keeps the gesture from the elements behind.
struct PinchEvent {
    float x = 0;
    float y = 0;
    float delta = 0;
    Modifiers modifiers = {};
    TouchPhase phase = TouchPhase::Moved;
    bool propagate = true;
};

// A touch-screen gesture with no Rust twin; only the Windows window reports
// them (WM_GESTURE). Pan is one or two fingers dragging; Rotate is two fingers
// turning; TwoFingerTap is both fingers tapping at once (one Ended event);
// PressAndTap is a second finger tapping beside one held down.
enum class GestureKind : uint8_t {
    Pan,
    Rotate,
    TwoFingerTap,
    PressAndTap
};

// A gesture goes to the element chain where its touch began, innermost first,
// until a handler clears `propagate`. A Pan nobody takes scrolls, as a
// precise ScrollWheelEvent. Windows asks for every gesture (rotation, a
// one-finger pan sideways) only for a touch that lands on an element with
// El::OnGesture; elsewhere a one-finger drag stays a mouse drag.
struct GestureEvent {
    GestureKind kind = GestureKind::Pan;
    TouchPhase phase = TouchPhase::Moved;
    // Where the gesture is now: the finger, or the center of two.
    float x = 0;
    float y = 0;
    // Pan: how far the finger moved since the last event, in dips.
    float dx = 0;
    float dy = 0;
    // Rotate: radians turned since it started, counterclockwise positive.
    float angle = 0;
    // Pan: the finger has lifted and this is the system's inertia.
    bool inertia = false;
    Modifiers modifiers = {};
    bool propagate = true;
};

// A raw touch-screen finger or pen contact, which Windows reports as
// WM_POINTER* and X11 from XInput2. Started goes to the element chain under
// it, innermost first; the handler that clears `propagate` keeps that
// contact's Moved and its Ended or Cancelled wherever it goes. The same
// finger still makes the gestures and mouse messages it always did; a kept
// pen contact makes no mouse messages, so its handler is the pen's only
// reader. No Rust twin; other platforms report none.
struct TouchEvent {
    TouchPhase phase = TouchPhase::Started;
    // Tells simultaneous contacts apart; reused once a contact lifts.
    uint32_t pointerId = 0;
    // Window dips.
    float x = 0;
    float y = 0;
    bool pen = false;
    // A pen's eraser end, or the pen held upside down.
    bool eraser = false;
    // The first contact of a touch; a second finger is not primary.
    bool primary = true;
    Modifiers modifiers = {};
    bool propagate = true;
};

// FileDropEvent from the platform: files dragged onto the window. Entered
// carries the paths; Pending is the pointer moving; Submit is the drop;
// Exited is the drag leaving without a drop. The window turns it into an
// ExternalPaths drag, which is what gpui's dispatch_event does.
//
// Not in Rust: a drag carrying no files but text or a URL is an
// "ExternalText" drag, taken with OnDrop(StrL("ExternalText"), ...). Unlike
// ExternalPaths, the OS shows it refused unless an element under the pointer
// takes that kind. Windows and macOS report it.
enum class FileDropPhase : uint8_t {
    Entered,
    Pending,
    Submit,
    Exited
};

struct FileDropEvent {
    FileDropPhase phase = FileDropPhase::Pending;
    float x = 0;
    float y = 0;
    // Newline-separated UTF-8 paths. Only Entered reads them. Borrowed for
    // the dispatch; the window copies them.
    Str paths = {};
    // An ExternalText drag's payload, read like `paths`.
    Str text = {};
    Str url = {};
};

// The pointer left the window. GPUI's MouseExitEvent is a MouseMoveEvent in
// all but name — it derefs to one — so it carries the same three things.
struct MouseExitEvent {
    float x = 0;
    float y = 0;
    bool pressed = false;
    MouseButton pressedButton = MouseButton::Left;
    Modifiers modifiers = {};
};

struct ScrollWheelEvent {
    float x = 0;
    float y = 0;
    // DIPs, already scaled: one wheel notch is 48. Positive scrolls the view
    // up and left, which is the sign WM_MOUSEWHEEL reports.
    float deltaX = 0;
    float deltaY = 0;
    // ScrollDelta::Pixels rather than ::Lines — a trackpad or another device
    // that measures the gesture itself, not a wheel with detents.
    bool precise = false;
    // ScrollDelta::Pages: the wheel is set to scroll one screen at a time.
    // The count is here, and deltaX / deltaY then hold the same steps at line
    // height, as pixel_delta answers. Whatever scrolls moves by WheelPixels.
    bool pages = false;
    float pagesX = 0;
    float pagesY = 0;
    Modifiers modifiers = {};
    TouchPhase phase = TouchPhase::Moved;
    // cx.propagate(): an `El::OnScrollWheel` handler that leaves this true
    // lets the gesture carry on to the scrolled box underneath. Unused by the
    // window-level `WindowOnScrollWheel`, which is the last thing to see it.
    bool propagate = true;
    // The bouncing area chosen during this packet's capture pass.
    EntityId bounceOwner = {};
    bool bounceHeld = false;
};

// base/src/event.rs wheel_pixels: how far the event moves a scroller whose
// viewport is this large. Only a page step reads the viewport.
inline Point WheelPixels(const ScrollWheelEvent& event, float viewportW,
                         float viewportH) {
    if (event.pages) {
        return {event.pagesX * viewportW, event.pagesY * viewportH};
    }
    return {event.deltaX, event.deltaY};
}

struct TouchDragEvent {
    TouchPhase phase = TouchPhase::Moved;
    Point startPosition = {};
    Point position = {};
};

struct LongPressEvent {
    TouchPhase phase = TouchPhase::Moved;
    Point startPosition = {};
    Point position = {};
    // The box of the element that heard it, filled as the event is offered
    // down the hit chain. A menu opened from the press is placed inside it.
    Bounds el = {};
};

// GPUI's PlatformInput: what a platform window hands to the window layer.
// Rust's enum carries its payload; here a kind and a union of the same structs
// do. Keys still arrive through WindowKeyDown and WindowChar, whose KeyEvent
// is a merged key-and-character event rather than GPUI's Keystroke.
enum class PlatformInputKind : uint8_t {
    MouseDown,
    MouseUp,
    MouseMove,
    MouseExited,
    ScrollWheel,
    TouchDrag,
    LongPress,
    FileDrop,
    Pinch,
    Gesture,
    Touch
};

struct PlatformInput {
    PlatformInputKind kind = PlatformInputKind::MouseMove;
    union {
        MouseDownEvent mouseDown = {};
        MouseUpEvent mouseUp;
        MouseMoveEvent mouseMove;
        MouseExitEvent mouseExited;
        ScrollWheelEvent scrollWheel;
        TouchDragEvent touchDrag;
        LongPressEvent longPress;
        FileDropEvent fileDrop;
        PinchEvent pinch;
        GestureEvent gesture;
        TouchEvent touch;
    };
};

// GPUI's ClickEvent is the down and up pair (ClickEvent::Mouse) or the Enter
// or Space that activated a focused element (ClickEvent::Keyboard). This one
// is flat: it fires from the release, like Rust's, and carries the position
// the release landed at with the count and the modifiers the press had. It
// also carries what our hit rect knows and a Rust hitbox does not have to —
// which element this was, and where it is.
struct ClickEvent {
    float x = 0;
    float y = 0;
    MouseButton button = MouseButton::Left;
    // The element's click id, when it has one. Lets one handler serve a list.
    int id = 0;
    // The box that was hit, so a handler can place the click inside it — what
    // a slider needs to turn a press on its track into a value. This is also
    // KeyboardClickEvent::bounds, the only position a keyboard click has.
    Bounds el = {};
    int clickCount = 1;
    Modifiers modifiers = {};
    // ClickEvent::Keyboard: Space or Enter on the focused element, with no
    // pointer anywhere near it. ClickEvent::is_keyboard.
    bool keyboard = false;
    // KeyboardClickEvent::button: which of the two activated it, KeyReturn or
    // KeySpace. 0 when the pointer made this click.
    int keyboardKey = 0;
};

// Portable key codes. Where Win32 has a VK_* value, that is the value here, so
// the Windows window passes wParam straight through and the other windows map
// their native keys onto it. F25..F35 and the XF86-only commands start at 256:
// Windows has no virtual-key values for them, but Rust GPUI names them on the
// platforms that do.
enum : int {
    KeyBack = 8,
    KeyTab = 9,
    KeyReturn = 13,
    KeyShift = 16,
    KeyControl = 17,
    KeyAlt = 18,
    // Compatibility for the old direct VK_MENU spelling. The context-menu
    // key is KeyApps and is written "menu" in a binding.
    KeyMenu = KeyAlt,
    KeyEscape = 27,
    KeySpace = 32,
    KeyPageUp = 33,
    KeyPageDown = 34,
    KeyEnd = 35,
    KeyHome = 36,
    KeyLeft = 37,
    KeyUp = 38,
    KeyRight = 39,
    KeyDown = 40,
    KeyInsert = 45,
    KeyDelete = 46,
    // Letters and digits are their ASCII uppercase / digit codes.
    KeyA = 65,
    KeyC = 67,
    KeyE = 69,
    KeyF = 70,
    KeyH = 72,
    KeyV = 86,
    KeyX = 88,
    KeyY = 89,
    KeyZ = 90,
    KeyApps = 93,
    KeyNumpad0 = 96,
    KeyNumpad9 = 105,
    KeyF1 = 112,
    KeyF24 = 135,
    KeyBrowserBack = 166,
    KeyBrowserForward = 167,
    // Win32's volume and media keys. Rust's gpui names none of them; this
    // tree does, so an app can bind one (port-status.md).
    KeyVolumeMute = 173,
    KeyVolumeDown = 174,
    KeyVolumeUp = 175,
    KeyMediaNextTrack = 176,
    KeyMediaPrevTrack = 177,
    KeyMediaStop = 178,
    KeyMediaPlayPause = 179,
    // Win32's OEM punctuation keys. X11 and Cocoa map both the unshifted and
    // shifted character on each physical key onto the same code.
    KeySemicolon = 186,
    KeyEqual = 187,
    KeyComma = 188,
    KeyMinus = 189,
    KeyPeriod = 190,
    KeySlash = 191,
    KeyBacktick = 192,
    KeyLeftBracket = 219,
    KeyBackslash = 220,
    KeyRightBracket = 221,
    KeyQuote = 222,
    // Portable-only codes, outside the uint8_t Win32 VK range.
    KeyF25 = 256,
    KeyF35 = 266,
    KeyCut = 267,
    KeyCopy = 268,
    KeyPaste = 269,
    KeyNew = 270,
    KeyOpen = 271,
    KeySave = 272,
    KeyKpAdd = 273,
    KeyKpSubtract = 274,
    KeyKpMultiply = 275,
    KeyKpDivide = 276,
    KeyKpDecimal = 277,
    KeyKpSeparator = 278,
    KeyKpEqual = 279,
    KeyKpBegin = 280
};

struct KeyEvent {
    int vk = 0;      // a Key* code, 0 for a typed character
    uint32_t ch = 0; // typed codepoint, 0 for key down/up
    bool down = false;
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    // Command on macOS, the Windows/Super key elsewhere.
    bool platform = false;
    // Fn. Only macOS reports it as a modifier of an ordinary key.
    bool function = false;
    // KeyDownEvent::is_held: the OS repeating a key that is still down.
    bool held = false;
    // KeyDownEvent::prefer_character_input: the modifiers are part of the
    // character this key types (AltGr, a dead key) rather than a chord.
    bool preferCharacterInput = false;
    // Keystroke::is_ime_in_progress: an input method is composing and has
    // this key, which types nothing by itself.
    bool imeInProgress = false;
    // cx.propagate(): an `El::OnKeyDown` handler that leaves this true passes
    // the keystroke on outwards, the way an action handler does. A
    // window-level `WindowOnKey` is last; clearing this there tells Windows
    // not to perform default handling for a WM_SYSKEYDOWN Alt chord.
    bool propagate = true;
    // Set with `propagate` cleared on a key down: the keymap does not see the
    // key, but the character it types still reaches the focused element's
    // OnKeyDown. A popup menu's type-to-filter takes letters this way.
    bool keepChar = false;
};

// The pointer shape the window asks the OS for: GPUI's CursorStyle. The
// first six were what the element tree could tell apart before the shell's
// cursor_* styles; the rest follow gpui's own list, and a platform with no
// shape of its own for one shows the arrow, the way gpui's Windows backend
// does.
enum class CursorKind : uint8_t {
    Arrow,
    IBeam,
    // cursor_pointer: the hand, which says a thing is there to be clicked.
    // GPUI's own default for a div is the arrow, so this is opt-in; Rust asks
    // for it on links and on the button variants that look like one.
    Pointer,
    // cursor_col_resize, which a table's column edge asks for.
    ColResize,
    // cursor_row_resize: the handle between two panels stacked one over the
    // other.
    RowResize,
    // cursor_crosshair: a canvas that is drawn on rather than clicked.
    Crosshair,
    ClosedHand,            // cursor_move, cursor_grabbing
    OpenHand,              // cursor_grab
    ResizeLeft,            // cursor_w_resize
    ResizeRight,           // cursor_e_resize
    ResizeLeftRight,       // cursor_ew_resize
    ResizeUp,              // cursor_n_resize
    ResizeDown,            // cursor_s_resize
    ResizeUpDown,          // cursor_ns_resize
    ResizeUpLeftDownRight, // cursor_nwse_resize
    ResizeUpRightDownLeft, // cursor_nesw_resize
    IBeamVertical,         // cursor_vertical_text
    NotAllowed,            // cursor_not_allowed, cursor_no_drop
    DragLink,              // cursor_alias
    DragCopy,              // cursor_copy
    ContextMenu,           // cursor_context_menu
    Count
};

// Not in Rust: a pointer shape made from pixels, for one CursorKind has no
// name for (El::CustomCursor). `rgba` is w*h premultiplied RGBA, top row
// first, in device pixels; (hotX, hotY) is the hot spot in those pixels. The
// pixels are copied. The caller owns the image: CursorImageFree it before
// AppFree, and name it in no element after; a window showing it goes back to
// its CursorKind. Windows, macOS, X11 with libXcursor and the browser draw
// it; elsewhere the element's CursorKind shows.
struct CursorImage;
CursorImage* CursorImageNew(App* app, const uint8_t* rgba, int w, int h,
                            int hotX, int hotY);
void CursorImageFree(CursorImage* img);

// Fired by a window timer; GPUI does this with cx.spawn + Timer::after.
struct TickEvent {
    int ms = 0;
};

// What GPUI's `on_hover` hands its closure: a `&bool` saying whether the
// pointer just entered the element or just left it. It fires on the change,
// not on every move inside.
struct HoverEvent {
    bool hovered = false;
};

// ModifiersChangedEvent: what `div().on_modifiers_changed(..)` hears when a
// modifier key goes down or up, with the modifiers now held.
struct ModifiersChangedEvent {
    Modifiers modifiers = {};
};

// cx.observe_keystrokes: a keystroke after the keymap and the focus path
// have had it. `action` is the binding that ran, or 0. A lone Alt release
// arrives as KeyAlt with no modifiers. Clearing `propagate` is
// cx.stop_propagation.
struct KeystrokeEvent {
    int key = 0;
    Modifiers modifiers = {};
    uint32_t action = 0;
    bool inPopupMenu = false;
    bool propagate = true;
};

// TextView::max_lines reports whether its natural content ran past the capped
// box after layout. Kept in gpui because the line clamp itself is an element
// seam: ui/text supplies the state listener, while the runtime owns the final
// boxes and content mask.
struct LineClampEvent {
    bool clamped = false;
};

// cx.listener(...): a handler plus the entity it runs against. Dispatch looks
// the entity up and drops the event if the handle went stale.
//
// `arg` is what the Rust closure would have captured — the tab index in
// `cx.listener(move |this, _, _, cx| this.tab = ix)`. Without it a view has to
// hand out element ids and decode them again in one big switch.
using ListenerFn = void (*)(void* self, Ctx* cx, const void* ev);
using ListenerArgFn = void (*)(void* self, Ctx* cx, const void* ev,
                               int64_t arg);

struct Listener {
    // User-space code addresses and wasm table indexes leave the top two bits
    // free. Keeping the argument-shape flags there preserves unaligned MSVC
    // incremental-link thunks without shifting the callback on either path.
    static constexpr int kPointerBits = sizeof(uintptr_t) * 8;
    static constexpr uintptr_t kHasArg = uintptr_t(1) << (kPointerBits - 1);
    static constexpr uintptr_t kArgBound = uintptr_t(1) << (kPointerBits - 2);
    static constexpr uintptr_t kFlags = kHasArg | kArgBound;

    uintptr_t fn = 0;
    EntityId view = {};
    // 64 bits on every target, wasm32 included, so a usize a component hands
    // its listener -- a page, a count -- arrives whole.
    int64_t arg = 0;

    template <typename F>
    void SetFn(F value) {
        fn = (uintptr_t)value | (fn & kFlags);
    }

    uintptr_t Fn() const { return fn & ~kFlags; }

    bool HasArg() const { return (fn & kHasArg) != 0; }
    bool ArgBound() const { return (fn & kArgBound) != 0; }
    void SetHasArg() { fn |= kHasArg; }
    void SetArgBound() { fn |= kHasArg | kArgBound; }
    bool IsValid() const { return Fn() != 0; }
};

static_assert(sizeof(Listener) <= 24,
              "keep Listener flags packed into the function word");

// When a timer next fires. A one-shot, or an interval shorter than
// kTimerGridMinMs, fires `ms` from now. A longer interval fires on a grid of
// its own length — the first multiple of `ms` more than half an interval
// away — so intervals that divide each other (100, 200, 500 ms) come due in
// the same wakeup instead of drifting apart by the time each one's handler
// took, and a window polling with a dozen such timers wakes once per period
// rather than once per timer. Below the floor a grid would, on a 15.6 ms OS
// timer, come due on nearly every tick.
constexpr int kTimerGridMinMs = 50;
double TimerNextDue(double now, int ms, bool repeat);

// One armed timer. GPUI has no timer list: it spawns a task per timer and the
// Task handle cancels on drop. Here the window keeps them, and dispatch drops
// one whose view went stale — which is the same lifetime, spelled differently.
struct TimerSub {
    int id = 0; // what WindowCancelTimer takes
    int ms = 0;
    double dueAt = 0; // TimeNow() deadline
    bool repeat = false;
    Listener l;
};

// ─── style / element ──────────────────────────────────────────────────────

enum class ElKind : uint8_t {
    Div,
    Text,
    // gpui's canvas(..): painted by the callback it was made with (CanvasEl).
    Canvas,
    Progress,
    Icon,
    // gpui's img(..): a decoded bitmap, sized by its own pixels unless the
    // caller says otherwise. An image whose source cannot be decoded — a
    // remote URL, a format the platform does not read — paints its `text`
    // instead, which is the alt text a document gave it.
    Image
};

// How an image's intrinsic size is placed inside the box layout assigned it.
// This is gpui::ObjectFit, with the CSS object-fit variants GPUI exposes.
enum class ObjectFit : uint8_t {
    Fill,
    Contain,
    Cover,
    ScaleDown,
    None,
};

enum class ImageLoadState : uint8_t {
    Loading,
    Ready,
    Failed,
};

struct PaintApp;
struct RenderImage;
struct ImageStore;

enum class ImageSourceKind : uint8_t {
    Resource,
    Render,
    Image,
    Custom,
};

// Rust's custom ImageSource closure returns Option<Result<Arc<RenderImage>>>.
// The callback expresses that as a state and writes a borrowed image for
// Ready. Its owner must keep that image alive through the frame; recorded
// scenes retain it when they need it longer.
using ImageSourceLoader = ImageLoadState (*)(PaintApp* paint, void* user,
                                             RenderImage** image);

// A frame-local, non-owning image source. Resource strings and encoded bytes
// are borrowed until the element has been painted. Render and Custom images
// are borrowed from their caller, matching Entity handles elsewhere in this
// API; RenderImageRetain gives a caller explicit longer ownership.
struct ImageSource {
    Str resource = {};
    const uint8_t* bytes = nullptr;
    RenderImage* render = nullptr;
    ImageSourceLoader loader = nullptr;
    union {
        // Custom: what the loader is called with.
        void* user = nullptr;
        // Image::id: the content hash of `bytes`. 0 hashes them on every
        // lookup.
        uint64_t imageId;
    };
    int bytesLen = 0;
    ImageSourceKind kind = ImageSourceKind::Resource;

    static ImageSource FromResource(Str resource);
    static ImageSource FromRender(RenderImage* image);
    static ImageSource FromImage(const uint8_t* bytes, int len,
                                 uint64_t id = 0);
    static ImageSource FromCustom(ImageSourceLoader loader, void* user);
};

// Image::from_bytes' id. Rust hashes once, when the Image is made; a caller
// that draws the same bytes every frame keeps this for FromImage.
uint64_t ImageContentId(const uint8_t* bytes, int len);

Bounds ObjectFitBounds(ObjectFit fit, Bounds bounds, Size imageSize);

// gpui's Display. `div()` is a block container, the way an unstyled HTML
// element is: children stack down the page at the container's full width, and
// nothing is stretched or shrunk to make them fit. `flex()` — or either of the
// h_flex/v_flex helpers that call it — is what turns on the flex model.
// `grid()` is taffy's grid with no template (this Style carries none), and
// `hidden()` is display: none — no box, and nothing painted.
enum class Display : uint8_t {
    Block,
    Flex,
    Grid,
    None
};

enum class FlexDir : uint8_t {
    Row,
    Col,
    // flex_row_reverse / flex_col_reverse: the same axis, laid out from the
    // far end. A toolbar that pins its buttons to the right without asking
    // for a justification is written this way.
    RowReverse,
    ColReverse
};
// Flex-box cross-axis alignment. Named apart from Base Positioner's public
// `Align`, which is the leading/center/trailing alignment of an overlay along
// whichever side it resolved to.
enum class FlexAlign : uint8_t {
    Start,
    Center,
    End,
    Stretch,
    Baseline,
    // Nothing named: gpui's `align_items: None`, which taffy reads per
    // container — stretch in a flex line, `normal` in a grid (stretch, or
    // start for an item with an aspect ratio). Only Style::align defaults to
    // it; alignSelf is guarded by hasAlignSelf instead.
    Normal
};
enum class Justify : uint8_t {
    Start,
    Center,
    End,
    SpaceBetween,
    SpaceAround,
    SpaceEvenly,
    // Nothing named: gpui's `justify_content: None`. Taffy reads it as
    // flex-start in a flex container — the far end of a reversed one — and
    // as `normal` in a grid, which stretches its auto tracks to fill it.
    Normal,
    FlexStart,
    FlexEnd
};
// gpui's Overflow, per axis: `overflow_hidden` clips and
// `overflow_x_scroll` / `overflow_y_scroll` scroll.
enum class Overflow : uint8_t {
    Visible,
    Hidden,
    Scroll
};

// ScrollbarMode, crates/base/src/scrollbar.rs. Rust's default is Scrolling —
// the bar is up while the offset moves, holds for FADE_OUT_DELAY idle seconds
// and then fades over the rest of FADE_OUT_DURATION. It needs a clock per
// scroll area, which is keyed off `El::ScrollId` the way Rust keys its state
// off the element id; an area with no id of its own has nowhere to keep the
// clock and stays up. The theme default is Rust's Scrolling; the story's
// Appearance menu offers all three.
enum class ScrollbarMode : uint8_t {
    Always,
    Hover,
    Scrolling
};

enum class ScrollbarPlacement : uint8_t {
    BottomRight,
    BottomLeft,
    TopRight,
    TopLeft,
};

// The deliberately small style seam consumed by the GPUI runtime. The
// component theme projects its active palette into this value; the renderer
// never depends on the much larger component-specific Theme/ThemeTokens
// surface. Defaults keep the bare runtime usable without src/ui.
struct RuntimeStyle {
    Rgba background{Rgb(0xfa, 0xfa, 0xfa)};
    Rgba foreground{Rgb(0x17, 0x17, 0x17)};
    Rgba mutedForeground{Rgb(0x73, 0x73, 0x73)};
    Rgba border{Rgb(0xe5, 0xe5, 0xe5)};
    // chart.grid: the grid lines a chart paints (neutral-200/60).
    Rgba chartGrid{Rgba8(0xe5, 0xe5, 0xe5, 0x99)};
    Rgba ring{Rgb(0x17, 0x17, 0x17)};
    Rgba inspectorAccent{Rgb(0x3b, 0x82, 0xf6)};
    Rgba popover{Rgb(0xfa, 0xfa, 0xfa)};
    Rgba popoverForeground{Rgb(0x17, 0x17, 0x17)};
    Background progress{Rgb(0x17, 0x17, 0x17)};
    Background scrollbarThumb{Rgba8(0x17, 0x17, 0x17, 0x33)};
    Background scrollbarThumbHover{Rgba8(0x17, 0x17, 0x17, 0x66)};
    Background scrollbarTrack{Rgba8(0, 0, 0, 0)};

    // Compatibility styling for the old arena-only ButtonEl helper. New UI
    // code uses component::Button and never reads these fields directly.
    Background legacyPrimary{Rgb(0x17, 0x17, 0x17)};
    Rgba legacyPrimaryForeground{Rgb(0xfa, 0xfa, 0xfa)};
    Rgba legacyPrimaryHover{Rgb(0x35, 0x35, 0x35)};
    Background legacyMuted{Rgb(0xf5, 0xf5, 0xf5)};
    Background legacySecondary{Rgb(0xf5, 0xf5, 0xf5)};
    Rgba legacySecondaryForeground{Rgb(0x17, 0x17, 0x17)};
    Rgba legacySecondaryHover{Rgb(0xe5, 0xe5, 0xe5)};
    Rgba legacySecondaryActive{Rgb(0xd4, 0xd4, 0xd4)};

    float radius = 6.f;
    float windowRadius = 0.f;
    float fontSize = 16.f;
    ScrollbarMode scrollbarMode = ScrollbarMode::Scrolling;
    // The motion tokens' fast and normal durations, in seconds, which time
    // the scrollbars.
    float motionFast = 0.12f;
    float motionNormal = 0.18f;
    bool focusRing = true;
};

const RuntimeStyle& RuntimeStyleNow(const App* app);
void RuntimeStyleInstall(App* app, const RuntimeStyle& style);

// FADE_OUT_DELAY / FADE_OUT_DURATION, in seconds. The curve between them is
// Rust's `1 - (elapsed - delay)^10`: flat for most of the second, then a
// drop off the end.
// RADIUS_FULL: past half the shorter side, so the paint clamps it to exactly
// as round as the box goes.
const float kRadiusFull = 9999.f;

// The stacking layers a frame paints in, in the order it paints them. Rust
// sorts deferred elements by one priority: a dialog at stack slot L paints
// at (L + 1) * 1000 + 10, a popup adds POPUP_PRIORITY (100) to the dialog
// layer it was built in, and toasts and tooltips sit above every layer.
// z-index is sixteen bits and shared with siblings, so those bands are
// paint layers here. A dialog stack slot n paints at kPaintLayerDialog + n.
const int kPaintLayerTree = 0;
// Popups built in the window content, under every dialog.
const int kPaintLayerPopup = 1;
// First dialog layer. Slot n is this plus n, still below notifications.
const int kPaintLayerDialog = 2;
// Toasts and notifications, above every dialog and the popups inside it.
const int kPaintLayerNotification = 240;
// TooltipOverlay, above notifications.
const int kPaintLayerTooltip = 241;
// The inspector's highlights, which GPUI paints over everything.
const int kPaintLayerInspector = 242;

// crates/base/src/scrollbar.rs `ScrollbarEntrance`: how a bar arrives. The
// styled layer chooses the choreography; base only plays it.
enum class ScrollbarEntrance : uint8_t {
    // Fade in without moving.
    Fade,
    // Slide in from the nearest edge while fading.
    SlideAndFade
};

// `ScrollbarMotion`, in seconds rather than Duration. Base installs no motion
// of its own — every duration there defaults to zero and both visibility and
// thumb width snap — and the timing below is what crates/ui projects onto it
// in `theme/mod.rs`'s `scrollbar_motion`.
struct ScrollbarMotion {
    // How long visibility is held after the last scroll, drag, or hover.
    float idle = 2;
    // How long the bar takes to become fully visible.
    float enter = 0;
    // How long it takes to fade away once the idle hold expires.
    float exit = 0;
    // How long the thumb takes to reach a new width.
    float expand = 0;
    ScrollbarEntrance entrance = ScrollbarEntrance::Fade;
    ScrollbarEntrance thumbHoverEntrance = ScrollbarEntrance::Fade;

    ScrollbarMotion WithIdle(float value) const {
        ScrollbarMotion out = *this;
        out.idle = value;
        return out;
    }
    ScrollbarMotion WithEnter(float value) const {
        ScrollbarMotion out = *this;
        out.enter = value;
        return out;
    }
    ScrollbarMotion WithExit(float value) const {
        ScrollbarMotion out = *this;
        out.exit = value;
        return out;
    }
    ScrollbarMotion WithExpand(float value) const {
        ScrollbarMotion out = *this;
        out.expand = value;
        return out;
    }
    ScrollbarMotion WithEntrance(ScrollbarEntrance value) const {
        ScrollbarMotion out = *this;
        out.entrance = value;
        return out;
    }
    ScrollbarMotion WithThumbHoverEntrance(ScrollbarEntrance value) const {
        ScrollbarMotion out = *this;
        out.thumbHoverEntrance = value;
        return out;
    }
};

// The motion this design system projects for a mode. Scrolling and track
// hover reveal a bar by fading it in place; in hover mode, pointing at the
// thumb slides it in from the nearest edge as it fades. Reduced motion zeroes
// every duration, which is how a policy with no motion arrives here.
//
// The timing is the theme's fast and normal motion tiers, in seconds: a bar
// appears on the fast one and fades out and widens its thumb on the normal
// one. macOS shows overlay scrollers at once and fades them out in about a
// fifth of a second. The idle hold before the fade is not motion.
ScrollbarMotion ScrollbarMotionFor(ScrollbarMode mode);
ScrollbarMotion ScrollbarMotionFor(ScrollbarMode mode, bool reduced,
                                   float fast = 0.12f, float normal = 0.18f);

// What `VisibilityAnimation::sample` answers: how much of the bar is there,
// how far along its slide it is, and whether it is still moving.
struct ScrollbarVisibility {
    float opacity = 0;
    float position = 0;
    bool running = false;
};

// The animation itself, keyed by scroll id the way the painted bars are.
// These are the seam tests/ScrollbarTests.cpp drives the curves through —
// `now` is the clock rather than TimeNow(), so a test can step it — and
// nothing else needs them: a frame reaches the same state through paint.
void ScrollbarVisibilitySet(Window* win, int scrollId, bool visible,
                            ScrollbarEntrance entrance, float enter, float exit,
                            double now);
ScrollbarVisibility ScrollbarVisibilityAt(Window* win, int scrollId,
                                          double now);
// `visibility_translation`: how far off its edge the bar is drawn at that
// point in the slide. Zero once it has arrived.
float ScrollbarSlideOffset(float trackWidth, float position);

// What a window's Scrolling bars remember, per scroll id. The sweep drops a
// bar no frame has painted for a while; the free is the window's teardown.
void WindowScrollFadeSweep(Window* win);
// The user is scrolling this area: its next change of offset shows the bar.
void WindowScrollNoteUser(Window* win, int id);
void WindowScrollFadeFree(Window* win);
// paint.inputs, which the mouse reads between frames: a field painted in a
// window joins its list, and a freed field leaves every window's.
void WindowListPaintedInput(Window* win, InputState* input);
void WindowsForgetInput(InputState* input);

enum class IconName : uint8_t {
    None = 0,
    ALargeSmall,
    ArrowDown,
    ArrowLeft,
    ArrowRight,
    ArrowUp,
    Asterisk,
    Ban,
    Battery,
    BatteryCharging,
    BatteryFull,
    BatteryLow,
    BatteryMedium,
    BatteryWarning,
    Bell,
    BookOpen,
    Bot,
    Building2,
    Calendar,
    CaseSensitive,
    ChartPie,
    Check,
    ChevronDown,
    ChevronLeft,
    ChevronRight,
    ChevronUp,
    ChevronsUpDown,
    CircleAlert,
    CircleCheck,
    CircleUser,
    CircleX,
    Close,
    Copy,
    Cpu,
    Dash,
    Delete,
    Ellipsis,
    EllipsisVertical,
    ExternalLink,
    EyeOff,
    Eye,
    File,
    FileText,
    Folder,
    FolderClosed,
    FolderOpen,
    Frame,
    GalleryVerticalEnd,
    Github,
    Globe,
    HardDrive,
    Heart,
    HeartOff,
    Inbox,
    Info,
    Inspector,
    LayoutDashboard,
    Loader,
    LoaderCircle,
    Map,
    Maximize,
    MemoryStick,
    Menu,
    Mic,
    Minimize,
    Minus,
    Moon,
    Network,
    Palette,
    PanelBottom,
    PanelBottomOpen,
    PanelLeft,
    PanelLeftClose,
    PanelLeftOpen,
    PanelRight,
    PanelRightClose,
    PanelRightOpen,
    Pause,
    Play,
    Plus,
    Redo,
    Redo2,
    RefreshCw,
    Replace,
    ResizeCorner,
    RotateCw,
    Search,
    Settings,
    Settings2,
    SortAscending,
    SortDescending,
    Square,
    SquareTerminal,
    Star,
    StarFill,
    StarOff,
    Sun,
    ThumbsDown,
    ThumbsUp,
    TriangleAlert,
    Undo,
    Undo2,
    User,
    WindowClose,
    WindowMaximize,
    WindowMinimize,
    WindowRestore,
    WholeWord,
    Regex,

    // Compatibility with the earlier port. Pinned gpui-kit calls this
    // asset `Close`; keeping X avoids forcing applications to migrate in one
    // release while both names remain backed by their exact SVGs.
    X,
    AtSign,
    Image,
    Sparkles,
};

struct PaintCtx;

// Overview ruler marks on the vertical scrollbar track, under the thumb.
// element.rs layout_overview_ruler. No-op when the editor has no collection.
void InputPaintOverviewRuler(InputState* s, PaintCtx* ctx, float trackX,
                             float trackY, float trackW, float trackH,
                             double contentHeight, float paddingTop,
                             float lineHeight);

enum class FontWeight : uint16_t;
enum class HighlightFontStyle : uint8_t;

// A run of a text element painted differently from the rest of it: GPUI's
// HighlightStyle over a range, which is what a syntax highlighter's captures
// and an editor's TextDecorations both come to. The runs are UTF-8 offsets
// into the element's own text and must not overlap; whatever they leave over
// paints in the element's own colour.
//
struct TextSpan {
    int lo = 0;
    int hi = 0;
    Rgba color = {};
    // The wash behind the run, painted before the glyphs. Alpha 0 is none,
    // which is what a run that only recolours its glyphs wants — and the
    // reason it is spelled out: an Rgba defaults to opaque.
    Rgba bg = {0, 0, 0, 0};
    // UnderlineStyle: a rule under the run in its own colour.
    bool underline = false;
    // UnderlineStyle::wavy — the squiggle a diagnostic is marked with.
    bool wavy = false;
    // Editor decorations can change shaping. Zero inherits the row's font
    // weight or slant. Set color alpha to zero for a font-only decoration.
    FontWeight fontWeight = {};
    HighlightFontStyle fontStyle = {};
    // Optional editor decoration properties. An unset underline colour
    // inherits the run's foreground.
    Rgba underlineColor = {0, 0, 0, 0};
    float underlineThickness = 1.f;
    float strikeThickness = 0.f;
    float fadeOut = 0.f;
};

// HighlightStyle::fade_out over the bytes [lo, hi) of a run: they paint that
// share more transparent, glyphs, highlight colour and highlight background
// alike. 0 leaves the run alone, 1 makes it invisible. This is what a
// TextView's streamed fade-in paints each arriving word with.
struct TextFade {
    int lo = 0;
    int hi = 0;
    float fadeOut = 0;
};
// Hsla::fade_out: `c` with `fadeOut` of its alpha taken away.
Rgba TextFadeColor(Rgba c, float fadeOut);
// fade_highlights: `spans` (sorted, not overlapping) with `fades` layered over
// them, as the runs a text of `textLen` bytes paints with. A faded byte keeps
// its span's colour and background, or takes `base`, and loses the fade's
// share of both; an unfaded byte outside every span stays out. `*out` is
// `spans` itself when there is nothing to fade, else allocated from `a`.
int TextFadeSpans(Arena* a, int textLen, Rgba base, const TextSpan* spans,
                  int nSpans, const TextFade* fades, int nFades,
                  const TextSpan** out);
void HoveredLinkSpans(Arena* a, TextSpan hover, Rgba base,
                      const TextSpan** spans, int* count);

// show_whitespaces (Rust LineLayout::with_whitespaces): one mark per space
// or tab of a shaped run. `x` is where the mark's own run starts and `y`,
// `h` are the line box the character landed in, so a wrapped run marks its
// continuation lines on their own rows.
struct WhitespaceMark {
    int off = 0;
    float x = 0;
    float y = 0;
    float h = 0;
    float tabWidth = 0;
    bool tab = false;
};
// Where the bytes [lo, hi) of the run landed: TextLayoutRangeRects.
typedef int (*WhitespaceRectsFn)(void* ud, int lo, int hi, Bounds* out,
                                 int max);
typedef void (*WhitespaceMarkFn)(void* ud, const WhitespaceMark* m);
// Visit the marks of `s`. A space's mark (`spaceMarkW` wide) is centred in
// the space's own advance and a tab's starts where the tab does — Rust's
// x_for_index on the shaped line, not a column grid, which drifts off the
// glyphs of any font whose advance is not the grid's. Returns how many.
int WhitespaceMarksVisit(Str s, float spaceMarkW, WhitespaceRectsFn rects,
                         WhitespaceMarkFn emit, void* ud);

// indent_guides (Rust layout_indent_guides): where the guides of a line
// whose leading whitespace is `indentCount` columns go — one every
// `tabSize` columns from column 0, at `indentWidth * offset / tabSize`,
// where `indentWidth` is the shaped width of `tabSize` spaces in the run's
// font (measure_indent_width) rather than a guessed column. Returns how many
// it wrote to `out`.
int IndentGuideXs(float indentWidth, int indentCount, int tabSize, float* out,
                  int max);

// Corners<Pixels>: a radius per corner, which is what `rounded_tl(..)` and its
// three siblings build. `Style::radius` is the four of them at once and stays
// what almost everything says; this is for a box whose corners differ, which
// is a control butted up against its neighbour — a NumberInput's step buttons
// round only the outer pair, to follow the frame around them.
struct Corners {
    float tl = 0;
    float tr = 0;
    float br = 0;
    float bl = 0;

    bool IsUniform() const { return tl == tr && tr == br && br == bl; }
};

// GPUI's FontWeight values. Zero remains "inherit/unset" on Style; an
// explicit Normal is distinct so a child can override a bold parent.
enum class FontWeight : uint16_t {
    Thin = 100,
    ExtraLight = 200,
    Light = 300,
    Normal = 400,
    Medium = 500,
    Semibold = 600,
    Bold = 700,
    ExtraBold = 800,
    Black = 900
};

// Optional styling for a range of text. An omitted color inherits the text
// foreground. A zero stroke thickness leaves the corresponding rule off.
enum class HighlightFontStyle : uint8_t {
    Inherit,
    Normal,
    Italic,
    Oblique
};

struct HighlightStroke {
    float thickness = 0;
    Rgba color = {};
    bool hasColor = false;
};

struct HighlightStyle {
    Rgba color = {};
    Rgba background = {0, 0, 0, 0};
    HighlightStroke underline;
    HighlightStroke strike;
    FontWeight weight = {};
    HighlightFontStyle fontStyle = HighlightFontStyle::Inherit;
    float fade = 0;
    bool hasColor = false;
    bool wavy = false;
};

struct TextHighlight {
    int lo = 0;
    int hi = 0;
    HighlightStyle style;
};

// The subset of a highlight that affects text shaping. Byte indices are
// UTF-8 for all backends. Weight is the packed GPUI font weight, 0 to inherit.
struct TextFontRange {
    int lo = 0;
    int hi = 0;
    uint16_t weight = 0;
    HighlightFontStyle style = HighlightFontStyle::Inherit;
    uint8_t padding = 0;
};

// The base direction a text run's paragraph is laid out in (UAX #9 P2-P3).
// Auto is what every backend does on its own: the first strong character's
// direction. No Rust twin: GPUI lays text out left to right.
enum class TextDir : uint8_t {
    Auto,
    Ltr,
    Rtl,
};

// The run's font ranges and the direction it is laid out in, which travel
// together: both change how the run is shaped, both key the shaped-text
// cache, and the backend reads both from PaintCtx::textFontRanges.
struct TextFontRanges {
    const TextFontRange* ranges = nullptr;
    int count = 0;
    TextDir dir = TextDir::Auto;
};

// Whether a run is shaped differently from its plain text: it has font
// ranges or a set direction.
inline bool TextFontRangesShape(TextFontRanges fonts) {
    return fonts.count > 0 || fonts.dir != TextDir::Auto;
}

// gpui::TextAlign: where each line of a text run sits in the box it was laid
// out in. GPUI applies it per wrapped line when it paints
// (`aligned_origin_x`); here the paint backend shapes it in (TextLayoutNew),
// so painting, hit-testing and range rects all read the same line positions.
enum class TextAlign : uint8_t {
    Left,
    Center,
    Right,
};

// gpui::FontFeatures, the slice a ported widget asks for. Rust holds any
// list of OpenType (tag, value) pairs; gpui-kit names one, `tnum`, through
// time_field.rs tabular_figures(). `Default` is FontFeatures::default(), no
// features, which a subtree can set to undo an inherited one.
enum class FontFeatures : uint8_t {
    Default,
    TabularFigures,
};

// gpui::Anchor. Base's Popup and Positioner import this runtime vocabulary in
// Rust; keeping it here avoids each component inventing a near-copy.
enum class Anchor : uint8_t {
    TopLeft,
    TopCenter,
    TopRight,
    BottomLeft,
    BottomCenter,
    BottomRight,
    LeftCenter,
    RightCenter
};

// Dependency-neutral result used by Base Positioner and the runtime's
// post-layout element path. `placement` uses Base Placement's stable
// Top/Bottom/Left/Right ordinals and is -1 for corner positioning.
struct AnchoredPosition {
    Bounds bounds = {};
    int8_t placement = -1;
};

AnchoredPosition AnchoredSideResolve(Bounds trigger, Size popup, Size view,
                                     float margin, int preferred, int align,
                                     float offset);
AnchoredPosition AnchoredSideResolve(Bounds trigger, Size popup, Size view,
                                     Edges margin, int preferred, int align,
                                     float offset);
AnchoredPosition AnchoredCornerResolve(Anchor anchor, Point at, Size popup,
                                       Size view, float margin);
AnchoredPosition AnchoredCornerResolve(Anchor anchor, Point at, Size popup,
                                       Size view, Edges margin);
// Positioner::on_position / Popup::on_position: the post-layout anchored
// pass calls `fn` once an anchored element's position is final and before
// anything paints, with that position and the trigger bounds it was placed
// against — the ResolvedPosition Rust hands the callback during prepaint.
// Frame-arena, like the element that points at it.
struct AnchoredSideAttachment {
    Edges outsets;
    float margin;
    int8_t placement;
};

struct AnchoredPlacedHook {
    void (*fn)(void* user, AnchoredPosition position, Bounds trigger) = nullptr;
    void* user = nullptr;
};

// popup.rs anchor_position: the point a popup's named anchor is put on, which
// is the opposite edge of the measured trigger. TopLeft is the trigger's
// bottom-left, so the popup opens below it, left-aligned; BottomRight is its
// top-right; LeftCenter its right-centre. `offset` pushes the point outward
// along that direction, away from the trigger.
Point AnchorPosition(Anchor anchor, Bounds trigger, float offset);

// styled.rs FocusLine: where a borderless element draws its 1px focus line
// when the theme's outer ring is off.
enum class FocusLine : uint8_t {
    // On the element's edge, in the ring colour. For elements whose content
    // sits clear of the edge and that have no fill of their own.
    Edge,
    // Inset from the edge, in the colour FocusLineStyle was given -- Rust's
    // Inside(Hsla). For filled elements, where the ring colour can land close
    // to the fill; pass a colour that contrasts with it, such as the
    // element's foreground. Given none, the line takes the element's own
    // foreground at 0.6, the button's FOCUS_LINE_OPACITY.
    Inside,
    // Just outside the edge, in the ring colour. For elements with no
    // padding, where a line on the edge would touch their text.
    Outside,
};

struct Style {
    // Keep pointer-aligned members together at the front, then 32-bit values,
    // then the 16- and 8-bit tail. Style is copied into every frame element,
    // so padding here is paid throughout the UI tree.
    // Arena-owned copy of Styled::shadow(Vec<BoxShadow>). Shadows do not
    // participate in layout; they paint behind the element in declaration
    // order, as GPUI's box-shadow list does.
    const BoxShadow* shadows = nullptr;
    // A designated initializer that sets one later field (Style{.radius = …})
    // has to name every member that has no default, or clang and gcc reject
    // it under -Wmissing-field-initializers. Empty means no tip.
    Str tooltip = {};

    float width = kAuto;
    float height = kAuto;
    // w_1_2 / w_2_3 / …: a fraction of the parent's content box, which GPUI
    // has as first-class widths. 0 = unset.
    float widthFrac = 0;
    // min_width / min_height. kAuto is CSS's `auto`, the content-based
    // automatic minimum size, and is what an element that never names one
    // gets. An explicit zero is a different thing — Rust's `min_w_0()`, the
    // idiom for "this may shrink past its content" — so the two cannot share
    // a sentinel.
    float minW = kAuto;
    float minH = kAuto;
    float maxW = 1e9f;
    float maxH = 1e9f;
    // max_width as a fraction of the parent's content box — `max_w(relative(
    // f))`, which a chat bubble caps itself to 80% of its row with. Zero is
    // unset, and `maxW` is the same limit in DIPs. kFill in `maxW` is already
    // relative(1.), so this is only needed for a fraction that is not the
    // whole line.
    float maxWFrac = 0;
    // aspect_ratio, width over height. Only an image sets it, and it sets it
    // from the decoded bitmap: gpui's `Img::request_layout` stamps the ratio
    // on the style so a clamped width carries the height with it. 0 = unset.
    float aspect = 0;
    float flexGrow = 0;
    float flexShrink = 1;
    // flex-basis, the main size a flex item starts from before grow and
    // shrink are handed the leftover. kAuto is CSS's `auto` — start from the
    // item's own width or height — and is what every element that never says
    // otherwise gets. Zero is what `flex_1()` means, and it is a different
    // instruction: siblings then split the line by their grow factors alone,
    // rather than each keeping its content's width and splitting only what
    // is left over.
    float flexBasis = kAuto;
    // flex-basis as a fraction of the line, which is `relative(f)` in Rust.
    // Zero is unset, and a basis in DIPs is the field above.
    float flexBasisFrac = 0;
    Edges pad = {};
    Edges margin = {};
    // gap, per axis. `Gap()` sets both, which is what `gap_N` does; a style
    // that names only one — `gap_x_2` — leaves the other where it was.
    float gapX = 0;
    float gapY = 0;
    float border = 0;
    float borderT = 0;
    float borderB = 0;
    float borderL = 0;
    float borderR = 0;
    float radius = 0;
    // The four corners, when they are not all `radius`. `hasCorners` below is
    // what says to read them at all.
    Corners corners = {};
    Background bg = {};
    Rgba borderColor = {};
    Rgba color = {};
    int shadowCount = 0;
    // Transformation::rotate: turns clockwise about the element's own centre,
    // where 1 is a whole one. Only an icon reads it — a rotated box would want
    // the whole element tree in on it, and nothing in the port asks for one.
    float rotate = 0;
    // Style::opacity. 1 is untouched; anything less fades this element and
    // everything under it.
    float opacity = 1;
    float fontSize = 0; // 0 = inherit
    // line_height as a multiple of the font size. 0 = GPUI's default, phi.
    float lineHeight = 0;
    // Dash on/off lengths for a dashed border, in stroke widths. GPUI's
    // border_dashed draws 2 on, 1 off; a dashed Separator paints its own path
    // with 4 on, 2 off.
    float dashOn = 2;
    float dashOff = 1;
    // The gap from the trigger. For a corner-anchored popup this is
    // Popup::offset, outward along the anchor's direction (AnchorPosition).
    float anchorGap = 0;
    float anchorMargin = 4;
    // Base Positioner's standalone element path. Unlike AnchorCorner and
    // AnchorBelow, which derive the anchor from the parent El, this carries
    // the captured window-coordinate bounds/point Rust gives Positioner.
    Bounds positionerTrigger = {};
    Point positionerPoint = {};
    float absTop = kAuto, absLeft = kAuto, absBottom = kAuto, absRight = kAuto;
    // left(relative(f)) / right(relative(f)): the offset is that fraction of
    // the parent's width, added to the pixel one. A stepper's connector needs
    // it to reach from the middle of one step to the middle of the next.
    float absLeftRel = 0, absRightRel = 0;
    float absTopRel = 0, absBottomRel = 0;
    Background hoverBg = {};
    // hover(|style| style.text_color(..)): what the subtree under a hovered
    // element paints with, for the descendants that set no color of their own.
    Rgba hoverFg = {};
    // active(|style| style.bg(..)): what the box paints with while it is held
    // down. GPUI's `clicked_state` is set by the press and cleared by the
    // release, so it stays on while the pointer slides off the element.
    Background activeBg = {};
    // .group_hover("", |this| this.bg(c)): the fill while the pointer is
    // anywhere inside the group. The element's own hover and active fills win.
    Background groupHoverBg = {};
    int focusId = 0;
    // FocusHandle::tab_index groups traversal by index, then paint order.
    int tabIndex = 0;
    // div().tab_group(): this element's tab_index is a group, and a stop
    // inside it is ordered by the group first and by its own index after.
    bool tabGroup = false;
    // div().key_context(".."): the context a keystroke is resolved against
    // while focus is anywhere in this subtree. Hashed, since that is all an
    // id is; KeyContextOf keeps the parse behind the hash.
    uint32_t keyContext = 0;
    int trapId = 0;

    // These 32 one-bit fields occupy one uint32_t allocation unit. Keep the
    // three non-zero/default-sensitive focus flags in the byte-sized tail.
    uint32_t hasAlignSelf : 1 = false;
    uint32_t hasCorners : 1 = false;
    uint32_t truncate : 1 = false;
    uint32_t wrap : 1 = false;
    // flex_wrap on a row: children that do not fit start a new line.
    uint32_t flexWrap : 1 = false;
    uint32_t hasBg : 1 = false;
    uint32_t hasColor : 1 = false;
    uint32_t fontBold : 1 = false;
    uint32_t fontSemibold : 1 = false;
    uint32_t fontMedium : 1 = false; // DWrite weight 500
    uint32_t fontMono : 1 = false;   // font_family("Consolas")
    uint32_t underline : 1 = false;  // text_decoration_1()
    uint32_t strike : 1 = false;     // ~~del~~ or HTML <s>/<del>
    uint32_t italic : 1 = false;     // *emphasis*
    uint32_t borderDashed : 1 = false;
    uint32_t absolute : 1 = false;
    // fixed is out-of-flow in window coordinates; deferred paints an
    // in-layout element after the page so popups draw and hit-test above it.
    uint32_t fixed : 1 = false;
    uint32_t deferred : 1 = false;
    // Side placement can flip; the other anchors position against the parent.
    uint32_t anchorFlip : 1 = false;
    uint32_t anchorBelow : 1 = false;
    uint32_t anchorAbove : 1 = false;
    uint32_t anchorCenterX : 1 = false;
    uint32_t anchorCorner : 1 = false;
    uint32_t explicitPositioner : 1 = false;
    uint32_t positionerCorner : 1 = false;
    uint32_t hasHoverBg : 1 = false;
    uint32_t hasHoverFg : 1 = false;
    uint32_t hasActiveBg : 1 = false;
    // A group resolves descendant group_hover styles from this element.
    uint32_t group : 1 = false;
    // Invisible until its group is hovered, while retaining its layout box.
    uint32_t groupHoverVisible : 1 = false;
    uint32_t hasGroupHoverBg : 1 = false;
    // El::PathId supplies focusId after the tree path is known.
    uint32_t focusFromPath : 1 = false;

    uint16_t fontWeight = 0;
    Display display = Display::Block;
    FlexDir dir = FlexDir::Row;
    FlexAlign align = FlexAlign::Normal;
    // align_self, which overrides the line's align_items for this item alone
    // — `self_start()` / `self_end()`, how a chat bubble sits at one edge of
    // a column that stretches everything else. Unset is "follow the line".
    FlexAlign alignSelf = FlexAlign::Stretch;
    Justify justify = Justify::Normal;
    Overflow overflowY = Overflow::Visible;
    Overflow overflowX = Overflow::Visible;
    // ml_auto / mr_auto / mt_auto / mb_auto: the margin on that edge is CSS's
    // `auto`, which takes the free space on the line and pushes the item to
    // the far end. One bit per edge (kMarginAuto*); naming the edge with a
    // length clears it.
    uint8_t marginAuto = 0;
    // Paint order among siblings. A child remains inside its parent's
    // stacking context even when its own z-index is larger. Sixteen bits, so
    // it fits the two bytes after marginAuto and leaves room for the colour
    // below; El::ZIndex clamps.
    int16_t zIndex = 0;
    // FocusLine::Inside(color)'s colour, read when hasFocusLineColor is set.
    Rgba focusLineColor = {};
    // Rust sorts deferred elements by priority. Zero is the normal popup
    // layer; TooltipOverlay asks for the dedicated layer above it.
    uint8_t deferredLayer = 0;
    // Side placement rather than corner anchoring: the requested side when the
    // popup fits there, the opposite side when it does not, and the roomier of
    // the two when neither does — `Positioner::side`, which is what a dropdown
    // uses upstream so a menu near the bottom of the window opens upward
    // instead of being clamped against the edge.
    Anchor anchor = Anchor::TopLeft;
    // placement is Placement's Top/Bottom/Left/Right ordinal, or -1 for its
    // default Top preference; align is Positioner Align's ordinal.
    int8_t positionerPlacement = -1;
    uint8_t positionerAlign = 1;
    bool tabStop = true;
    // Whether a press on this element moves focus to it. GPUI's `track_focus`
    // does not: every widget in gpui-kit that takes focus from a click
    // calls `focus_handle.focus(window, cx)` itself — the input, the otp
    // field, the tree, the list, the select and the colour picker do, and the
    // button, the checkbox, the radio, the switch and the link do not. A
    // press used to focus anything with a handle here, which is why a clicked
    // button kept a focus ring the Rust one never shows.
    bool focusOnPress = false;
    // Whether this focused element asked for the component focus appearance.
    // FocusId / TrackFocus only route keyboard input; Rust draws no generic
    // outline for them. A themed control calls focus_ring_style explicitly,
    // which is El::FocusRing(true) here. Turning it off drops the tinted
    // border along with the outside ring.
    bool focusRing : 1 = false;
    // focus_style's FocusLine: where the focus line goes when the element
    // has no border and the theme's outer ring is off. Packed beside
    // focusRing, since Style has no byte to spare.
    uint8_t focusLine : 2 = (uint8_t)FocusLine::Edge;
    // text_align, which cascades like the rest of the text style: 0 is
    // unset (inherit, and Left at the root), otherwise 1 + TextAlign. A text
    // run lays each of its lines out at that edge of its own box. Two bits
    // beside focusLine, in the byte that already holds it.
    uint8_t textAlign : 2 = 0;
    // font_features, which cascades the same way: 0 is unset (inherit, and
    // no features at the root), otherwise 1 + FontFeatures. Two more bits of
    // the same byte.
    uint8_t fontFeatures : 2 = 0;
    // El::TipPlacement: the side the tooltip prefers, as Placement's ordinal
    // like positionerPlacement above, or -1 to leave the overlay to place it.
    // The side is a preference: the positioner still flips and clamps when
    // space is short.
    int8_t tooltipPlacement = -1;
    // align_content (content_start, content_between, …): 0 is unset, which
    // is also what content_normal() puts back, otherwise 1 + the taffy
    // AlignContentKeyword.
    uint8_t alignContent = 0;
    // flex_wrap_reverse: flexWrap with the lines stacked from the far end.
    uint8_t flexWrapReverse : 1 = false;
    // invisible(): gpui's Visibility::Hidden. The box is laid out and not
    // painted; visible() clears it.
    uint8_t invisible : 1 = false;
    // white_space and text_overflow were named on this element (the shell's
    // whitespace_normal / whitespace_nowrap / truncate / text_ellipsis): they
    // are GPUI text style and cascade, so PrepareEl hands `wrap` and
    // `truncate` down to every descendant that did not name its own.
    uint8_t whiteSpaceSet : 1 = false;
    // flex_1() is `flex_basis(relative(0.))`: zero *percent*, which taffy
    // resolves to 0 against a definite line and to the content size when
    // the line is being measured (shrink-to-fit, max-content). Set, the
    // basis is flexBasisFrac as a fraction even when that is zero.
    uint8_t flexBasisPercent : 1 = false;
    // Grid placement: whether the column's and the row's start is line 1
    // and its end line -1 rather than auto. `col_span_full` is both of the
    // column's; `col_start_auto` takes the start back and keeps the end.
    // Line 1 and line -1 are all the placement a script can name, since
    // grid_cols and col_start(n) take arguments the shell does not bind.
    // The four bits that were left in this byte.
    uint8_t gridColStartLine : 1 = false;
    uint8_t gridColEndLine : 1 = false;
    uint8_t gridRowStartLine : 1 = false;
    uint8_t gridRowEndLine : 1 = false;
    // Which of minW, minH, maxH and the pad, margin and gap edges hold a
    // fraction rather than DIPs — Rust's relative(f), which a script writes
    // as `p_1_2` or `min_h("25%")` — one kRel* bit each. Padding, margin
    // and gap keep the fraction until WriteBackEl replaces it with the DIPs
    // taffy resolved and clears the bit, so what reads them after layout
    // reads pixels as it always has. Two bytes that were padding before
    // heightFrac. kRelTextLineH resolves height against the text style.
    uint16_t relLengths = 0;
    // h_1_2 / h_2_3 / …: widthFrac's twin for the height. 0 = unset.
    float heightFrac = 0;

    // The rest of GPUI's TextStyle a script can name, all of which cascade
    // to the text under the element that names it (PrepareEl).
    //
    // text_bg: background_color, painted behind the glyphs of each run
    // rather than behind the box. Read only when hasTextBg says it was named.
    Rgba textBg = {0, 0, 0, 0};
    // UnderlineStyle::thickness in DIPs, when underlineSet: 1 for
    // `underline()`, 0 for a style the text_decoration_* setters made from
    // UnderlineStyle::default(), which paints nothing.
    uint8_t underlineThickness = 1;
    uint8_t hasTextBg : 1 = false;
    // The underline is the script's UnderlineStyle: it cascades, and it is
    // painted with its thickness and wave rather than by the font. A native
    // El::Underline() leaves this clear and keeps the font's own line.
    uint8_t underlineSet : 1 = false;
    uint8_t underlineWavy : 1 = false;
    // text_overflow's side, read with `truncate` and cascaded with it: 0 the
    // end (text_ellipsis, truncate), 1 the start, 2 the middle.
    uint8_t textOverflow : 2 = 0;
    // Whether focusLineColor holds FocusLine::Inside's colour.
    uint8_t hasFocusLineColor : 1 = false;
    // group_hover border_color.
    uint8_t groupHoverBorder : 1 = false;
    // MotionReveal at progress 0. The child stays in the tree so layout can
    // measure it, and is left out of paint, hit testing, focus and
    // accessibility. The last bit of this byte.
    uint8_t revealCollapsed : 1 = false;
    // font_family, as the id FontFamilyIntern gave its name: 0 is unset
    // (inherit, and the default face at the root). The spare byte of this
    // unit.
    uint8_t fontFamily = 0;
    // Interned ordered fallback list. Zero inherits from the parent.
    uint8_t fontFallbacks = 0;

    // El::TipShowDelay. -1 uses TooltipDefaults; zero shows at once. The
    // delay had no room in the unit above, so it opens the next one and
    // leaves four bytes.
    int tooltipShowDelayMs = -1;
};

enum : uint8_t {
    kMarginAutoL = 1,
    kMarginAutoR = 2,
    kMarginAutoT = 4,
    kMarginAutoB = 8,
};

// Style::relLengths: the field holds relative(f) rather than DIPs.
enum : uint16_t {
    kRelMinW = 1 << 0,
    kRelMinH = 1 << 1,
    kRelMaxH = 1 << 2,
    kRelPadL = 1 << 3,
    kRelPadR = 1 << 4,
    kRelPadT = 1 << 5,
    kRelPadB = 1 << 6,
    kRelMarginL = 1 << 7,
    kRelMarginR = 1 << 8,
    kRelMarginT = 1 << 9,
    kRelMarginB = 1 << 10,
    kRelGapX = 1 << 11,
    kRelGapY = 1 << 12,
    kRelTextLineH = 1 << 13,
    kRelPad = kRelPadL | kRelPadR | kRelPadT | kRelPadB,
    kRelMargin = kRelMarginL | kRelMarginR | kRelMarginT | kRelMarginB,
    kRelGap = kRelGapX | kRelGapY,
};

// 416 was full to the byte; heightFrac, which had nowhere else to go, opened
// the next 8-byte unit, and alignContent, the bits beside it and relLengths
// took the four bytes it left. 424 was full in turn, and the script's text
// style — text_bg's colour, the underline's thickness, its wave and the side
// an ellipsis goes on — opened the next unit, and font_family's id took the
// byte it had to spare, leaving three bits. FocusLine::Inside's colour took
// the four bytes zIndex gave up going to sixteen bits, and one of those bits
// says it is set, leaving two. tooltipShowDelayMs opened the next unit and
// left four bytes. Grow this only for a member that has nowhere else to go,
// never to absorb padding.
static_assert(sizeof(Style) <= 440, "keep Style members packed by alignment");

// One `on_action` handler. The tree is frame-arena, so a handful of these
// chained off an element costs a pointer each and dies with the frame.
struct ActionSlot {
    uint32_t action = 0;
    Listener fn = {};
    ActionSlot* next = nullptr;
};

// What an action handler is called with. Rust hands over the action itself,
// which carries whatever fields it was declared with; an action here is a
// name, so this is the name and the one thing a handler answers back.
struct ActionEvent {
    uint32_t action = 0;
    // What the action carries. Rust puts fields on the action type —
    // `Confirm { secondary }`, `SelectScrollbarMode(mode)`,
    // `MenuClick(name)` — and matches the whole value; an action here is the
    // hash of its name, and this is the rest of it. A number, a bool or an
    // enum is itself; anything larger is a pointer to something that outlives
    // the dispatch, which for a binding means a literal.
    int64_t arg = 0;
    // cx.propagate(): the handler looked and did not want it, so the search
    // carries on outwards. Not setting it is Rust's default, which stops.
    bool propagate = false;
};

// text/state.rs SelectionFormat: what a copy of the window's selection says.
// Plain is the rendered text, which is all a run knows by itself. Source
// rebuilds the Markdown the run was rendered from, out of the affixes below.
// SourceAcrossStyles is Plain while the selection stays in one style — one
// block and one mark group, with no inline object — and Source as soon as
// it takes in several. Select-all still copies the source verbatim.
enum class SelectionFormat : uint8_t {
    Plain = 0,
    Source,
    SourceAcrossStyles,
};

// The block a selectable run belongs to, for SelectionFormat::Source. Rust
// reconstructs a selection by walking the BlockNode tree it rendered from
// (node.rs `text_by_kind`); the window's selection here knows only the flat
// list of painted runs, so the tree's shape rides along on them. One record
// is shared by every run of a block, and `!=` is what says the selection has
// crossed into another one.
// One block directly inside a quote or a block surface. A source copy keeps
// the quoted blank line between two of them, without which Markdown joins two
// paragraphs.
struct SelQuoteChild {
    // The quote the quote itself sits in, by the same record.
    const SelQuoteChild* outer = nullptr;
    const void* quote = nullptr;
    // The quote's line prefix without its last space: `>`.
    Str blank;
};

struct SelBlock {
    // Emitted when the selection first enters the block and when it leaves —
    // a code fence, a heading's `## `, a table row's leading `| `. `pre`
    // already carries `linePre`, so entering a block emits `pre` alone.
    Str pre;
    Str post;
    // Prefixed to every further line the block contributes, and to every
    // line break inside one of its runs: `> ` for a blockquote, the indent
    // under a list marker.
    Str linePre;
    // Whether entering this block continues the previous block's line rather
    // than starting a new one. Table cells in a row do.
    bool join = false;
    // A block surface's `> [!name]\n`, shared by every block inside it.
    // Emitted once, when the selection enters the surface, so a copy that
    // starts on a later block still round-trips as the same surface.
    Str surfacePre;
    const SelQuoteChild* quote = nullptr;
    // A Markdown table cell. A source copy that writes the row escapes a
    // pipe in the cell so the pipe stays inside it. A copy confined to the
    // cell leaves the pipe as the cell's own text.
    bool tableCell = false;
};

// One stretch of text with one set of marks.
struct MarkLayerPiece {
    Str text = {};
    uint8_t marks = 0;
    // TextScript: 0 none, 1 super, 2 sub.
    uint8_t script = 0;
    Str href = {};
    Str linkTitle = {};
};

// node.rs MarkdownSource::finish: the Markdown of `pieces`, in `a`. The mark
// that covers the most following pieces is written outside the rest, so a
// parent mark is not repeated on every child and overlapping ranges are not
// copied twice. Clears the marks it writes.
Str MarkLayersSource(Arena* a, MarkLayerPiece* pieces, int count);

// The length of the longest run of backticks in `code`.
int LongestBacktickRun(Str code);
// `code` between backticks: more of them than any run inside it, which would
// end the span early, and padded when it starts or ends with one.
void AppendCodeSpan(StrBuilder* out, Str code);

// What SelectionFormat::Source needs from one selectable run: the marks
// around it, and the block it sits in.
//
// One record is shared by every adjacent run that carries the same marks, and
// the copier closes the group only when the record changes. That is what
// `reconstruct_markdown` does by walking mark *ranges* rather than words: a
// bold phrase split into three word elements has to copy as `**one two
// three**`, not as three wrapped words.
struct SelSource {
    // node.rs `wrap_with_mark`: the Markdown around the run's own text, in
    // the order that function nests it — code innermost, link outermost. A
    // partial selection still gets both halves, which is what Rust does with
    // a slice of a marked range.
    Str pre;
    Str post;
    // The block above. Null for a selectable run that is not Markdown, which
    // is every run outside a TextView.
    const SelBlock* block = nullptr;
    // A rendered inline object supplies its own source spelling.
    Str inlineSource = {};
    // The marks this run was built from, so a copy can keep a mark that
    // covers several runs outside the shorter marks inside them. Hand-built
    // sources leave this false and keep pre/post as written.
    uint8_t marks = 0;
    // TextScript: 0 none, 1 super, 2 sub. text.h's enum is not visible here.
    uint8_t script = 0;
    Str href = {};
    Str linkTitle = {};
    bool layered = false;
};

// text/node.rs SourceSegment: a stretch of rendered UTF-8 bytes paired with
// the exact Markdown bytes it came from. A linear pair maps byte for byte; any
// other (an escape, an entity, a soft break over its line prefix) maps whole.
struct SourceSegment {
    int renderedStart = 0;
    int renderedEnd = 0;
    int sourceStart = 0;
    int sourceEnd = 0;
    // Whether each rendered character came from a source character of the
    // same length, so that part of the segment maps to part of its source.
    // A decoded entity or an escape maps only as a whole, even an entity
    // whose characters take as many bytes as its source, like `&acE;`.
    bool linear = false;
};

// The Markdown mark groups within one shaped text element, in its UTF-8
// byte offsets. Adjacent spans can share the same mark group.
struct SelSourceSpan {
    int start;
    int end;
    const SelSource* source;
};

// Where one selectable element's text sits in the source, for
// TextViewState::selected_source_range. `segments` are the rendered run's, in
// the run's own byte offsets, and `offset` is where this element's text
// starts in that run — a run is painted as several word elements. `atomic`
// maps any selection of the element to the whole of what it covers: an image
// or an inline plugin node, which Rust selects as a unit.
struct SelSourceMap {
    const SourceSegment* segments = nullptr;
    int count = 0;
    int offset = 0;
    bool atomic = false;
    const SelSourceSpan* spans = nullptr;
    int spanCount = 0;
};

struct FocusHandle {
    int id = 0;
    bool IsValid() const { return id != 0; }
    bool operator==(const FocusHandle& o) const { return id == o.id; }
    bool operator!=(const FocusHandle& o) const { return id != o.id; }
};

// The AccessKit roles used by crates/base and crates/ui. GPUI's element tree
// records this information during build and exports one accessibility tree
// after layout, alongside the hit and focus trees.
enum class AccessibilityRole : uint8_t {
    None,
    Unknown,
    TextRun,
    Cell,
    Label,
    Image,
    Link,
    Row,
    ListItem,
    ListMarker,
    TreeItem,
    ListBoxOption,
    MenuItem,
    MenuListOption,
    Paragraph,
    CheckBox,
    RadioButton,
    TextInput,
    Button,
    DefaultButton,
    Pane,
    RowHeader,
    ColumnHeader,
    RowGroup,
    List,
    Table,
    LayoutTableCell,
    LayoutTableRow,
    LayoutTable,
    Switch,
    Menu,
    MultilineTextInput,
    SearchInput,
    DateInput,
    DateTimeInput,
    WeekInput,
    MonthInput,
    TimeInput,
    EmailInput,
    NumberInput,
    PasswordInput,
    PhoneNumberInput,
    UrlInput,
    Abbr,
    Alert,
    AlertDialog,
    Application,
    Article,
    Audio,
    Banner,
    Blockquote,
    Canvas,
    Caption,
    Caret,
    Code,
    ColorWell,
    ComboBox,
    EditableComboBox,
    Complementary,
    Comment,
    ContentDeletion,
    ContentInsertion,
    ContentInfo,
    Definition,
    DescriptionList,
    Details,
    Dialog,
    DisclosureTriangle,
    Document,
    EmbeddedObject,
    Emphasis,
    Feed,
    FigureCaption,
    Figure,
    Footer,
    Form,
    Grid,
    GridCell,
    Group,
    Header,
    Heading,
    Iframe,
    IframePresentational,
    ImeCandidate,
    Keyboard,
    Legend,
    LineBreak,
    ListBox,
    Log,
    Main,
    Mark,
    Marquee,
    Math,
    MenuBar,
    MenuItemCheckBox,
    MenuItemRadio,
    MenuListPopup,
    Meter,
    Navigation,
    Note,
    PluginObject,
    ProgressIndicator,
    RadioGroup,
    Region,
    RootWebArea,
    Ruby,
    RubyAnnotation,
    ScrollBar,
    ScrollView,
    Search,
    Section,
    SectionFooter,
    SectionHeader,
    Slider,
    SpinButton,
    Splitter,
    Status,
    Strong,
    Suggestion,
    SvgRoot,
    Tab,
    TabList,
    TabPanel,
    Term,
    Time,
    Timer,
    TitleBar,
    Toolbar,
    Tooltip,
    Tree,
    TreeGrid,
    Video,
    WebView,
    Window,
    PdfActionableHighlight,
    PdfRoot,
    GraphicsDocument,
    GraphicsObject,
    GraphicsSymbol,
    DocAbstract,
    DocAcknowledgements,
    DocAfterword,
    DocAppendix,
    DocBackLink,
    DocBiblioEntry,
    DocBibliography,
    DocBiblioRef,
    DocChapter,
    DocColophon,
    DocConclusion,
    DocCover,
    DocCredit,
    DocCredits,
    DocDedication,
    DocEndnote,
    DocEndnotes,
    DocEpigraph,
    DocEpilogue,
    DocErrata,
    DocExample,
    DocFootnote,
    DocForeword,
    DocGlossary,
    DocGlossRef,
    DocIndex,
    DocIntroduction,
    DocNoteRef,
    DocNotice,
    DocPageBreak,
    DocPageFooter,
    DocPageHeader,
    DocPageList,
    DocPart,
    DocPreface,
    DocPrologue,
    DocPullquote,
    DocQna,
    DocSubtitle,
    DocTip,
    DocToc,
    ListGrid,
    Terminal
};

// The single- and multi-line text fields (text, password, email, phone,
// URL, date and date-time), which every platform bridge and the tree's own
// name and focus rules treat as one kind of control.
bool AccessibilityRoleIsTextField(AccessibilityRole role);
// Every role a user types into: the text fields above plus the search,
// number, week, month and time inputs. The AT-SPI and AppKit bridges expose
// all of them as editable text.
bool AccessibilityRoleTakesText(AccessibilityRole role);

enum class AccessibilityToggled : uint8_t {
    Unset,
    False,
    True,
    Mixed
};

enum class AccessibilityOrientation : uint8_t {
    Unset,
    Horizontal,
    Vertical
};

enum AccessibilityActionBits : uint8_t {
    AccessibilityActionNone = 0,
    AccessibilityActionDefault = 1 << 0,
    AccessibilityActionFocus = 1 << 1,
    AccessibilityActionIncrement = 1 << 2,
    AccessibilityActionDecrement = 1 << 3,
    AccessibilityActionSetValue = 1 << 4,
    AccessibilityActionExpand = 1 << 5,
    AccessibilityActionCollapse = 1 << 6
};

enum class AccessibilityAction : uint8_t {
    Default,
    Focus,
    Increment,
    Decrement,
    SetValue,
    Expand,
    Collapse
};

enum class AccessibilityLive : uint8_t {
    Off,
    Polite,
    Assertive,
};

struct AccessibilityAnnouncement {
    uint32_t nodeId = 0;
    Str text;
    AccessibilityLive priority = AccessibilityLive::Off;
};

struct AccessibilityInfo {
    AccessibilityRole role = AccessibilityRole::None;
    // Beside the role, in the padding before the first pointer.
    AccessibilityToggled toggled = AccessibilityToggled::Unset;
    AccessibilityOrientation orientation = AccessibilityOrientation::Unset;
    AccessibilityLive live = AccessibilityLive::Off;
    // GPUI's `accessibility_id`: a developer-assigned identifier for test
    // and automation clients, separate from the element id used by layout
    // and hit testing.
    Str authorId = {};
    Str label = {};
    // GPUI's `aria_description`: supplementary information assistive
    // technology announces after the name, role and value -- a settings
    // subtitle, a hint. AccessKit's `description`; UIA's FullDescription.
    Str description = {};
    Str value = {};
    Str placeholder = {};
    float numericValue = 0;
    float minNumericValue = 0;
    float maxNumericValue = 0;
    float numericValueStep = 0;
    int positionInSet = 0;
    int sizeOfSet = 0;
    int rowCount = 0;
    int columnCount = 0;
    int rowIndex = 0;
    int columnIndex = 0;
    int level = 0;
    // These one-bit fields occupy one unsigned int allocation unit.
    unsigned int hasNumericValue : 1 = false;
    unsigned int hasMinNumericValue : 1 = false;
    unsigned int hasMaxNumericValue : 1 = false;
    unsigned int hasNumericValueStep : 1 = false;
    unsigned int hasPositionInSet : 1 = false;
    unsigned int hasSizeOfSet : 1 = false;
    unsigned int hasRowCount : 1 = false;
    unsigned int hasColumnCount : 1 = false;
    unsigned int hasRowIndex : 1 = false;
    unsigned int hasColumnIndex : 1 = false;
    unsigned int hasLevel : 1 = false;
    unsigned int selected : 1 = false;
    unsigned int hasSelected : 1 = false;
    unsigned int expanded : 1 = false;
    unsigned int hasExpanded : 1 = false;
    unsigned int activeDescendant : 1 = false;
    unsigned int disabled : 1 = false;
    unsigned int modal : 1 = false;
    // DataTable uses the upstream zero-based grid coordinates. Plain
    // tables can keep their existing one-based ARIA coordinates.
    unsigned int zeroBasedGridIndices : 1 = false;
    // A combo box offers Expand and Collapse as well as the default
    // action. Only the one that changes the current state runs it.
    unsigned int expandCollapse : 1 = false;
    // base/select: an editable field among the children takes this node's
    // combo box role, state and action (AccessibilityYieldToEditor).
    unsigned int yieldsToEditor : 1 = false;

    // Windows and Linux expose static text through their Name property.
    Str PlatformName() const {
        return role == AccessibilityRole::Label && !label.s ? value : label;
    }
};

// 128 held until the description joined the four strings; the role's
// padding already holds the two small enums, so the fifth string is the
// growth.
static_assert(sizeof(AccessibilityInfo) <= 136,
              "keep AccessibilityInfo boolean state packed");

// Interactive refinements are absent from most elements. Keeping five full
// Styles inline cost 2,320 bytes on every El, including plain Markdown text
// and layout-only wrappers. The frame arena owns this rare sidecar and the El
// names it with a four-byte offset. Its drag kind uses the same arena-relative
// representation instead of paying for a pointer plus length beside it.
struct ElStyleStates {
    Style refine = {};
    Style hover = {};
    Style active = {};
    Style focus = {};
    Style dragOver = {};
    // group_hover(name): one refinement, replaced by a later call. The name
    // is the group's, not a style field. Kept off Style so a named group
    // does not light the unnamed GroupHoverBg paint path.
    Style groupHover = {};
    uint32_t refineSet = 0;
    uint32_t hoverSet = 0;
    uint32_t activeSet = 0;
    uint32_t focusSet = 0;
    uint32_t dragOverSet = 0;
    uint32_t groupHoverSet = 0;
    ArenaStr dragOverKind = kArenaStrNone;
    // group(name). Empty is "no named group"; the unnamed Group() bit stays
    // on Style.
    ArenaStr groupName = kArenaStrNone;
    ArenaStr groupHoverName = kArenaStrNone;
    ArenaStr groupActiveName = kArenaStrNone;
    const struct StateStyle* groupActive = nullptr;
};

struct Selection;
struct El;

// A StyleRefinement held by someone other than the component it refines: a
// script's whole style, which Style + StyleField cannot name field by field.
// A component that takes one applies it where Rust's render calls
// `refine_style(&self.style)`, so a caller's refinement lands on the element
// Rust refines even when the component is rendered by a parent that took it
// as a value (a RadioGroup's Radio, a TabBar's Tab).
struct ElRefiner {
    void (*apply)(El* target, void* user) = nullptr;
    void* user = nullptr;

    bool IsSet() const { return apply != nullptr; }
    void Apply(El* target) const {
        if (apply && target) apply(target, user);
    }
};

struct LinkTooltipTarget;

struct AccessibilityDocumentText {
    Str text = {};
    const Str* lines = nullptr;
    int lineCount = 0;
    bool selectAll = false;
};

// A read-only document too large to copy into every frame's semantic tree
// (El::AccessibilityDocument). The platform bridge asks for its text and
// selection only when assistive technology reads them, on the UI thread and
// possibly after the frame that set them, so the callbacks must check that
// `data` is still alive. The text must stay the same, at the same address,
// while textRevision does; a change of either revision is announced.
struct AccessibilityDocumentSource {
    Str (*text)(void* data) = nullptr;
    // UTF-8 offsets into text; false when nothing is selected.
    bool (*selection)(void* data, int* start, int* end) = nullptr;
    void* data = nullptr;
    uint64_t textRevision = 0;
    uint64_t selectionRevision = 0;
    // Optional parts (a PDF's pages): children of the node after its element
    // children, enumerated on demand instead of an El each per frame. The
    // count stays the same while textRevision does. Returned strings stay
    // valid until the next call into the source.
    int (*partCount)(void* data) = nullptr;
    Str (*partName)(void* data, int part) = nullptr;
    Str (*partText)(void* data, int part) = nullptr;
    // Window coordinates, like AccessibilityNode::bounds; false when none.
    bool (*partBounds)(void* data, int part, Bounds* out) = nullptr;
    // The part's UTF-8 range in text, for UIA RangeFromChild.
    bool (*partRange)(void* data, int part, int* start, int* end) = nullptr;
};

// A hard text span interrupted by inline objects shares one sequence of
// advances. Its fragments may land on separate rows or alongside an object.
struct InlineTextAdvances {
    Str text;
    TextFontRanges fonts;
    float* positions = nullptr;
    bool prepared = false;
};

struct InlineTextFragment {
    InlineTextAdvances* advances;
    int start;
    int end;
    Str href;
    bool strike = false;
};

struct FocusRingLayer;

struct ElLifecycle {
    Str alternateDropKind = {};
    // Observe the window's pointer without contributing to hit testing.
    Listener observeMouseMove;
    Listener observeMouseUp;
    Listener observeSize;
    double animationDeadline = 0;
    // A shell SVG whose angle can be sampled when the scene is replayed.
    const bool* retainIconRotation = nullptr;
    double iconRotationEpoch = 0;
    float iconRotationMs = 0;
    void (*prepareStyle)(PaintCtx* ctx, El* e, Rgba inherited,
                         void* user) = nullptr;
    void (*afterLayout)(PaintCtx* ctx, El* e, void* user) = nullptr;
    void (*afterPaint)(PaintCtx* ctx, El* e, void* user) = nullptr;
    TextSpan (*hoveredLinkSpan)(const PaintCtx* ctx, void* user) = nullptr;
    void* user = nullptr;
    // VirtualList takes the wheel along its layout axis. Its handle identifies
    // the same scroll state if a ScrollBounce wraps the list.
    const void* virtualListScrollKey = nullptr;
    ScrollWheelAxis virtualListWheelAxis = ScrollWheelAxis::Any;
    const LinkTooltipTarget* linkTooltip = nullptr;
    // Set when the view asked for on_link_hover. The URL lives in the frame.
    Str linkHoverUrl;
    EntityId linkHoverOwner;
    Rgba linkHoverColor = {};
    // Frame-local paint identity for a link with a distinct hover color.
    uint32_t linkHoverId = 0;
    Str tooltipShortcut = {};
    const InlineTextFragment* inlineTextFragment = nullptr;
    Str selectionBlockSource;
    const ArenaVec<Str>* selectionBlockPrefix = nullptr;
    int selectionBlockIndex = -1;
    // Nonzero on the root of a TextView that records its Markdown geometry.
    uint64_t textSourceRevision = 0;
    // SelectableText::DocumentOrder. Paint order is the default; a set order
    // is the reading order a copy uses instead.
    uint64_t selectionDocumentOrder = 0;
    const TextSpan* strikes = nullptr;
    int strikeCount = 0;
    bool selectionDocumentOrderSet = false;
    bool inlineTextGroup = false;
    bool inlineImageGroup = false;
    bool inlineCodeBox = false;
    // A word, code span or object of an inline flow. The I-beam uses that
    // fragment's share of the line, padding and full line height included.
    bool inlineFlowFragment = false;
    const Bounds* inlineSelectionRow = nullptr;
    // A word of an inline flow, or a group whose last word, ends in spaces,
    // which hang past the end of the line as in a browser: before layout
    // their width goes to taffy as the item's flexHangEnd.
    bool inlineHangSpaces = false;
    // The row is one hard line of an inline flow. Triple click selects it.
    bool selectionHardLine = false;
    float inlineHangEnd = 0;
    // How far an inline code box's text moves down so its baseline meets the
    // words beside it. Set in prePaint.
    float inlineCodeDrop = 0;
    float inlineScriptShiftEm = 0;
    // A scroll observer that runs before a nested area can take the wheel.
    Listener captureScrollWheel;
    // A native baseline for an element in a baseline-aligned flex row.
    // Text uses the shaped line; a graphic uses an offset and a fraction of
    // its measured height. A negative fraction leaves its baseline automatic.
    float layoutBaselineOffset = 0;
    float layoutBaselineFraction = -1;
    bool layoutTextBaseline = false;
    // Intrinsic content size of a custom leaf. Unspecified dimensions are
    // kAuto. The caller supplies the key for all inputs to the measurement.
    Size (*layoutMeasureSize)(PaintCtx*, const El*, Size known,
                              Size available) = nullptr;
    uint64_t layoutMeasureKey = 0;
    bool layoutIntrinsicHeight = false;
    // on_pinch: rare, so here rather than in El
    Listener onPinch;
    // El::OnGesture, the same way
    Listener onGesture;
    // El::OnTouch, the same way
    Listener onTouch;
    // El::CustomCursor, the same way
    CursorImage* cursorImage = nullptr;
    const TextHighlight* highlights = nullptr;
    int highlightCount = 0;
    TextFontRanges fontRanges;
    AccessibilityDocumentText (*accessibilityDocument)(void*) = nullptr;
    void* accessibilityDocumentData = nullptr;
    const AccessibilityDocumentSource* documentSource = nullptr;
    const Bounds* paintMask = nullptr;
    Bounds* anchorBoundary = nullptr;
    AnchoredSideAttachment* anchorAttachment = nullptr;
    const Rgba* paintOverlays = nullptr;
    int paintOverlayCount = 0;
    FocusRingLayer* focusRingLayer = nullptr;
    bool auxiliaryClick = false;
    bool auxiliaryRightClick = false;
    // Suppress default primary press handling when this is the live top hit.
    bool preventDefaultOnMouseDown = false;
    bool deferOutsideParent = false;
    Str selectionContainmentName;
    bool wheelHitOnly = false;
    // A press on a hit box inside this element focuses it (FocusOnPress),
    // and the element itself is no hit target.
    bool pressFocusInside = false;
    bool skipTabsInTabOrder = false;
    // The root of the inspector's own panel, whose accessibility nodes its
    // tree leaves out.
    bool inspectorChrome = false;
};

using LinkTooltipFn = El* (*)(Ctx * cx, Str url, void* data);

struct LinkTooltipTarget {
    Str url;
    LinkTooltipFn build;
    void* data;
    EntityId owner;
    const El* rendering = nullptr;
};

// What a Canvas element carries: its painter and the painter's data.
struct ElCanvas {
    void (*paint)(PaintCtx* ctx, El* e, void* data) = nullptr;
    void* data = nullptr;
};

struct El {
    // Members are ordered by decreasing alignment. El is allocated many
    // times in the frame arena, so even small holes here multiply quickly.
    // Keep pointer-sized members first, four-byte members next, and byte-sized
    // enums last. Boolean state shares the unsigned-int allocation unit near
    // the end of the four-byte group.

    // The frame arena this was built on, so a builder that has to allocate —
    // an action handler's slot — has one without being handed it again.
    Arena* arena = nullptr;
#ifndef NDEBUG
    // Interactivity::source_location: where div() was called, which
    // #[track_caller] records in a debug build. A secondary-click on a
    // debug element's id label prints it.
    const char* sourceFile = nullptr;
    int sourceLine = 0;
    int sourceColumn = 0;
#endif
    Style style;
    Str id;
    Str text;
    Str iconPath;
    // ElKind::Icon drawn from SVG source rather than an asset — `Icon::data`.
    // Set, it is the icon; `iconPath` is then only what the name would have
    // been. The bytes belong to whoever built the element.
    Str iconSvg;
    AccessibilityInfo accessibility = {};
    // ElKind::Image: resource, decoded render image, encoded Image bytes, or
    // a custom loader, matching gpui::ImageSource.
    ImageSource imageSource;
    // img.image_cache(entity), or on a container the window stack
    // `image_cache(entity)` pushes for descendants.
    EntityId imageCache = {};
    // plot::PlotAppearScope's key: while this element and its children
    // paint, it is the innermost scope plot::TrackAppear remembers finished
    // appears in. 0 is none.
    uint32_t plotAppearScope = 0;
    // text_selection_scope(scope): while this element and what it holds
    // paint, the window's current selection scope is `selectionScope`, so
    // the runs under it select only with each other. 0 is no scope of its
    // own. The runtime int a TextSelectionScopeId makes (RuntimeScope); see
    // base/text_selection.h TextSelectionScope.
    uint32_t selectionScope = 0;
    Func0 onClick;

    // Keep every entity Listener together. El is copied and walked as
    // frame-arena data, and this makes its dispatch footprint contiguous.
    Listener listener;
    // Semantic actions that do not need a pointer hit box. These listeners
    // receive a keyboard-shaped ClickEvent, just like a button activated by
    // Enter or Space.
    Listener accessibilityDefault;
    Listener accessibilityIncrement;
    Listener accessibilityDecrement;
    // `div().on_hover(..)`. Fires with a HoverEvent when the pointer enters
    // the element and again when it leaves, never in between.
    Listener onHover;
    // on_mouse_move: every move over this element, without requiring a press.
    Listener onMouseMove;
    Listener onScroll;
    // on_scroll_wheel: the wheel or trackpad gesture itself, offered to this
    // element before the scrolled box under the pointer takes it. GPUI's
    // `InteractiveElement::on_scroll_wheel`; `El::OnScroll` above is the
    // scrolled box's own offset, which is a different question.
    Listener onScrollWheel;
    // window.on_mouse_event::<MouseDownEvent> bound to one element, which is
    // what `div().on_mouse_down(..)` is. A press runs this before the click
    // listener above; unlike the click, it carries the full MouseDownEvent.
    Listener onMouseDown;
    Listener onMouseUp;
    // on_long_press. A touch hold. The context menu opens from it; a field
    // claims the gesture first, and selectable text does not open the menu.
    Listener onLongPress;
    // on_drag_move. GPUI carries a drag entity so the move can name what is
    // being dragged; here the element that took the press keeps the moves
    // until the button comes back up, which is the same thing without the
    // entity. Needs a Click(id): the tree is rebuilt every frame, so the id
    // is what finds the element again.
    Listener onDragMove;
    // on_mouse_down_out: a press anywhere outside this element. Unlike a
    // window subscription this is per element, so several open overlays can
    // independently observe the same press, just as GPUI's interactive
    // element handler does.
    Listener onMouseDownOut;
    // on_mouse_up_out: a release that landed anywhere but on this element.
    // Rust hears it wherever the pointer is, whether or not the press started
    // here, and so does this.
    Listener onMouseUpOut;
    // on_drop::<T>(..): called when a drag of dropKind lands on this element.
    Listener onDrop;
    Listener onLineClamp;

    // The same semantic operations for a frame-local, non-entity callback.
    // Composed controls use this when the behavior belongs to their retained
    // InputState rather than to the view that happened to render them.
    Func0 accessibilityIncrementDirect;
    Func0 accessibilityDecrementDirect;
    int64_t clickActionArg = 0;
    ActionSlot* actions = nullptr;
    // `div().hover(|this| ..)` and `div().drag_over::<T>(|this, ..| ..)`:
    // refinements that hold only while the pointer is over the box, or while
    // a drag of `dragOverKind` is. Resolved where GPUI resolves them — in
    // `compute_style` during prepaint, against the hover the last frame left
    // — so unlike `HoverBg` they can name any field a refinement can, and a
    // caller no longer has to ask the window whether it is hovered and branch
    // on the answer while building.
    // StatefulInteractiveElement refinements are resolved after element ids
    // have been collected. See ElStyleStates above.
    // on_drag: what a press on this element picks up. The payload rides along
    // on every DragMoveEvent the drag produces.
    DragPayload drag = {};
    // div().cursor_col_resize() and friends: `cursor` below is the shape the
    // pointer takes over this element. Rust hangs it off the style; it needs a
    // Click(id) here for the same reason a hover does, since the hit rect is
    // what the move consults.
    // on_drop::<T>(..) and drag_over::<T>(..): the kind of drag this element
    // takes, and what to do when one lets go over it. `WindowDragOverId` says
    // which element the drag is over right now, which is what a caller styles
    // on — GPUI applies `drag_over` itself because the style is part of the
    // element; an element here is rebuilt every frame and reads the answer
    // back instead.
    Str dropKind = {};
    // Where this element ended up, written at paint. GPUI's DockArea keeps
    // its own `bounds` the same way, through an element whose only job is to
    // report the box layout gave it; a caller that has to answer "what is
    // under the pointer" needs last frame's boxes to do it.
    gpui::Bounds* boundsOut = nullptr;
    // BindSlider: this element is a slider's track, and a press or a drag on
    // it moves that state. GPUI's slider elements capture the state entity in
    // their own closures; there are no closures on an element here, so the
    // element names the state and the window does what those closures do.
    SliderState* slider = nullptr;
    // BindInput: this element is a text field's editor box, so a press in it
    // places the caret and a drag extends the selection. The same trick as
    // BindSlider — Rust's InputElement captures the state entity in the
    // closures it installs, and an element here names the state instead.
    InputState* input = nullptr;
    // BindSliderBounds: this element is the rail a value maps against, and
    // hands its box to the state once it has one — SliderIndicator's
    // `on_prepaint(|bounds| state.set_bounds(bounds))`. The box that catches
    // the press is the taller track, so the two are not the same element.
    SliderState* sliderBounds = nullptr;
    void (*customPaint)(PaintCtx* ctx, El* e, void* user) = nullptr;
    // After layout, before hit-testing and ScrollRect: a virtual list binds
    // the visible rows here from the laid-out box, the way GPUI prepaint
    // places items with layout_as_root. Shares customUser.
    void (*prePaint)(PaintCtx* ctx, El* e, void* user) = nullptr;
    void* customUser = nullptr;
    // Optional style preparation and final masked geometry observation.
    ElLifecycle* lifecycle = nullptr;
    // Positioner::on_position / Popup::on_position; see AnchoredPlacedHook.
    AnchoredPlacedHook* onPlaced = nullptr;
    El* first = nullptr;
    El* last = nullptr;
    El* next = nullptr;
    struct ImagePlaceholders {
        El* loading;
        El* fallback;
    };
    struct NumericId {
        uint32_t low;
        uint32_t high;
    };
    // Images use frame placeholders. A named numeric ID on any other kind
    // uses the same storage. Keep it four-byte aligned for wasm32.
    union {
        ImagePlaceholders imagePlaceholders = {};
        NumericId numericId;
    };
    // The image placeholder selected during PrepareEl.
    El* imageReplacement = nullptr;
    // The highlighted runs inside this text, in order. The array is the
    // caller's — the frame arena, in practice — and outlives the frame the
    // element was built in.
    const TextSpan* spans = nullptr;
    // Washes under this run, painted where the selection quad is and before
    // the glyphs — which is what Rust's `layout_search_matches` builds paths
    // for. They are a second array rather than more `spans` because the span
    // painter partitions the text and so cannot take two runs over the same
    // bytes, and a search match sits over whatever the highlighter said.
    // Only `lo`, `hi` and `bg` are read.
    const TextSpan* washes = nullptr;
    // Runs that are underlined and nothing else: a diagnostic's squiggle is a
    // HighlightStyle with only `underline` set, so it marks the text without
    // taking the colour the language gave it.
    const TextSpan* underlines = nullptr;
    gpui::Bounds* rangeOut = nullptr;
    float* caretOutX = nullptr;
    float* caretOutY = nullptr;
    // The other cursors' selections and carets over this run, as offsets
    // into it. Rust's layout_cursors walks every selection; the row builder
    // does the walk and hands each run its share. Arena-owned by the frame.
    const Selection* extraSels = nullptr;
    const int* extraCarets = nullptr;
    // The two counts side by side, so neither pads out a pointer's slot.
    int nExtraSels = 0;
    int nExtraCarets = 0;
    // What a copy of this run says, and whether it continues the run before
    // it on the same line. The record is owned by whoever built the element —
    // the frame arena, in practice — and is null on every run that is not
    // Markdown.
    const SelSource* selSrc = nullptr;
    // Where the run's text came from in the Markdown source, for
    // TextViewState::selected_source_range. Null on every other run.
    const SelSourceMap* selMap = nullptr;
    // The taffy node this element was laid out as, this frame. A
    // `taffy::NodeId` is a u64 and is kept as one here so gpui.h does not
    // have to name the layout port's types.
    uint64_t layoutNode = 0;
    // The shaped run LayoutEl measured, borrowed from the text cache so the
    // paint pass can draw it without looking it up a second time. Owned by
    // the cache, which cannot drop it before the frame ends; null when the
    // element has no text or the run could not be cached.
    TextLayout* laidLayout = nullptr;

    // Four-byte-aligned state begins here.
    // Only Canvas elements carry this payload. All other elements keep one
    // four-byte arena offset instead.
    ArenaPtr<ElCanvas> canvas = {};
    float progress = 0; // 0..100
    int clickId = 0;
    // GlobalElementId. GPUI identifies an element by the *stack* of
    // ElementIds from the root down to it. This port folds that path into one
    // flat hash, filled by IdCollect once per frame.
    uint32_t pathId = 0;
    // El::OnClickAction — dispatched from the release, beside onClick.
    uint32_t clickAction = 0;
    // Optional dispatch origin for the action. A dialog control names its
    // dialog's own focus node so it still reaches that dialog if another
    // surface has taken focus.
    int clickActionFocusId = 0;
    // Interactive refinements are held in the arena sidecar above.
    ArenaPtr<ElStyleStates> styleStates = {};
    // El::Fades: byte ranges painted more transparent, sorted and not
    // overlapping, as an arena copy ended by an entry with hi <= lo. Only a
    // streaming TextView run has any, so the rest pay four bytes, not a
    // pointer and a count.
    ArenaPtr<TextFade> fades = {};
    float lineSpanHeight = 0;
    float lineClampCap = 0;

    float x = 0, y = 0, w = 0, h = 0;
    // The laid-out box as one value. The fields stay flat because the layout
    // pass writes them a component at a time. The return type is qualified
    // because this member hides `Bounds` inside El.
    gpui::Bounds Bounds() const { return {x, y, w, h}; }
    // window.with_element_offset: a paint-only shift of this subtree, used by
    // a looping carousel to draw an item in the nearest cycle without moving
    // its layout id. Applied after boundsOut so geometry stays unscrolled.
    float paintDx = 0;
    float paintDy = 0;
    float scrollY = 0;
    // Scroll offsets are distances from each axis's layout origin.
    float scrollX = 0;
    // Window::layout_bounds: the offset stays exact, so small wheel deltas add
    // up, and the content is placed at it rounded to a device pixel. An
    // input's box is not rounded: its rows are placed from the exact offset.
    float PaintedScrollX(const PaintCtx* ctx) const;
    float PaintedScrollY(const PaintCtx* ctx) const;
    // From the content's top left, whichever end the offset counts from.
    float PhysicalScrollX(const PaintCtx* ctx) const;
    float PhysicalScrollY(const PaintCtx* ctx) const;

    // Base ScrollbarTheme projected by crates/ui. Plain gpui scroll boxes
    // leave this unset and use the runtime palette fallback; a Base scrollbar
    // carries its own layer-owned motion and paint styles.
    ScrollbarMotion scrollMotion = {};
    Background scrollTrack = {};
    Background scrollTrackHover = {};
    Background scrollTrackActive = {};
    Background scrollThumb = {};
    Background scrollThumbHover = {};
    Background scrollThumbActive = {};
    Rgba scrollTrackBorder = {};
    Rgba scrollTrackHoverBorder = {};
    Rgba scrollTrackActiveBorder = {};
    float scrollTrackWidth = 16;
    float scrollThumbWidth = 6;
    float scrollThumbHoverWidth = 8;
    float scrollThumbActiveWidth = 8;
    float scrollThumbInset = 4;
    float scrollThumbHoverInset = 4;
    float scrollThumbActiveInset = 4;
    float scrollThumbRadius = 0;
    float scrollThumbHoverRadius = 0;
    float scrollThumbActiveRadius = 0;
    float scrollThumbMinLength = 48;
    float scrollThumbHoverMinLength = 48;
    float scrollThumbActiveMinLength = 48;
    int scrollId = 0;
    float contentW = 0;
    float contentH = 0;
    int selLo = -1; // UTF-8 offsets into text, -1 = none
    int selHi = -1;
    int nSpans = 0;
    int nWashes = 0;
    int nUnderlines = 0;
    // RangeOut: where a run of this text landed, in window coordinates, for
    // a caller that has to hit-test against it later.
    int rangeOutLo = -1;
    int rangeOutHi = -1;
    Rgba selColor{Rgba8(0x6b, 0xb3, 0xf0, 90)};
    // The input method's provisional run, underlined the way Rust gives the
    // marked range its own UnderlineStyle. Same offsets, same -1 for none.
    int markLo = -1;
    int markHi = -1;
    // ui/text's retained TextViewState, used to scope selection queries.
    EntityId selectionOwner = {};
    // The caret this run draws, as a UTF-8 offset into it; -1 for none.
    int caretOff = -1;
    Rgba caretColor = {};
    // show_whitespaces: the colour of the mark painted over every space and
    // tab of this run. Alpha 0, the default, paints none.
    Rgba whitespaceColor = {0, 0, 0, 0};
    // indent_guides: a hairline in this colour at each IndentGuideXs of the
    // run's first line box, measured in its own font. Alpha 0 paints none.
    Rgba indentGuideColor = {0, 0, 0, 0};
    int16_t indentGuideCount = 0;
    uint8_t indentGuideTab = 0;
    float caretW = 1;
    float laidFont = 0; // resolved font size from last LayoutEl
    float laidMaxW = 0; // MeasureText maxW used (0 = unconstrained)
    // What the measure callback last answered for this text leaf, keyed on
    // the width it was asked about. Taffy asks a leaf for its size several
    // times a pass — the min-content width, the max-content width, then the
    // width the line settled on — and each of those went all the way into the
    // shaped-run cache, which hashes the whole string and then memcmps it.
    // Font size, weight, wrap and line height are settled by PrepareEl before
    // layout starts and the element is built afresh every frame, so the width
    // is the whole key and nothing here outlives the text it measured.
    float measKeyW[4] = {};
    Size measSize[4] = {};

    // These one-bit fields occupy one unsigned int allocation unit.
    // El::PathId: the click id is the path rather than a number the caller
    // picked. An explicit Click(v) clears it and wins.
    unsigned int clickFromPath : 1 = false;
    // Base Button disables visual pointer refinements with its behavior.
    unsigned int buttonDisabled : 1 = false;
    // The same rule for the scroll handle and an explicit ScrollId(v).
    unsigned int scrollFromPath : 1 = false;
    // El::StopClick — see HitRect::stopClick.
    unsigned int stopClick : 1 = false;
    // cx.stop_propagation() on the left-button mouse-down bubble.
    unsigned int stopMouseDown : 1 = false;
    // Roving tabs take pointer focus after nested controls see the press.
    unsigned int focusOnMouseDownBubble : 1 = false;
    // The press belongs to a control with selection behavior of its own.
    unsigned int suppressTextSelection : 1 = false;
    unsigned int keepTextSelection : 1 = false;
    unsigned int textHoverCursor : 1 = false;
    // A descendant Inline reports its laid-out vertical extent to the nearest
    // line-clamped ancestor.
    unsigned int lineSpan : 1 = false;
    // TextView::max_lines: lineClampCap is already in DIPs.
    unsigned int lineClamp : 1 = false;
    // Scrollbar configuration presence and visibility.
    unsigned int scrollModeSet : 1 = false;
    unsigned int scrollThemeSet : 1 = false;
    unsigned int noScrollbar : 1 = false;
    unsigned int noScrollbarX : 1 = false;
    unsigned int noScrollbarY : 1 = false;
    // Text selection/caret state.
    unsigned int selectable : 1 = false;
    unsigned int selJoin : 1 = false;
    // A block MarkdownPlugin: the drag selects the whole block or none of
    // it, and the copy is its plain text or its markdown, not a slice.
    unsigned int selBlockPlugin : 1 = false;
    unsigned int selInlinePlugin : 1 = false;
    // A markdown table cell. Its bounds confine a drag that starts inside it.
    unsigned int selTableCell : 1 = false;
    unsigned int caretLineEndAffinity : 1 = false;
    // StyledImage::grayscale.
    unsigned int imageGrayscale : 1 = false;
    // An inline image the document did not size. Layout uses its own pixels,
    // or a square until those pixels exist, and narrows it to the wrap.
    unsigned int imageUnsized : 1 = false;
    // Styled::debug / debug_below: a red outline around this element, or
    // around it and every element painted under it. Read only by a debug
    // build's paint, as GPUI's are (#[cfg(debug_assertions)]); El::Debug and
    // El::DebugBelow exist only there.
    unsigned int debug : 1 = false;
    unsigned int debugBelow : 1 = false;
    // The washes are range highlights, painted as inline.rs's glyph boxes
    // (PaintTextRangeBoxes) rather than with the selection's painter.
    unsigned int glyphWashes : 1 = false;
    // A TextView inline. Its selection is selection_paint::visit: the
    // advances of the selected glyphs, not the unused width of the line.
    // An editor row keeps the full-line wash.
    unsigned int glyphSelection : 1 = false;
    // A split inline flow. Triple click takes the hard line the pointer is
    // on — every row that line wraps to — and the whole paragraph when it
    // has no hard break.
    unsigned int selectionParagraph : 1 = false;
    // The tooltip (El::Tip) shows in the overlay the window's root view
    // owns, Window::rootTooltip, rather than the window's own.
    unsigned int rootTooltip : 1 = false;
    unsigned int managesTabFocus : 1 = false;
    unsigned int reverseTabOrder : 1 = false;
    // Byte-sized state stays last so none of it creates alignment holes.
    IconName icon = IconName::None;
    ElKind kind = ElKind::Div;
    CursorKind cursor = CursorKind::Arrow;
    DispatchPhase mouseDownPhase = DispatchPhase::Bubble;
    DispatchPhase mouseUpPhase = DispatchPhase::Bubble;
    Axis sliderAxis = Axis::Horizontal;
    // ImageStyle defaults to Contain in Rust.
    ObjectFit objectFit = ObjectFit::Contain;
    ImageLoadState imageLoadState = ImageLoadState::Loading;
    // The bar this box shows. Unnamed, it is the theme's mode.
    ScrollbarMode scrollMode : 2 = ScrollbarMode::Always;
    ScrollbarPlacement scrollbarPlacement : 2 = ScrollbarPlacement::BottomRight;
    // ScrollableMask axes: horizontal is bit 0, vertical bit 1. Bit 2 is
    // ScrollableMask::vertical_wheel (a plain vertical line wheel moves this
    // horizontal scroller and chains at the edge).
    uint8_t scrollMaskAxes : 3 = 0;
    uint8_t managesRadioFocus : 1 = false;
    uint8_t isRadioControl : 1 = false;
    uint8_t idHasNumber : 1 = false;
    // A toggle group owns one tab stop and the arrow keys, unless a toolbar
    // around it already walks those stops.
    uint8_t managesToggleFocus : 1 = false;
    uint8_t isToggle : 1 = false;
    uint8_t isToolbar : 1 = false;
    // A composite control can draw the ring on its active descendant while
    // the focus handle stays on the containing element.
    uint8_t focusRingVisible : 1 = false;
    // Click-driven controls show focus only in keyboard modality.
    uint8_t focusRingKeyboardOnly : 1 = false;
    // At most four measurement slots, with the replacement index wrapping.
    uint8_t measCount : 3 = 0;
    uint8_t measNext : 2 = 0;
    uint8_t scrollOriginReversedX : 1 = false;
    uint8_t scrollOriginReversedY : 1 = false;
    // Keyboard focus reveal. revealFocus is a scroll owner (scrollbar,
    // scroll bounce's scrolling child, virtual list). revealTarget is a
    // control whose painted bounds can be scrolled into view. revealAxisSet
    // limits a virtual list to its own axis; otherwise the scroll overflows
    // decide. These sit in the byte flags: the unsigned-int unit above is full.
    uint8_t revealFocus : 1 = false;
    uint8_t revealAxisSet : 1 = false;
    uint8_t revealAxisX : 1 = false;
    uint8_t revealAxisY : 1 = false;
    uint8_t revealTarget : 1 = false;
    // InputBase: the control that answers for the text field inside it, whose
    // own box is smaller than the frame drawn around it.
    uint8_t revealFrame : 1 = false;
    // PaintedScrollY leaves this box's offset as it is.
    uint8_t scrollExact : 1 = false;

    // display: flex, leaving the direction at its row default — gpui's
    // `.flex()`, for a box that wants the flex model without saying which way
    // it runs.
    El* Flex();
    El* FlexRow();
    El* FlexCol();
    El* FlexRowReverse();
    El* FlexRowDir(const App* app);
    El* FlexColReverse();
    El* FlexWrap();
    El* Grow(float g = 1);
    El* Shrink0();
    // flex_1(): grow 1, shrink 1, basis 0. The three together are what makes
    // siblings share a line evenly whatever is inside them, and grow alone
    // does not — with an auto basis each item keeps its content's width and
    // only the slack is split.
    El* Flex1();
    // flex_1() exactly as GPUI spells it: `flex_basis(relative(0.))`, zero
    // percent. Against a definite line it is Flex1(); on a line that is
    // being measured (shrink-to-fit, max-content) the percentage does not
    // resolve and the item starts from its content, which is how a Rust
    // row sized to its content still gives a flex_1 child its text's width.
    // Flex1() keeps the zero-pixel basis the native components were laid
    // out against.
    El* Flex1Rel();
    // flex_auto(): grow 1, shrink 1, basis auto. The item still fills a
    // definite line and still shrinks, and its content counts toward the
    // line's intrinsic width. flex_1()'s zero basis does not.
    El* FlexAuto();
    // flex_none(): neither grows nor shrinks, and keeps its own size.
    El* FlexNone();
    El* Basis(float v);
    // flex_basis(relative(f)): the main size a flex item starts from, as a
    // fraction of the line rather than a length. Siblings that all start
    // from the whole line and shrink together end up sharing it in the
    // proportions of their fractions, which is how a table row's cells are
    // sized.
    El* BasisFrac(float f);
    // flex_shrink(f). Shrink0() is the common case; this is the factor.
    El* Shrink(float f);
    El* W(float v);
    El* WFrac(float f);
    // percentage(delta) turns clockwise, which is what a spinner is made of.
    El* Rotate(float turns);
    // Scroll without a bar: the box still takes the wheel and still clips.
    El* HideScrollbar();
    // The bar down one axis only, for a box that scrolls both ways —
    // ScrollbarAxis::Vertical hides the horizontal one and the other way
    // round.
    El* HideScrollbarX();
    El* HideScrollbarY();
    // ScrollableMask::new(axis, handle), collapsed onto the element whose
    // handle the mask controls. Calling it for both axes accumulates bits.
    El* ScrollMask(Axis axis);
    // opacity(f): this element and everything under it, faded together.
    // Nested opacities multiply, as GPUI's do.
    El* Opacity(float f);
    El* Grayscale(bool grayscale = true);
    El* ObjectFitMode(gpui::ObjectFit fit);
    El* WithLoading(El* loading);
    El* WithFallback(El* fallback);
    El* WithImageCache(EntityId cache);
    // plot::PlotAppearScope::New sets this; see El::plotAppearScope.
    El* WithPlotAppearScope(uint32_t key);
    El* H(float v);
    // Size the box to one line of its inherited text style.
    El* HTextLine();
    El* SizeFull();
    El* MinH(float v);
    El* MinW(float v);
    El* MaxW(float v);
    // max_w(relative(f)).
    El* MaxWFrac(float f);
    // aspect_ratio(w / h). An image stamps its own; this is the explicit one
    // — `aspect_ratio(1.)` on a square media preview.
    El* Aspect(float ratio);
    El* MaxH(float v);
    El* Gap(float v);
    El* GapX(float v);
    El* GapY(float v);
    El* Pad(float v);
    El* PadX(float v);
    El* PadY(float v);
    El* PadL(float v);
    El* PadR(float v);
    El* PadS(float v, const App* app);
    El* PadE(float v, const App* app);
    El* PadT(float v);
    El* PadB(float v);
    El* Margin(float v);
    El* MarginX(float v);
    El* MarginY(float v);
    El* MarginL(float v);
    El* MarginR(float v);
    El* MarginS(float v, const App* app);
    El* MarginE(float v, const App* app);
    El* MarginT(float v);
    El* MarginB(float v);
    // ml_auto(): the left margin takes whatever the line leaves over, which
    // pushes this item, and everything after it, to the end of its row.
    El* MlAuto();
    El* ItemsCenter();
    El* ItemsStart();
    El* ItemsEnd();
    El* ItemsStretch();
    // align_self on this item alone.
    El* SelfStart();
    El* SelfEnd();
    El* SelfCenter();
    El* JustifyBetween();
    El* JustifyAround();
    El* JustifyCenter();
    El* JustifyEnd();
    El* JustifyStart();
    El* JustifyFlexStart();
    El* JustifyFlexEnd();
    El* Bg(Background c);
    El* Border(float width, Rgba c);
    El* BorderT(float width, Rgba c);
    El* BorderB(float width, Rgba c);
    El* BorderL(float width, Rgba c);
    El* BorderR(float width, Rgba c);
    El* BorderS(float width, Rgba c, const App* app);
    El* BorderE(float width, Rgba c, const App* app);
    El* Shadows(const BoxShadow* values, int count);
    El* Radius(float r);
    // rounded_tl / rounded_tr / rounded_br / rounded_bl, as one call. A corner
    // left at 0 is square, which is what `rounded_none` does to all four.
    El* Corners(float tl, float tr, float br, float bl);
    El* RadiusS(float radius, const App* app);
    El* RadiusE(float radius, const App* app);
    El* Fg(Rgba c);
    El* Font(float px);
    El* LineHeight(float mult);
    // text_align / text_left / text_center / text_right. Inherited by the
    // text below, which aligns each wrapped line inside its own box.
    El* TextAlignment(TextAlign align);
    // font_features(..): the OpenType features the text below is shaped
    // with. Inherited like the rest of the text style.
    El* FontFeatures(gpui::FontFeatures features);
    El* TextLeft() { return TextAlignment(TextAlign::Left); }
    El* TextCenter() { return TextAlignment(TextAlign::Center); }
    El* TextRight() { return TextAlignment(TextAlign::Right); }
    El* TextStart(const App* app);
    El* TextEnd(const App* app);
    El* Truncate();
    El* ClipY();
    El* ScrollY(float off);
    El* ScrollX(float off);
    El* PaintOffset(float dx, float dy);
    El* ClipX();
    El* ScrollMode(ScrollbarMode m);
    El* ScrollPlacement(ScrollbarPlacement placement);
    El* ScrollId(int v);
    El* Click(int v);
    El* Role(AccessibilityRole role);
    El* AccessibilityId(Str authorId);
    El* AriaLabel(Str label);
    El* AriaLive(AccessibilityLive live);
    // A Document role whose text is read on demand; see
    // AccessibilityDocumentSource. Local: Rust apps hand AccessKit the text.
    El* AccessibilityDocument(const AccessibilityDocumentSource& source);
    // aria_description: what the element is, beyond its name.
    El* AriaDescription(Str description);
    El* AriaModal(bool modal);
    El* AriaValue(Str value);
    El* AriaPlaceholder(Str placeholder);
    El* AriaDisabled(bool disabled = true);
    El* AriaToggled(AccessibilityToggled toggled);
    El* AriaSelected(bool selected);
    El* AriaExpanded(bool expanded);
    El* AriaActiveDescendant(bool active = true);
    El* AriaNumericValue(float value);
    El* AriaMinNumericValue(float value);
    El* AriaMaxNumericValue(float value);
    El* AriaNumericValueStep(float value);
    El* AriaOrientation(AccessibilityOrientation orientation);
    El* AriaPositionInSet(int position);
    El* AriaSizeOfSet(int size);
    El* AriaRowCount(int count);
    El* AriaColumnCount(int count);
    El* AriaRowIndex(int index);
    El* AriaColumnIndex(int index);
    El* AriaLevel(int level);
    El* OnAccessibilityDefault(Listener fn);
    El* OnAccessibilityIncrement(Listener fn);
    El* OnAccessibilityDecrement(Listener fn);
    El* OnAccessibilityIncrement(Func0 fn);
    El* OnAccessibilityDecrement(Func0 fn);
    // `div().id(name)` — the whole of it. The element is named, and the id it
    // is found by is that name folded with its ancestors'. This is what a
    // widget should reach for: two `Button::New(cx, StrL("save"))` under
    // different parents are two different elements, the way Rust's two
    // `Button::new("save")` are, and neither caller has to invent a name the
    // other will not also pick.
    El* PathId(Str name);
    // The same without joining the tab order, for a box that is a hit target
    // and nothing else.
    El* PathClick(Str name);
    // NamedInteger: non-image elements carry the index inline.
    El* PathClick(Str name, uint64_t number);
    uint64_t IdNumber() const {
        return ((uint64_t)numericId.high << 32) | numericId.low;
    }
    // The name, and the focus id from the fold — for an element the keyboard
    // reaches without the pointer being able to press it.
    El* PathFocus(Str name);
    // `ScrollHandle::new()` kept on the view: what scrolls is identified by
    // which box it is, not by a name. The box already has a place in the
    // tree, so this takes the scroll id from the fold and leaves the name
    // alone — an element can be named for one thing and scroll as another.
    El* ScrollFromPath();
    El* OnClick(Func0 fn);
    El* OnClick(Listener l);
    // The scrollbar's own handler. Rust's scrollbar writes straight into the
    // shared ScrollHandle; here the view owns the offset, so dragging the
    // thumb or pressing the track reports one for it to store.
    El* OnScroll(Listener l);
    El* OnHover(Listener l);
    El* OnMouseMove(Listener l);
    El* OnMouseDown(Listener l, DispatchPhase phase = DispatchPhase::Bubble);
    El* OnLongPress(Listener l);
    El* OnMouseUp(Listener l, DispatchPhase phase = DispatchPhase::Bubble);
    El* OnDragMove(Listener l);
    El* OnDrag(Str dragKind, int ix = 0, void* data = nullptr);
    El* OnMouseDownOut(Listener l);
    El* OnMouseUpOut(Listener l);
    El* StopMouseDown();
    // cx.stop_propagation() for the click this element takes.
    El* StopClick();
    // Invoke this element's click handler on a matched middle press/release,
    // and optionally on a matched right press/release.
    El* AuxiliaryClick(bool right);
    El* SuppressTextSelection();
    // Pointer presses on this element keep the selection for its click.
    El* KeepTextSelection();
    // Text joins only the innermost marked element. IDs are local to the
    // nearest named ancestor.
    El* ContainTextSelection(Str name);
    El* OnDrop(Str acceptKind, Listener l, Str alternateKind = {});
    // StyleRefinement, applied at layout time rather than as the caller
    // chains: a semantic state — selected, disabled — is meant to win over the
    // instance style underneath it, and the instance style is whatever the
    // caller chains onto the element after the primitive handed it back.
    El* Refine(const Style& s, uint32_t fields);
    // `div().hover(..)`. The refinement is a StateStyle, which is what every
    // other refinement in this tree is built with.
    El* Hover(const struct StateStyle& s);
    El* Active(const struct StateStyle& s);
    El* Focus(const struct StateStyle& s);
    // `div().drag_over::<T>(..)`, where `kind` is the drag payload's kind the
    // way `OnDrop` names it.
    El* DragOver(Str dragKind, const struct StateStyle& s);
    ElStyleStates* StyleStates();
    const ElStyleStates* StyleStates() const;
    ElStyleStates* EnsureStyleStates();
    El* BoundsOut(gpui::Bounds* out);
    El* ReportLineSpan(float lineHeight);
    El* LineClamp(float cap, Listener onChange = {});
    El* Cursor(CursorKind c);
    // Not in Rust: the pointer over this element is `img` (CursorImageNew).
    // Cursor(kind) stays the shape where the platform cannot draw an image.
    El* CustomCursor(CursorImage* img);
    El* BindSlider(SliderState* s, Axis axis = Axis::Horizontal);
    El* BindSliderBounds(SliderState* s);
    El* BindInput(InputState* s);
    // BindInput without the field's focus: the element is part of the field's
    // text (a run the caret is measured against, a box around the editor)
    // but not the element that tracks the state's handle, so it adds no tab
    // stop and no key context of its own. GPUI's state is one element
    // tracking its handle; the runs inside it and a frame around it are not.
    El* BindInputText(InputState* s);
    // The selection quad and the caret an input's text run paints over itself.
    El* SelRange(int lo, int hi, Rgba color);
    // The selections and carets of the cursors other than the active one.
    El* ExtraSelRanges(const Selection* ranges, int n);
    El* ExtraCarets(const int* offsets, int n, Rgba color);
    // Where the caret this element draws ended up, in window coordinates.
    // Written when the element is written back, so a completion or
    // code-action menu can read it in its own prepaint — the same frame —
    // and again when the caret is painted. A popover that reads it while
    // rendering still sees the previous frame.
    El* CaretOut(float* outX, float* outY);
    // Report where the bytes [lo, hi) of this run were painted.
    El* RangeOut(int lo, int hi, gpui::Bounds* out);
    El* Washes(const TextSpan* runs, int n);
    El* Underlines(const TextSpan* runs, int n);
    // fade_out highlights over this run: each range paints its colour and
    // any highlight background that much more transparent.
    El* Fades(const TextFade* runs, int n);
    // The fades El::Fades set, or null; `*n` is how many.
    const TextFade* FadesGet(int* n) const;
    // show_whitespaces: mark every space and tab of this run, measured
    // against its own shaped glyphs (see WhitespaceMarksVisit).
    El* Whitespaces(Rgba color);
    // indent_guides: guides for `indentCount` columns of leading whitespace,
    // one every `tabSize` columns, measured against this run's font (see
    // IndentGuideXs). Painted under the run's washes and glyphs.
    El* IndentGuides(Rgba color, int indentCount, int tabSize);
    El* Spans(const TextSpan* runs, int n);
    // Ranges are ordered, nonoverlapping UTF-8 byte offsets.
    El* Highlights(const TextHighlight* runs, int n);
    // The base direction this text run is laid out in; see TextDir. A run
    // whose direction differs from its first strong character's sets it.
    El* TextDirection(TextDir dir);
    // The marked range, which is drawn underlined in the text's own colour.
    El* MarkRange(int lo, int hi);
    El* Caret(int off, Rgba color, float width = 1,
              bool lineEndAffinity = false);
    El* Child(El* c);
    El* Bold();
    El* Semibold();
    El* Medium();
    El* Weight(FontWeight value);
    El* Mono();
    // font_family(name): the run draws in that family, cascading like the
    // rest of the text style, and in its default face where the family is
    // not installed. An empty name clears it back to the default.
    El* FontFamily(Str name);
    // The same with an id FontFamilyIntern already handed out.
    El* FontFamilyId(uint8_t family);
    El* FontFallbacks(const Str* families, int count);
    El* Underline();
    El* Strikethrough();
    El* Italic();
    El* Selectable();
    // TextView selection paints glyph extents. See glyphSelection.
    El* GlyphSelection();
    El* SelectionOwner(EntityId owner);
    // node.rs CustomBlockElement: this element is a block plugin. A drag
    // that touches its box selects all of `plain`. The markdown, when there
    // is any, is SelSrc()->pre.
    El* BlockPluginSelection(Str plain);
    // The Markdown this run came from, and whether it continues the run
    // before it rather than starting a line of its own.
    El* SelSrc(const SelSource* s, bool join);
    El* SelMap(const SelSourceMap* m);
    El* Wrap();
    El* Dashed();
    El* DashArray(float on, float off);
    El* Absolute();
    El* Fixed();
    // A window-wide popup can paint beyond an enclosing deferred overlay.
    El* Deferred(bool outsideParent = false);
    El* DeferredLayer(int layer);
    El* ZIndex(int z);
    El* AnchorBelow(float gap = 0);
    // `Positioner::side`: flip to the other side rather than clamping when
    // the anchored side has no room. Dropdowns say this; a popup placed at a
    // named corner does not.
    El* AnchorFlip(bool on = true);
    El* AnchorAbove(float gap = 0);
    El* AnchorCenterX();
    // `offset` is Popup::offset, outward from the trigger's edge. A Top() or
    // Bottom() on the same element is the surface's own relative top_1 /
    // bottom_1, applied on top of where the anchor put it.
    El* AnchorCorner(Anchor anchor, float margin = 4, float offset = 0);
    El* Top(float v);
    El* Left(float v);
    El* Bottom(float v);
    El* Right(float v);
    El* InsetS(float v, const App* app);
    El* InsetE(float v, const App* app);
    // Styled::inset_0: top, right, bottom and left all 0.
    El* Inset0();
    El* LeftRel(float frac);
    El* RightRel(float frac);
    El* TopRel(float frac);
    El* BottomRel(float frac);
    El* HoverBg(Background c);
    El* HoverFg(Rgba c);
    // .active(|style| style.bg(..)): the fill while the box is held down. It
    // wins over the hover fill, the way Rust refines the active style over
    // the hovered one.
    El* ActiveBg(Background c);
    // div().group("") and .group_hover(..): the group, and a descendant that
    // only paints while the pointer is inside it.
    // The press-focus opt-in above.
    El* FocusOnPress(bool v = true);
    // Unnamed group: descendants with GroupHoverBg / GroupHoverVisible paint
    // while the pointer is inside this box. A script's group(name) is the
    // overload below and does not set that bit.
    El* Group();
    // Names this element so a descendant GroupHover(style, name) follows the
    // pointer over the nearest ancestor with the same name.
    El* Group(Str name);
    // The styles applied while that named ancestor is hovered. A second call
    // replaces the first. Applied in PrepareEl from the previous frame's
    // bounds, so a size change reaches layout once the group has been laid
    // out. An empty name matches nothing.
    El* GroupHover(const struct StateStyle& s, Str name);
    // Applied while a press that started inside the named group is held.
    El* GroupActive(const struct StateStyle& s, Str name);
    El* GroupHoverVisible();
    // The other half of `group_hover`: a fill rather than a visibility, for a
    // strip that lights when the pointer is in the box around it.
    El* GroupHoverBg(Background c);
    // group_hover(|this| this.border_color(..)). The hovered colour is kept
    // in groupHoverBg; the fill flag stays clear, so the box does not fill.
    El* GroupHoverBorder(Rgba c);
    El* FocusId(int v);
    // `div().track_focus(&handle)`. The element is focusable, and what it is
    // focusable *as* is the handle the caller's state owns rather than
    // anything derived from the element's name.
    El* TrackFocus(FocusHandle handle);
    El* KeyContext(Str name);
    // on_action::<A>(..). The listener is called with an ActionEvent; setting
    // its `propagate` passes the action on outwards, which is cx.propagate().
    El* OnAction(uint32_t action, Listener fn);
    // `.on_click(|_, window, cx| window.dispatch_action(Box::new(Cancel), cx))`
    // — the click runs whatever the keyboard's binding for that action runs,
    // rather than the caller passing the same handler to both. The dispatch
    // starts at the focused element, not at this one, which is what makes a
    // dialog's Cancel button and its escape key one handler.
    El* OnClickAction(uint32_t action, int64_t arg = 0);
    El* OnClickActionAt(uint32_t action, FocusHandle focus, int64_t arg = 0);
    // div().on_key_down(..): the raw keystroke, offered to the focused element
    // and then out through the elements above it, before the keymap resolves
    // the chord to an action. It is what a field that is not a text editor
    // reads — an OTP input takes a digit and a backspace and nothing else, so
    // there is no action to bind and no `InputState` to hand the window. Both
    // halves of a keystroke arrive here: the key itself, and the character it
    // produced, with `ch` set and `vk` zero.
    El* OnKeyDown(Listener fn);
    // div().capture_key_down(..): the same keystroke in GPUI's Capture phase,
    // offered outermost first and before the focused field edits with it —
    // how a container keeps a keyboard contract over the controls inside it.
    // Clearing `propagate` is `window.prevent_default()` plus the stop: the
    // key goes no further.
    El* CaptureKeyDown(Listener fn);
    // div().on_key_up(..): the release, on the same focus path the press
    // walked. GPUI's `InteractiveElement::on_key_up`; the KeyEvent it carries
    // has `down` false and no character half.
    El* OnKeyUp(Listener fn);
    // div().on_modifiers_changed(..): a ModifiersChangedEvent, heard on the
    // focus path like the key listeners, so only while this element or one
    // inside it has focus. Every listener on the path hears it.
    El* OnModifiersChanged(Listener fn);
    // div().on_scroll_wheel(..): the gesture, before the scrolled box under
    // the pointer takes it. A handler that leaves `propagate` set lets the
    // scroll carry on, which is `cx.propagate()`.
    El* OnScrollWheel(Listener fn, bool wheelHitOnly = false);
    El* CaptureScrollWheel(Listener fn);
    // div().on_pinch(..): a pinch gesture over this element (PinchEvent)
    El* OnPinch(Listener fn);
    // A touch gesture that began over this element (GestureEvent). No Rust
    // twin.
    El* OnGesture(Listener fn);
    // Raw touch and pen contacts that begin over this element (TouchEvent).
    // No Rust twin.
    El* OnTouch(Listener fn);
    El* TabIndex(int v);
    // div().tab_group(). Pair it with TabIndex: children keep their own
    // indexes, and the group is where those stops sit among the rest.
    El* TabGroup();
    El* TabStop(bool v);
    // Opt into the component focus appearance. FocusId / TrackFocus alone do
    // not paint anything, matching GPUI's separation between focus routing
    // and the UI layer's explicit focus_ring_style.
    El* FocusRing(bool v = true);
    // styled::focus_style(.., line, ..): where this element's focus line goes
    // when it has no border and the theme's outer ring is off.
    El* FocusLineStyle(FocusLine line);
    // FocusLine::Inside(color): the line inset from the edge in `color`.
    El* FocusLineStyle(FocusLine line, Rgba color);
#ifndef NDEBUG
    // Styled::debug: a 1px red outline around this element, painted under
    // its background. A debug build's only, as upstream's is.
    El* Debug();
    // Styled::debug_below: the same outline around this element and every
    // element painted under it.
    El* DebugBelow();
#endif
    El* TrapId(int v);
    El* Tip(Str s, Str shortcut = {});
    // managed_tooltip_with_placement's preferred side, as the value of base's
    // `Placement`; see Style::tooltipPlacement. Does nothing without a Tip.
    El* TipPlacement(int placement);
    // tooltip_show_delay. -1 leaves TooltipDefaults. Does nothing without a
    // Tip.
    El* TipShowDelay(int ms);
    El* Id(Str s);
};

static_assert(sizeof(unsigned int) == 4,
              "El flags require a four-byte unsigned int");
// Style plus the optional lifecycle pointer. A debug build adds the
// source location div() records. on_long_press is one Listener (24 bytes
// on this ABI) beside the other pointer-sized handlers.
#ifdef NDEBUG
static_assert(sizeof(El) <= 1920,
              "keep El flags packed and members alignment-ordered");
#else
static_assert(sizeof(El) <= 1936,
              "keep El flags packed and members alignment-ordered");
#endif

enum class BtnKind : uint8_t {
    Default,
    Primary,
    Outline
};

El* ButtonEl(Arena* a, int clickId, Str label, BtnKind kind = BtnKind::Default);
El* ButtonSmall(Arena* a, int clickId, Str label, BtnKind kind, bool selected);

// div(). The call site is recorded in a debug build, as div()'s
// #[track_caller] does, for the debug label's secondary-click.
// GCC has no __builtin_COLUMN, so a column there is 0.
#if defined(__clang__) || defined(_MSC_VER)
#define GPUI_CALLER_COLUMN() __builtin_COLUMN()
#else
#define GPUI_CALLER_COLUMN() 0
#endif
El* Div(Arena* a, const char* file = __builtin_FILE(),
        int line = __builtin_LINE(), int column = GPUI_CALLER_COLUMN());
El* TextEl(Arena* a, Str s);

// ElementId::NamedInteger(name, ix) and ElementId::Integer(ix), as this
// tree spells every id: a name, here `name-ix` and `ix`, their Display
// forms, in `a`. A debug build remembers which strings were made so for
// the frame, so a debug element's label prints the id's Debug form.
Str ElementIdNamed(Arena* a, Str name, uint64_t ix);
Str ElementIdInteger(Arena* a, uint64_t ix);
// What ElementIdNamed / ElementIdInteger made `id` as this frame, in a debug
// build: 1 Integer, 2 NamedInteger (`*nameLen` the name's length), 0 a name.
int ElementIdKindOf(Str id, int* nameLen);
// Forget the frame's ids; the window does it as a frame starts.
void ElementIdFrameBegin();
// paint_debug_info's eprintln: "This element was created at:" and the call
// site, joined onto `cwd` when it is relative. In `a`.
Str DebugSourceMessage(Arena* a, Str cwd, const char* file, int line,
                       int column);
El* IconEl(Arena* a, IconName name);
El* IconEl(Arena* a, IconName name, float size);
// set_icon_resolver / resolve_icon_path. The hook is an application global.
// `fn` returns true and writes `*out` to draw a different asset; false keeps
// `path`. `*out` has to stay valid until IconPathResolve returns; a
// replacement is copied into `a` when one is given. An empty path is not
// offered. Icon::data (SVG source on the element) is not offered. A native
// menu reads the original path and does not ask.
using IconPathResolveFn = bool (*)(Str path, const App* app, void* user,
                                   Str* out);
void IconPathResolverSet(App* app, IconPathResolveFn fn, void* user);
Str IconPathResolve(Str path, const App* app, Arena* a);
// gpui's img(src): `alt` is what paints when the source will not decode.
// The size is the image's own unless W() / H() overrides it, and it is
// scaled down to fit the width it is given — object_fit(Contain) with
// max_w(relative(1.)), which is how node.rs renders a markdown image.
El* ImageEl(Arena* a, Str src, Str alt = {});
El* ImageEl(Arena* a, ImageSource source, Str alt = {});
El* ProgressEl(Arena* a, float value01to100, float barW, float barH);
// gpui's canvas(..): a box whose content is painted by the callback it is
// made with, where an element kind paints its own content: over the box's
// background, under its customPaint and its children. `data` is the
// callback's own. What is drawn there is the caller's: the charts of
// crates/ui are canvases, and the runtime knows none of them.
using CanvasPaintFn = void (*)(PaintCtx* ctx, El* e, void* data);
El* CanvasEl(Arena* a, CanvasPaintFn paint, void* data);
// The data of a canvas made with `paint`, and null for any other element:
// how the code that made a canvas knows one of its own.
void* CanvasData(const El* e, CanvasPaintFn paint);

// ─── paint / window ───────────────────────────────────────────────────────

struct PaintDismissScope {
    int focusId = 0;
    const PaintDismissScope* parent = nullptr;
};

struct HitRect {
    // Outside-press listeners that enclose the deferred popup containing
    // this hit. These ancestors still own the popup through mouse occlusion.
    const PaintDismissScope* popupDismissScope = nullptr;
    // FocusHandle: what a press on this box focuses. Until handles existed
    // this was always `id` — every focusable box derived both numbers from
    // one name — and a box tracking a handle is the first case where the two
    // differ.
    int focusId = 0;
    int id = 0;
    // The element's GlobalElementId (El::pathId), which names its hitbox
    // from one frame to the next.
    uint32_t pathId = 0;
    Bounds bounds = {};
    Func0 onClick;
    Listener listener;
    Listener onHover;
    Listener onMouseMove;
    Listener onMouseDown;
    Listener onMouseUp;
    Listener onLongPress;
    // Which pass of the chain each of the two was registered for.
    DispatchPhase mouseDownPhase = DispatchPhase::Bubble;
    DispatchPhase mouseUpPhase = DispatchPhase::Bubble;
    // The enclosing element that also recorded a hit rect, by index, or -1.
    // The chain a mouse event walks is this, not every box that happens to
    // contain the pointer — two absolutely placed siblings can overlap
    // without either being inside the other.
    int parent = -1;
    Listener onDragMove;
    DragPayload drag = {};
    Listener onMouseDownOut;
    Listener onMouseUpOut;
    // El::OnScrollWheel, carried through the hit test so the wheel can walk
    // the same chain a press does.
    Listener onScrollWheel;
    Listener captureScrollWheel;
    // El::OnPinch, the same way
    Listener onPinch;
    Listener onGesture;
    Listener onTouch;
    Str dropKind = {};
    Str alternateDropKind = {};
    Listener onDrop;
    CursorKind cursor = CursorKind::Arrow;
    // El::CustomCursor; wins over `cursor` where the platform can draw it.
    CursorImage* cursorImage = nullptr;
    // El::Tip. The overlay reads it when the pointer arrives, so it has to
    // survive the hit test rather than only the paint that drew it.
    Str tooltip = {};
    Str tooltipShortcut = {};
    int8_t tooltipPlacement = -1;
    int tooltipShowDelayMs = -1;
    // El::rootTooltip: the root view's own overlay shows it.
    bool rootTooltip = false;
    const LinkTooltipTarget* linkTooltip = nullptr;
    Str linkHoverUrl;
    EntityId linkHoverOwner;
    uint32_t linkHoverId = 0;
    SliderState* slider = nullptr;
    Axis sliderAxis = Axis::Horizontal;
    InputState* input = nullptr;
    // El::OnClickAction: the action a click dispatches, and what it carries.
    uint32_t clickAction = 0;
    int64_t clickActionArg = 0;
    int clickActionFocusId = 0;
    // El::StopClick: the click stops here rather than carrying on outwards.
    // `cx.stop_propagation()` in a handler, said on the element instead —
    // which is where a port whose listeners cannot wrap one another can say
    // it. A field's clear button is the case: pressing the × must not also be
    // a press on the trigger it sits in.
    bool stopClick = false;
    bool auxiliaryClick = false;
    bool auxiliaryRightClick = false;
    bool stopMouseDown = false;
    bool preventDefaultOnMouseDown = false;
    bool focusOnMouseDownBubble = false;
    bool suppressTextSelection = false;
    bool wheelHitOnly = false;
    bool keepTextSelection = false;
    bool textHoverCursor = false;
    // PaintCtx::paintLayer when this box was recorded. A popup painted over
    // the page must not pick up the I-beam of selectable text behind it.
    int paintLayer = 0;
    // The scene sorts whole contexts and remaps hit parents to match.
    int sceneContext = 0;
};

// One laid-out semantic element. `parent` is the nearest semantic ancestor,
// by index in the same Vec; visual-only boxes are skipped without flattening
// their semantic descendants out of the hierarchy. The action payload is a
// frame copy of the element behavior so an OS adapter can invoke it later.
struct PaintIdLink;

struct AccessibilityNode {
    uint32_t id = 0;
    uint32_t elementPath = 0;
    uint64_t identity = 0;
    bool liveChanged = false;
    int parent = -1;
    Bounds bounds = {};
    AccessibilityInfo info = {};
    Str elementName = {};
    // Recorded only for a window participating in the debug driver.
    const PaintIdLink* driverPath = nullptr;
    uint8_t actions = AccessibilityActionNone;
    // The first Expand or Collapse that changes state consumes this until
    // the next frame, so a duplicate request does not toggle twice.
    bool expandCollapseTaken = false;
    int clickId = 0;
    int focusId = 0;
    Func0 onClick = {};
    Listener listener = {};
    Listener accessibilityDefault = {};
    Listener accessibilityIncrement = {};
    Listener accessibilityDecrement = {};
    Func0 accessibilityIncrementDirect = {};
    Func0 accessibilityDecrementDirect = {};
    uint32_t clickAction = 0;
    int64_t clickActionArg = 0;
    int clickActionFocusId = 0;
    SliderState* slider = nullptr;
    InputState* input = nullptr;
    // UTF-8 offsets for a read-only document's whole-text selection.
    int textSelectionStart = -1;
    int textSelectionEnd = -1;
    AccessibilityDocumentSource document = {};
    bool documentTextChanged = false;
    bool documentSelectionChanged = false;
    // Inside the inspector's own panel (ElLifecycle::inspectorChrome).
    bool inspectorChrome = false;
    Str textExcerpt = {};
    int textExcerptStart = 0;
    // Document revision of the text this node gave an assistive client.
    uint64_t textGivenRevision = 0;
    // Folded ranges the given text left out. A later fold refuses selection.
    uint64_t textGivenFoldKey = 0;
};

struct AccessibilityLiveSnapshot {
    uint32_t id = 0;
    uint64_t textHash = 0;
};

struct AccessibilityIdentity {
    uint64_t key = 0;
    uint32_t id = 0;
    int index = 0;
};

struct AccessibilityDocumentRevision {
    uint32_t id;
    uint64_t text;
    uint64_t selection;
};

// A scrolled box the frame painted, and the scrollbar drawn down its right
// edge. Rust's scrollbar reaches its ScrollHandle directly; the offset here
// belongs to whichever view passed it in through El::ScrollY, so a press on
// the bar reports the offset it computed and the view stores it.
struct ScrollRect {
    int id = 0;
    Bounds bounds = {};
    float contentH = 0;
    float scrollY = 0;
    float contentW = 0;
    float scrollX = 0;
    // 0 means the painted track is the scroll viewport. A textarea sets the
    // vertical one to the unpadded content box: the track includes the
    // field's padding and the range does not. scrollbar.rs
    // scroll_viewport_size.
    float viewportW = 0;
    float viewportH = 0;
    float horizontalBarInset = 0;
    float horizontalBarEndInset = 0;
    ScrollbarMode mode = ScrollbarMode::Always;
    ScrollbarPlacement placement = ScrollbarPlacement::BottomRight;
    // Which of the two bars this box shows, from El::HideScrollbar and its
    // per-axis pair: a bar that is not painted is not there to grab either.
    bool barX = true;
    bool barY = true;
    // Whether the bar is on screen at all. A faded-out bar keeps its layout
    // and its band, and takes no press: `tracks_thumb_hover` and the disabled
    // hitbox in scrollbar.rs say the same thing.
    bool barVisible = true;
    float trackWidth = 16;
    float thumbWidth = 6;
    float thumbHoverWidth = 8;
    float thumbActiveWidth = 8;
    float thumbInset = 4;
    float thumbHoverInset = 4;
    float thumbActiveInset = 4;
    float thumbMinLength = 48;
    float thumbHoverMinLength = 48;
    float thumbActiveMinLength = 48;
    uint8_t maskAxes = 0;
    ScrollWheelAxis virtualListWheelAxis = ScrollWheelAxis::Any;
    const void* virtualListScrollKey = nullptr;
    // The hit-chain node made for a masked viewport. A topmost hit that is
    // not below this node occludes the mask, so wheel input must not reach the
    // scroller underneath it.
    int maskHit = -1;
    // The hit-chain node of the box itself, or of the nearest one around it.
    // A wheel on an occluding hit reaches only the scrollers below that hit.
    int ownerHit = -1;
    // Hits at this index and after were painted above the bar. An occluding
    // hit among them keeps the press and the hover; content under the bar
    // does not. -1 until the bar has been painted.
    int barHit = -1;
    Listener onScroll;
    // The text field this box scrolls, when it is one. An InputState is not
    // an entity and so cannot be the target of a Listener; the element names
    // the state the way El::BindInput does, and the bar writes the offset
    // straight onto it.
    InputState* input = nullptr;
};

// One scroll owner between a focused control and the root, recorded while
// that frame paints. The index is into the frame's scroll list.
struct RevealScrollSlot {
    int scrollIndex = 0;
    uint8_t axisX = 0;
    uint8_t axisY = 0;
};

// How far a keyboard-focused control has to move on one axis, in the same
// sign as a Rust scroll offset (positive brings a leading edge down into
// view). reveal_tab_focus.rs reveal_axis_shift.
float RevealAxisShift(float partStart, float partEnd, float viewStart,
                      float viewEnd);

const int kRevealScrollCap = 12;

// The focused control's painted box and the reveal scrollers outside it,
// outermost first. Lives until the next frame paints.
struct RevealFocusNote {
    int focusId = 0;
    Bounds bounds = {};
    Bounds clip = {};
    int scrollCount = 0;
    int scrollIndex[kRevealScrollCap] = {};
    uint8_t axisX[kRevealScrollCap] = {};
    uint8_t axisY[kRevealScrollCap] = {};
};

// The innermost revealFrame element whose children are painting: its box, its
// clip and how many reveal scrollers are outside it.
struct RevealFrame {
    bool set = false;
    Bounds bounds = {};
    Bounds clip = {};
    int scrollCount = 0;
};

// Paint of a revealTarget element. Copies the scroll stack around it, only
// the outermost `scrollCount` of it when that is not negative.
void WindowNoteRevealTarget(Window* win, int focusId, Bounds bounds,
                            Bounds clip, int scrollCount = -1);

// The scrollbar as it is drawn. THUMB_WIDTH is the thin one a fading
// `Scrolling` bar rests at; THUMB_ACTIVE_WIDTH is what every other mode draws,
// and what any bar grows to under the pointer or in a drag. THUMB_INSET is the
// margin either side, so the band a press counts in — Rust's WIDTH, 4*2+8 — is
// the wide thumb plus both insets.
const float kScrollbarThumbW = 6.f;
const float kScrollbarThumbActiveW = 8.f;
const float kScrollbarThumbMargin = 4.f;
const float kScrollbarBandW =
    kScrollbarThumbActiveW + kScrollbarThumbMargin * 2.f;

// What El::OnScroll hands its handler: the box that was scrolled and where it
// should now be. Positive-down, as El::ScrollY takes it.
struct ScrollEvent {
    int id = 0;
    float offsetY = 0;
    // The horizontal offset, for a box that scrolls both ways. A handler that
    // only scrolls down can ignore it; it is whatever it already was.
    float offsetX = 0;
};

// Part of the painted text, in document offsets.
struct SelRange {
    int lo = 0;
    int hi = 0;
};

// An element id on the way from the root to a run. `path` folds those around
// it, so two nodes with the same one share all of their ancestors.
struct TextIdNode {
    uint32_t path = 0;
    int parent = -1;
    int depth = 0;
};

struct TextHit {
    Bounds bounds = {};
    // A one-line inline fragment can hit above or below its glyph box.
    Bounds selectionBounds = {};
    // Where the text cursor shows for an inline-flow fragment: its share of
    // the line, inline code's padding included. Empty outside a flow.
    Bounds cursorBounds = {};
    Bounds contentMask = {};
    Str text;
    float font = 14;
    // ElTextWeight (weight, mono and font family bits) and style.lineHeight:
    // what the run was laid out with. A hit measured without them lands
    // against the default face's glyphs, words away under another family.
    uint16_t weight = 0;
    float lineH = 0;
    float maxW = 0;
    bool wrap = false;
    // The run's text_align, so a click lands where its lines were put.
    TextAlign align = TextAlign::Left;
    int docOff = 0;
    // SelectableText::DocumentOrder, when explicitDocumentOrder. Copy sorts
    // those runs by this instead of by paint order.
    uint64_t documentOrder = 0;
    bool explicitDocumentOrder = false;
    EntityId owner = {};
    // El::SelSrc, for a copy in SelectionFormat::Source. Null otherwise, and
    // then the run copies as its plain text in both formats.
    const SelSource* src = nullptr;
    // El::SelMap: the run's source segments, for a TextView's
    // selected_source_range. Null on a run that does not map to Markdown.
    const SelSourceMap* map = nullptr;
    // El::pathId and clickId: which element painted the run, from one frame
    // to the next.
    uint32_t pathId = 0;
    int clickId = 0;
    // The innermost element with an id around the run, in PaintCtx::textIds.
    int idNode = -1;
    // The box of the text it is laid out in, as wide as its line even where
    // the text is shorter.
    Bounds box = {};
    // Whether this run continues the one before it on the same line. A
    // paragraph is one `InlineState.text` in Rust; here it is a row of word
    // elements, and this is what keeps a copy of it on one line — in both
    // formats, since that is the document's shape and not its syntax.
    bool join = false;
    // A run with no text of its own that copies as its `src->pre` alone: an
    // inline image, which node.rs gives no selection (`Paragraph::text`
    // concatenates the children's text and an image child has none) but whose
    // `![alt](url)` `selected_source` emits when the selection runs into it.
    // It holds a place in the document order so the selection can reach it,
    // and copies as nothing in Plain.
    bool atom = false;
    // node.rs CustomBlockElement: copy `text` (plain) or `src->pre`
    // (source) whole when the drag touches `bounds`, never a slice of it.
    bool blockPlugin = false;
    // TextSelectionScopeId: the focus trap this run sits inside, 0 for the
    // page itself. A selection belongs to one scope, so a drag that started
    // in a dialog does not run on into the page behind it.
    int scope = 0;
    int containment = 0;
    // PaintCtx::paintLayer when this run was recorded. Cursor I-beam ignores
    // runs behind the stacking layer the pointer is actually in.
    int paintLayer = 0;
    // The markdown table cell this run painted in. A drag that starts in a
    // cell selects only there; runs outside it are not part of that gesture.
    bool inCell = false;
    Bounds cell = {};
    // A highlighted run's text geometry is shaped with its font ranges.
    const El* highlightedElement = nullptr;
    const El* paragraph = nullptr;
    // The hard line (selectionHardLine) this run was painted in. Triple
    // click stays inside it. Null selects the whole paragraph.
    const El* hardLine = nullptr;
    bool inlinePlugin = false;
};

struct PaintedTextSourceView {
    EntityId owner = {};
    uint64_t revision = 0;
    Bounds bounds = {};
    int first = 0;
    int end = 0;
};

// Shaped-text cache (see TextMeas* in Gpui.cpp). Opaque slots. Entries stay
// until the table is large, so a virtualized editor jumping around a file
// does not reshape every line it just left — and so EndFrame does not
// rebuild the table on every notch.
struct TextMeasCache {
    void* slots = nullptr;
    int cap = 0;
    int used = 0;
    uint32_t frame = 0;
    float dpi = 0;
};

// The 2D backend. Direct2D + DirectWrite on Windows, cairo + Pango on Linux;
// both are opaque here and only Paint_win.cpp / Paint_linux.cpp look inside.
// `PaintApp` is the process-wide half (factories, fonts), `PaintTarget` the
// per-window drawing surface.
struct PaintApp;
struct PaintTarget;

// What the inspector is looking at. GPUI's Inspector picks an element out of
// the window and shows where it came from; an element here has no source
// location — nothing takes `#[track_caller]` — so what it can say for itself
// is its id, the box layout gave it, and the style it was built with.
// The style fields the inspector's editor can name. Rust serialises the whole
// `StyleRefinement` with serde and parses it back; there is no reflection
// table here, so this is the subset written out by hand — the ones the panel
// already reports, plus the two colours and the opacity beside them.
enum StyleField : uint32_t {
    StyleFieldBg = 1u << 0,
    StyleFieldColor = 1u << 1,
    StyleFieldBorderColor = 1u << 2,
    StyleFieldPad = 1u << 3,
    StyleFieldGap = 1u << 4,
    StyleFieldRadius = 1u << 5,
    StyleFieldBorder = 1u << 6,
    StyleFieldFontSize = 1u << 7,
    StyleFieldWidth = 1u << 8,
    StyleFieldHeight = 1u << 9,
    StyleFieldOpacity = 1u << 10,
    // Not fields the inspector's editor offers — a hover colour is not a
    // property of the box, it is what the box becomes under the pointer — but
    // they are fields a StyleRefinement can name, and `state_style.h` names
    // them.
    StyleFieldHoverBg = 1u << 11,
    StyleFieldHoverFg = 1u << 12,
    StyleFieldActiveBg = 1u << 13,
    // One side each, because Rust's `.border_l_2()` names the left edge and
    // leaves the other three alone — a refinement that copied all four would
    // clear whatever the box already had on them.
    StyleFieldBorderT = 1u << 14,
    StyleFieldBorderB = 1u << 15,
    StyleFieldBorderL = 1u << 16,
    StyleFieldBorderR = 1u << 17,
    StyleFieldMargin = 1u << 18,
    // min_w / min_h / max_w / max_h, each with the relative(f) it may hold:
    // a Styled component's `min_h(px(320.))` refines its root box.
    StyleFieldMinWidth = 1u << 19,
    StyleFieldMinHeight = 1u << 20,
    StyleFieldMaxWidth = 1u << 21,
    StyleFieldMaxHeight = 1u << 22,
    // box_shadow. A hover that sets `shadow([])` must copy a count of zero
    // so the shadows that were there are cleared.
    StyleFieldShadow = 1u << 23,
    // Text style a list marker or a blockquote can name. Weight, the mono
    // face and a family id cascade; a table that sets its own size still
    // measures with the face and weight it inherited.
    StyleFieldFontWeight = 1u << 24,
    StyleFieldFontMono = 1u << 25,
    StyleFieldFontFamily = 1u << 26,
    StyleFieldFontFeatures = 1u << 27,
    StyleFieldItalic = 1u << 28,
    StyleFieldUnderline = 1u << 29,
    StyleFieldStrike = 1u << 30,
    StyleFieldFontFallbacks = 1u << 31
};

// StyleRefinement::refine, over the fields `fields` names and no others. The
// inspector's live edit and a control's semantic state are both refinements
// of a whole style, so they go through the same place.
void StyleApplyFields(Style* into, const Style& over, uint32_t fields);

// A live style override, which is what Rust's DivInspector writes back into
// the `StyleRefinement` of the element it took over. The tree is rebuilt every
// frame and its `El`s go with it, so the override is keyed by the element's
// click id and applied on the way through layout. One table, since there is
// one inspector.
void StyleOverrideSet(int clickId, uint32_t fields, const Style& style);
void StyleOverrideClear(int clickId);
void StyleOverrideClearAll();
// Patches `e->style` in place with whatever is on file for its click id.
void StyleOverrideApply(El* e);

struct InspectorPick {
    int id = 0;
    Str elId = {};
    // The whole style the element was built with, which is what the editor
    // serialises and what Reset puts back.
    Style style = {};
    Bounds bounds = {};
    // The kind of element, as El::kind reads it.
    int kind = 0;
    int depth = 0;
    bool hasBg = false;
    Rgba bg = {};
    float pad = 0;
    float gap = 0;
    float radius = 0;
    float border = 0;
    bool row = true;
    float font = 0;
    // The text a Text element holds, so a picked label says which one it is.
    Str text = {};
    // The element's path when it is named and carries an accessibility role,
    // which is what names its AccessibilityNode. An anonymous child shares
    // its parent's path, so it records none rather than borrow that node.
    uint32_t accessibilityPath = 0;
};

// window.toggle_inspector / Inspector::is_picking. The panel is the caller's
// to render — `component::Inspector` is the one this tree ships — and this is
// the state it reads.
struct InspectorState {
    bool on = false;
    bool picking = false;
    bool hasPick = false;
    InspectorPick pick = {};
    // A press while picking names the element it landed on, but the frame
    // that painted last was aimed at wherever the pointer was then. The pick
    // is settled on the next frame instead, against the press itself.
    bool pending = false;
    float pendingX = 0;
    float pendingY = 0;
};

namespace scene {
struct State;
}

// One element id on the path the paint walk is down: the ids of the
// elements around the one painting, innermost first. GPUI keeps them as the
// element id stack a GlobalElementId is taken from; this tree folds them into
// `El::pathId`, so a debug build keeps the names while it paints.
struct PaintIdLink {
    // A name, or with `view` valid ElementId::View for the view whose
    // element this is.
    Str id = {};
    EntityId view = {};
    const PaintIdLink* parent = nullptr;
    uint64_t idNumber = 0;
    bool idHasNumber = false;
};

// `format!("{global_id:?}")`: the path `chain` names, outermost first, in
// GlobalElementId's Debug form --
// `GlobalElementId([View(EntityId(1v1)), Name("a"), Name("b")])`. In `a`.
Str PaintIdChainDebug(Arena* a, const PaintIdLink* chain);

// How many named groups one frame remembers. A descendant past this cap
// does not see its group until one of these leaves the tree.
static constexpr int kNamedGroupCap = 64;

// One named group's box from the frame that just laid out. `idHash` is the
// element's own id when it has one (a virtual-list row's), else 0 and the
// tree path is the identity. No owned string: the name lives on the element.
struct NamedGroupBound {
    uint64_t path = 0;
    uint32_t idHash = 0;
    float x = 0;
    float y = 0;
    float w = 0;
    float h = 0;
};

// A named group the prepare walk is inside. `name` points at the frame arena.
struct NamedGroupFrame {
    Str name = {};
    bool hovered = false;
    bool active = false;
};

// A top-level block can contribute exact Markdown when a selection extends
// into the blocks on both sides, even if this block painted no text hits.
struct SelectionSourceBlock {
    Str source;
    EntityId owner;
    int scope;
    int firstHit;
    int endHit;
    int start;
    int end;
    int index = -1;
    int containment = 0;
};

struct TextContainmentRegion {
    Bounds bounds;
    int id;
    int depth;
    int afterChildHits;
};

struct TextSelectionReflow;

struct RetainedFrame;
struct PaintCtx {
    RetainedFrame* retained = nullptr;
    App* app = nullptr;
    Window* window = nullptr;
    PaintApp* pa = nullptr;
    PaintTarget* rt = nullptr;
    // The test platform's frame (WindowDrawFrameHeadless): no target is
    // bound, and the tree is still walked as if one were — every element
    // records its hit rect, focus and geometry, and every drawing call finds
    // `rt` null and draws nothing.
    bool headless = false;
    // The following present only advances retained SVG rotations.
    bool sceneReplayOnly = false;
    // WinOpts::transparent: the frame starts from nothing instead of the
    // theme's background, and the target keeps each pixel's alpha.
    bool transparent = false;
    // The recorded and previous frames, damage history and retained path
    // geometry belong to this target's window. Opaque here so the portable
    // public drawing context does not expose the scene implementation.
    scene::State* sceneState = nullptr;
    // Window::element_opacity: the Style::opacity of everything this element
    // is inside, multiplied together. Every colour painted is faded by it, so
    // a subtree fades as one thing rather than each of its boxes separately.
    float opacity = 1;
    float dpi = 96;
    // Device pixels per DIP of the frame being drawn. Not dpi / 96 on macOS,
    // where dpi stays 96 on a Retina display. 0 when no window draws.
    float deviceScale = 0;
    float viewW = 0;
    float viewH = 0;
    // Window::client_inset. A client-decorated Root writes its shadow inset
    // while building; Positioner adds it only on untiled client-decorated
    // edges, matching WindowBorder's per-side padding.
    float clientInset = 0;
    int hoverId = 0;
    // Which drop target the pointer is over and what is being dragged, so a
    // `DragOver` refinement can be resolved beside the hover one. GPUI reads
    // the same pair off the window in `compute_style`.
    int dragOverId = 0;
    Str dragKind = {};
    // The element holding the press, which is what `Style::activeBg` is
    // matched against — GPUI's `clicked_state.element`. It is the id the
    // press landed on for as long as the button is down, and 0 otherwise,
    // so it does not follow the pointer the way hoverId does.
    int activeId = 0;
    // Whether the pointer is inside the nearest enclosing `Group()` box,
    // pushed down as the tree paints the way element opacity is.
    bool groupHovered = false;
    // Named groups around the element being prepared, innermost last.
    // A group_hover matches the nearest frame with its name. The stack is
    // only live during PrepareEl; the names point at the frame arena.
    NamedGroupFrame namedGroups[kNamedGroupCap] = {};
    int namedGroupDepth = 0;
    int focusId = 0;
    // window.focus_generation: bumped every time the focus moves, so a
    // keystroke can tell that it stayed put without holding onto the element.
    int focusGen = 0;
    // How many debug_below elements the paint walk is inside: GPUI's
    // DebugBelow global, set while one of them and its children paint.
    int debugBelow = 0;
    // The ids around the element painting, in a debug build, for the id a
    // hovered debug element prints over itself.
    const PaintIdLink* idChain = nullptr;
    // Where the pointer is, which is what a Hover-mode scrollbar consults.
    float mouseX = -1;
    float mouseY = -1;
    // The scrolled box whose bar is being dragged, and which of its two. A
    // dragged thumb wears the same appearance a hovered one does — Rust's
    // `dragged_axis` — and the pointer may be nowhere near it by then, so the
    // drag has to reach the paint pass rather than being inferred from where
    // the pointer is.
    int scrollDragId = 0;
    bool scrollDragHorizontal = false;
    // Something painted this frame is part-way through a transition and wants
    // the window back: a Scrolling scrollbar fading out. The window asks for
    // an animation frame once, after the tree has painted, rather than each
    // fading bar asking for itself.
    bool wantsAnimFrame = false;
    // The enclosing hit rect while the tree paints, which is what a hit rect
    // records as its parent.
    int hitParent = -1;
    // GPUI's current ContentMask, projected onto hitboxes as well as drawing.
    // Overflow and TextView's whole-line clamp intersect this on the way down
    // the paint tree, so content hidden by a viewport cannot still be clicked.
    Bounds hitMask = {};
    bool hasHitMask = false;
    // The inspector picking an element: every box under the pointer overwrites
    // this as it paints, so the deepest one wins — which is the one a click
    // would land on.
    bool picking = false;
    bool pickHit = false;
    // How deep in the tree the element being painted is, which is what the
    // pick prefers on: an overlay layer painted last is not the element under
    // the pointer just because it went down after everything else.
    int paintDepth = 0;
    // Which root stacking layer the tree is painting in. The scene nests
    // per-element contexts beneath it and sorts siblings by z-index.
    int paintLayer = 0;
    // How good a candidate the pick so far was: 2 for an element with an id,
    // 1 for one that draws something, so an unnamed label inside a button
    // does not stand in front of the button.
    int pickTier = 0;
    InspectorPick pick = {};
    Vec<HitRect> hits;
    struct MouseObserver {
        Bounds bounds;
        Listener move;
        Listener up;
    };
    Vec<MouseObserver> mouseObservers;
    bool hasLinkTooltipHits = false;
    bool hasLinkHoverColorHits = false;
    uint32_t hoveredTextLink = 0;
    uint32_t nextTextLinkHoverId = 0;
    // Deferred/fixed roots gathered during the normal paint walk.
    struct DeferredPaint {
        El* element;
        const PaintDismissScope* dismissScope;
        const El* paragraph;
        const El* hardLine;
        int containment;
        int containmentDepth;
    };
    Vec<DeferredPaint> deferredPaint;
    struct NativeSurfacePaint {
        void (*finish)(void* user, const Bounds* overlayBounds, int count);
        void* user;
        int firstOverlay;
    };
    Vec<NativeSurfacePaint> nativeSurfacePaints;
    Vec<Bounds> nativeOverlayBounds;
    const PaintDismissScope* dismissScope = nullptr;
    const PaintDismissScope* popupDismissScope = nullptr;
    Vec<ScrollRect> scrolls;
    // Scroll boxes whose extent the widget computes itself (a virtual list, a
    // text document, a mask over someone else's scroller): taffy's overflow
    // rect covers only what they drew, so layout must not clamp their offset
    // to it. Marked while the frame is built; cleared with scrolls.
    Vec<TextHit> texts;
    ArenaVec<EntityId> textViewSelectionReports;
    Vec<TextHit> textSourceHits;
    Vec<PaintedTextSourceView> textSourceViews;
    int textSourceView = -1;
    Vec<SelectionSourceBlock> selectionSourceBlocks;
    Vec<const El*> ownScrollExtent;
    const El* selectionParagraph = nullptr;
    const El* selectionHardLine = nullptr;
    int textContainment = 0;
    int textContainmentDepth = 0;
    Vec<TextContainmentRegion> textContainmentRegions;
    // Markdown table cells painted this frame, innermost last while painting.
    Vec<Bounds> tableCells;
    Bounds tableCell = {};
    int tableCellDepth = 0;
    // The fields this frame painted, outermost box first, so a press can find
    // the one it landed in. A hit rect would shadow the click on the box
    // around it; these are a list of their own for the same reason GPUI
    // installs the editor's mouse handlers beside the container's, not
    // instead of them.
    Vec<InputState*> inputs;
    int textDocLen = 0;
    // The elements with ids painted this frame, each with the one around it.
    Vec<TextIdNode> textIds;
    int textIdNode = -1;
    int selA = -1;
    int selB = -1;
    // What of the text between selA and selB is selected, in order, where
    // that is not all of it: a drag passes beside text. Null otherwise.
    const Vec<SelRange>* selRanges = nullptr;
    // A frame-owned projection prepared from the previously painted range.
    const TextSelectionReflow* selectionReflow = nullptr;
    bool paintVirtualSelection = false;
    // Which scope the range above belongs to; -1 paints it wherever it
    // falls, which is what a caller that knows of no scopes wants.
    int selScope = -1;
    int selContainment = -1;
    bool selAnchorFollowsText = false;
    // Window selection endpoints in the same coordinates as TextHit::bounds.
    // A block plugin is selected from these, not from a character offset.
    float selX0 = 0;
    float selY0 = 0;
    float selX1 = 0;
    float selY1 = 0;
    bool selPoints = false;
    // Nested block-plugin boxes. Their children are the picture; the box
    // hit is the selection, so those children do not register runs.
    int blockPluginDepth = 0;
    TextMeasCache textCache;
    // Optional ranges supplied only for the duration of TextLayoutNew. A
    // host paint adapter can shape them with its existing text API.
    TextFontRanges textFontRanges;

    PaintCtx() = default;
};

// One Inline's laid-out vertical extent. These helpers are public so the
// whole-line rule can be tested independently of a platform text backend.
struct LineSpan {
    float top = 0;
    float bottom = 0;
    float lineHeight = 0;
};

// Rust's line_safe_clip_bottom. True means `outBottom` is a tighter clip than
// boxBottom; false leaves the ordinary box-edge overflow clip in force.
bool LineSafeClipBottom(const LineSpan* spans, int count, float boxBottom,
                        float contentBottom, float* outBottom);

// TabStopMap path: each enclosing tab group, then this handle's tab_index.
// GPUI keeps six; eight covers the nests this tree builds.
inline constexpr int kFocusTabPathMax = 8;

struct FocusRect {
    int id = 0;
    int trapId = 0;
    int tabIndex = 0;
    int tabPath[kFocusTabPathMax] = {};
    int tabPathLen = 0;
    bool tabStop = true;
    bool focusOnPress = false;
    // The text field whose handle this is: the element tracks its state's
    // handle and is bound to the state, which is upstream's InputState
    // element. Moving the focus here is what InputState::on_focus hears.
    InputState* input = nullptr;
    // Where this element sits in the frame's dispatch list. Rust walks the
    // real tree to find what is above a focused handle; the tree here is gone
    // by the time a key arrives, so the walk is recorded while it is still
    // there — see DispatchNode.
    int dispatchIx = 0;
    Bounds bounds = {};
    // Increment/decrement semantics inherited from the nearest ancestor.
    // A spinbutton puts them on its frame while its editor owns focus.
    Listener accessibilityIncrement = {};
    Listener accessibilityDecrement = {};
    Func0 accessibilityIncrementDirect = {};
    Func0 accessibilityDecrementDirect = {};
};

// Width of the ring drawn outside a focused element's border.
inline constexpr float kFocusRingWidth = 3.f;

enum class FocusTrapEntry : uint8_t {
    Default,
    Initial,
    Preserve,
};

// One key context or one action handler, recorded in tree order. `subtreeEnd`
// is one past the last node of the element's whole subtree, so a node is
// above position `p` exactly when it was written before `p` and its subtree
// still has not closed: that is an ancestor test that does not care whether
// the elements in between contributed nodes of their own. Walking backwards
// from `p` visits them innermost first, which is the order Rust reads a
// dispatch path in.
struct DispatchNode {
    int subtreeEnd = 0;
    // 0 at the window root. An unfocused dispatch stands just after the
    // depth-0 nodes so a menu action still reaches the root's on_action.
    int depth = 0;
    uint32_t context = 0;
    uint32_t action = 0;
    Listener fn = {};
};

// ─── UTF-8 scanning ───────────────────────────────────────────────────────
//
// What text_boundary.rs and the input engine both walk the text with. A byte
// that is not valid UTF-8 counts as one character of its own value: every
// caller only asks which class it lands in, and every stray byte lands in the
// same one.

// crates/base/src/text_boundary.rs CharacterKind.
enum class CharKind : uint8_t {
    Word,
    Whitespace,
    Newline,
    Other
};

// `CharKindOf` and `Utf8ClipLeft` are text_boundary.rs's own and live in
// `base/text_boundary.h`; the `char` iteration Rust gets from `str`, which
// every caller of either needs first, is base's `Utf8At` / `Utf8Prev`.

// ─── rope ─────────────────────────────────────────────────────────────────
//
// crates/base/src/input/base/rope_ext.rs. Rust's input holds its document in a
// `ropey::Rope` and reaches it through the `RopeExt` trait; here the document
// is a flat UTF-8 buffer and the trait's methods are these functions over a
// `Str`. An input holds a form field or a page of code, not a file, so the
// piece table a rope buys is machinery with nothing to do.

// sum_tree::Bias: which side of a character an offset that lands inside one
// is pulled to.
enum class Bias : uint8_t {
    Left,
    Right
};

// rope_ext.rs Point — a row and a byte column inside it, not a position on
// screen. Named the way Rust names it; gpui::Point is the geometry one.
struct RopePoint {
    int row = 0;
    int column = 0;
};

// Into the text, then to a character boundary on the named side.
int RopeClipOffset(Str text, int offset, Bias bias);
// char_at: the codepoint at `offset`, and how many bytes it took. 0 when the
// offset is past the end — Rust's `None`.
int RopeCharAt(Str text, int offset, uint32_t* out);
int RopeLinesLen(Str text);
int RopeLineStartOffset(Str text, int row);
int RopeLineEndOffset(Str text, int row);
// slice_line: the row without its newline.
Str RopeSliceLine(Str text, int row);
int RopeLineLen(Str text, int row);
RopePoint RopeOffsetToPoint(Str text, int offset);
int RopePointToOffset(Str text, RopePoint point);
int RopeOffsetUtf16ToOffset(Str text, int offsetUtf16);
int RopeOffsetToOffsetUtf16(Str text, int offset);
int RopeCharIndexToOffset(Str text, int charIndex);
int RopeOffsetToCharIndex(Str text, int offset);

// ─── input ────────────────────────────────────────────────────────────────
//
// crates/base/src/input/base. Rust's engine is one `InputBaseState<M>`
// parameterized by a compile-time mode marker (`InputMode`, `TextareaMode`,
// `EditorMode`) so a method that only makes sense for one of them does not
// exist on the others. There are no traits to bound here, so the marker is a
// runtime `InputKind` and the methods that would not compile in Rust return
// early instead — `InputMoveVertical` on a single-line field, say.

// gpui_component::input::InputEvent.
enum class InputEventKind : uint8_t {
    Change,
    PressEnter,
    Focus,
    Blur
};

struct InputEvent {
    InputEventKind kind = InputEventKind::Change;
    // PressEnter { secondary, shift }.
    bool secondary = false;
    bool shift = false;
};

// cursor.rs Selection: a byte range into the text. Empty means the caret sits
// at `start`, with nothing selected.
struct Selection {
    int start = 0;
    int end = 0;

    int Len() const { return end > start ? end - start : 0; }
    bool IsEmpty() const { return start == end; }
    bool Contains(int offset) const { return offset >= start && offset < end; }
};

inline Selection SelectionAt(int offset) {
    return Selection{offset, offset};
}

// cursor.rs CursorSelection: one of a multi-line field's cursors. The active
// one is spread over InputState::selectedRange / selectionReversed /
// preferredColumn / preferredX; the others are kept in this shape in
// InputState::extraCursors, and an undo step records all of them. Rust's
// CursorId is what keeps the active one at the front through a merge; the
// active one has its own slot here, so an index does the same.
struct CursorSelection {
    Selection range = {};
    bool reversed = false;
    // column_anchor: the column and x a vertical walk aims at, -1 for none.
    int preferredColumn = -1;
    float preferredX = -1;

    int Cursor() const { return reversed ? range.start : range.end; }
    bool IsEmpty() const { return range.IsEmpty(); }
};

// undo_manager.rs EditIntent. What kind of edit produced a change, which is
// what decides whether two of them coalesce into one undo step.
enum class EditIntent : uint8_t {
    Typing,
    Backspace,
    DeleteForward,
    Atomic
};

// change.rs Change. Rust's owns two `String`s; these are heap `Str`s the
// transaction that holds them frees.
struct TokenDelta;

// A pair the editor inserted, as UTF-8 ranges. auto_close.rs AutoClosedPairs.
struct AutoClosedPairRange {
    int openStart = 0;
    int openEnd = 0;
    int closeStart = 0;
    int closeEnd = 0;
};

struct Change {
    Selection oldRange = {};
    Str oldText = {};
    Selection newRange = {};
    Str newText = {};
    Selection selBefore = {};
    Selection selAfter = {};
    TokenDelta* tokenDelta = nullptr;
};

// One undo step. Rust's holds a `Vec<Change>`; a `Vec<T>` here is memcpy-only
// and this lives inside another `Vec`, so the change list is a plain owned
// array the manager grows and frees by hand.
struct UndoTransaction {
    EditIntent intent = EditIntent::Atomic;
    Change* changes = nullptr;
    int len = 0;
    int cap = 0;
    // last_batch_len: how many of `changes` the latest batch added, which is
    // the set a following batch has to line up with to coalesce.
    int lastBatchLen = 0;
    // recorded_changes: how many changes were recorded into this step. A run
    // of single-cursor keystrokes is merged into one change, so this, not
    // `len`, decides when the step is full.
    int recordedChanges = 0;
    // selections_before / selections_after: every cursor around the step,
    // recorded by a multi-cursor edit so an undo puts all of them back. Owned
    // arrays; null when the step was made with one cursor and the Change's
    // own selBefore / selAfter say everything.
    CursorSelection* selsBefore = nullptr;
    int nSelsBefore = 0;
    CursorSelection* selsAfter = nullptr;
    int nSelsAfter = 0;
    // AutoClosedPairs snapshots. Rust stores them on the transaction so
    // undo/redo restore which closers the editor inserted.
    AutoClosedPairRange* pairsBefore = nullptr;
    int nPairsBefore = 0;
    AutoClosedPairRange* pairsAfter = nullptr;
    int nPairsAfter = 0;
};

// undo_manager.rs UndoManager. Every edit makes a transaction; adjacent
// compatible ones coalesce until something breaks the run — a cursor move, a
// paste, a blur. IME composition brackets its callbacks with Begin/Commit.
struct UndoManager {
    Vec<UndoTransaction> undos;
    Vec<UndoTransaction> redos;
    bool enabled = true;
    bool ignoring = false;
    // transaction_depth: how many begin_transaction brackets are open. Only
    // the outermost commit pushes, so a multi-cursor edit that brackets its
    // own batch inside a delete's bracket stays one step.
    int transactionDepth = 0;
    // PendingTransaction: what an open bracket has collected so far. Rust
    // keeps a Vec<Change> in it; this is the same transaction shape the
    // stacks hold, pushed whole on commit.
    UndoTransaction pending = {};
    // pending_intent: what the next replace should record itself as. Taken by
    // the edit that follows.
    bool hasPendingIntent = false;
    EditIntent pendingIntent = EditIntent::Atomic;
    bool coalescingBoundary = false;
    double groupIntervalMs = -1;
    double lastChangedAt = -1;

    ~UndoManager();
};

void UndoRecordTransaction(UndoManager* m, Change change, EditIntent intent);
void UndoBeginTransaction(UndoManager* m);
// begin_transaction_with: a bracket that commits with this intent, so one
// keystroke across several cursors coalesces with the next the way a single
// cursor's typing does.
void UndoBeginTransactionWith(UndoManager* m, EditIntent intent);
// record_selections: every cursor around the bracket being built, or around
// the latest step when none is open. The before side keeps the first one
// recorded, so a coalescing run still undoes to where it began.
void UndoRecordSelections(UndoManager* m, const CursorSelection* before,
                          int nBefore, const CursorSelection* after,
                          int nAfter);
void UndoCommitTransaction(UndoManager* m);
// begin_group: open an undo group for a caller that spans several events. The
// cursors are recorded here because edits made inside an open bracket don't
// record their own, so undo can only restore the cursors from the moment the
// group opened.
void UndoBeginGroup(UndoManager* m, const CursorSelection* sels, int n);
// end_group: close the innermost group. Without an open one this does nothing,
// which is also the case after an undo or a redo closed it.
void UndoEndGroup(UndoManager* m, const CursorSelection* sels, int n);
// The maximum pause between compatible transactions. A negative interval
// keeps the default unlimited grouping; zero keeps transactions separate.
void UndoSetGroupInterval(UndoManager* m, double milliseconds);
void UndoBreakCoalescing(UndoManager* m);
// Suspend or resume history. The recorded steps stay while history is
// suspended, so they are still there when it resumes. An edit made in between
// is not recorded and leaves them stale: it has to call UndoDiscardSteps.
void UndoSetEnabled(UndoManager* m, bool enabled);
// Whether an edit made now, while history is suspended, would leave recorded
// steps that no longer match the document.
bool UndoHasSuspendedSteps(const UndoManager* m);
// Drop every recorded step, keeping any open transaction.
void UndoDiscardSteps(UndoManager* m);
void UndoSetIgnoring(UndoManager* m, bool ignoring);
bool UndoIsIgnoring(const UndoManager* m);
void UndoClear(UndoManager* m);
// undo() / redo(). Rust clones the change list out; the transaction lives on
// the other stack either way, so these hand back the one that moved and the
// caller walks it — backwards for an undo, forwards for a redo. Null when the
// stack is empty.
const UndoTransaction* UndoPopUndo(UndoManager* m);
const UndoTransaction* UndoPopRedo(UndoManager* m);

// mask_pattern.rs MaskToken. `Sep` carries its character, which the pattern
// string holds, so this is the tag alone.
enum class MaskToken : uint8_t {
    Digit,         // 9  — [0-9]
    Letter,        // A  — [a-zA-Z]
    LetterOrDigit, // # — [a-zA-Z0-9]
    Any,           // *  — any character
    Sep            // anything else, matching only itself
};

enum class MaskKind : uint8_t {
    None,
    Pattern,
    Number
};

// mask_pattern.rs MaskPattern. Rust keeps the parsed `Vec<MaskToken>` beside
// the pattern; a token is a pure function of its character, so the pattern
// string is the whole state and `MaskTokenAt` reads it.
struct MaskPattern {
    MaskKind kind = MaskKind::None;
    // Pattern: owned, freed by MaskPatternFree.
    Str pattern = {};
    // Number: the group separator, 0 for None.
    uint32_t separator = 0;
    // Number: how many fraction digits to keep, -1 for None.
    int fraction = -1;
};

// `(999)999-9999`, `AAAA-99-####`, `*999*`.
MaskPattern MaskPatternNew(Str pattern);
MaskPattern MaskPatternNumber(uint32_t separator);
void MaskPatternFree(MaskPattern* p);
// The token at character index `pos`, and its separator character. False when
// the pattern has no token there.
bool MaskTokenAt(const MaskPattern& p, int pos, MaskToken* out, uint32_t* sep);
bool MaskIsNone(const MaskPattern& p);
bool MaskIsValid(const MaskPattern& p, Str maskText);
bool MaskIsValidAt(const MaskPattern& p, uint32_t ch, int pos);
// mask(): 123456789 through `(999)999-999` is `(123)456-789`.
Str MaskApply(Arena* a, const MaskPattern& p, Str text);
// unmask(): the original text back out of a masked one.
Str MaskUnapply(Arena* a, const MaskPattern& p, Str maskText);
// The cue a pattern shows when empty: `(___) ___-____`. Empty for the other
// two kinds, which is Rust's `None`.
Str MaskPlaceholder(Arena* a, const MaskPattern& p);
// normalize_number_input: full-width and CJK number characters folded to
// their ASCII equivalents, so `123。5` reaches the parser as `123.5`.
Str NormalizeNumberInput(Arena* a, Str text);

// gpui platform.rs. What a software keyboard shows on its enter key. The
// variants are the HTML enterkeyhint set. Unspecified means emit no hint.
enum class TextInputAction : uint8_t {
    Unspecified,
    Enter,
    Done,
    Go,
    Next,
    Previous,
    Search,
    Send,
};

// How a software keyboard capitalizes. None is the default.
enum class Autocapitalize : uint8_t {
    None,
    Words,
    Sentences,
    Characters,
};

// The assistance a platform IME should give the focused field. The default
// disables all of it and requests no particular action key.
struct TextInputConfiguration {
    bool autocorrect = false;
    Autocapitalize autocapitalize = Autocapitalize::None;
    bool suggestions = false;
    TextInputAction inputAction = TextInputAction::Unspecified;
};

// kind.rs. Which of the three states this is. Rust fixes it at the type level;
// `InputIsMultiLine` is its `MULTI_LINE` associated constant.
enum class InputKind : uint8_t {
    Input,
    Textarea,
    Editor
};

// mode.rs LayoutMode. How the input lays its text out — rows and growth. Not
// the same question as `InputKind`: an auto-growing textarea capped at one row
// is still multi-line, which is the bug Rust split these two apart to fix.
enum class LayoutModeKind : uint8_t {
    PlainText,
    AutoGrow,
    CodeEditor
};

struct LayoutMode {
    LayoutModeKind kind = LayoutModeKind::PlainText;
    int rows = 1;
    int minRows = 1;
    int maxRows = 0; // 0 = usize::MAX
    // TabSize::default(): two spaces, in every mode that indents.
    int tabSize = 2;
    bool hardTabs = false;
    bool lineNumber = true;
    // LayoutMode::CodeEditor { folding }. Rust defaults it on and the story
    // turns it off; it is off here until something asks, because a plain
    // textarea has no gutter to hang the chevrons in.
    bool folding = false;
    // LayoutMode::CodeEditor { active_line_only_when_focused }: an editor
    // without focus (its own or an owned popup's) shows no active line.
    // Off, as in Rust. Kept whatever the kind, since a façade may make the
    // state a code editor only at render; the query below gates on the kind.
    bool activeLineOnlyWhenFocused = false;
};

// LayoutMode::is_folding(): a code editor, with folding left on.
bool LayoutModeIsFolding(const LayoutMode& m);
// LayoutMode::is_active_line_only_when_focused(): a code editor that opted in.
bool LayoutModeIsActiveLineOnlyWhenFocused(const LayoutMode& m);

void LayoutModeSetRows(LayoutMode* m, int rows);
int LayoutModeRows(const LayoutMode& m);
int LayoutModeMinRows(const LayoutMode& m);

// state.rs InputBaseState. The text a themed Input is bound to, everything
// ─── auto-scroll (crates/base/src/auto_scroll.rs) ─────────────────────────
//
// A drag that reaches the edge of a scrolling box keeps scrolling it while
// the pointer stays there, faster the further out it goes. Rust drives it
// with a 16 ms background task per state; here the frame loop is that clock,
// so what a state carries is only the delta in force and where the pointer
// was — the arithmetic is `AutoScrollComputeDelta` and is the same either way.
// It lives beside InputState because that is what holds one; the logic is in
// src/base/auto_scroll.cpp, the way the rest of the input engine is.

// MIN_SPEED and MAX_SPEED, in DIPs per tick.
const float kAutoScrollMinSpeed = 12.f;
const float kAutoScrollMaxSpeed = 64.f;
// INNER_ZONE: the trigger starts this far *inside* the box, so a drag still
// scrolls in a full-screen window where the pointer cannot get outside the
// element at all.
const float kAutoScrollInnerZone = 16.f;
// OUTER_RAMP: how far past the edge reaches MAX_SPEED. The ramp is the two
// added together, which is what makes one smooth curve with no flat part.
const float kAutoScrollOuterRamp = 80.f;

// compute_delta: how far a pointer at `y` should move the box, positive
// toward the bottom. False inside the dead zone, where nothing scrolls.
bool AutoScrollComputeDelta(float y, Bounds bounds, float* out);

struct AutoScroll {
    // The delta in force. Rust shares an `Option<Pixels>` with its task and
    // writes None to stop it; `active` is that None.
    float delta = 0;
    bool active = false;
    // last_drag_position: where the pointer was, so a tick can re-run the
    // selection at the same place while the content moves under it.
    Point lastDrag = {};
    bool hasLastDrag = false;

    bool IsActive() const { return active; }
    // set(Some(d)) and set(None). The second stops the ticking but keeps the
    // drag position, which is what a move back inside the box does.
    void Set(float d) {
        delta = d;
        active = true;
    }
    void SetNone() {
        delta = 0;
        active = false;
    }
    // stop(): the ticking and the drag position both.
    void Stop() {
        SetNone();
        lastDrag = {};
        hasLastDrag = false;
    }
};

// that edits it, and the undo history behind it. `onChange` is what Rust
// spells cx.subscribe(&input_state, |ev: &InputEvent| ...).
// SearchMatcher, crates/base/src/input/editor/search.rs: a query, where it is
// found in the text, and a cursor into that list. Rust builds an aho-corasick
// automaton over a single literal pattern, which is a substring scan with an
// ASCII case fold on the side — so that is what this is, and no library comes
// with it. A regular expression goes through base/regex.h.
struct Regex;
void RegexFree(Regex* re);
struct SearchMatcher {
    // matched_ranges, in order and non-overlapping.
    Vec<Selection> ranges;
    int current = 0;
    // ascii_case_insensitive, which is the fold aho-corasick is built with. A
    // query that is not ASCII folds the other letters too (unicode_query).
    bool caseInsensitive = true;
    // The query as it was set, owned. Empty is Rust's `None`: no automaton,
    // no matches. Literal text, or a pattern while `regex` is on.
    Str query = {};
    // The pattern compiled, null while it is not valid. Only for a regular
    // expression search.
    Regex* pattern = nullptr;
    // The text the ranges were found in. Rust clones the rope and compares
    // it to know whether anything moved; a clone is structural there and a
    // copy of the document here, which is the one cost this port pays for
    // keeping the comparison exact.
    Vec<char> text;
    // begin_replacement: set for the one update that a replacement causes, so
    // the cursor is clamped into the shorter list rather than reset to the
    // top. Cleared by that update, whether or not anything moved.
    bool replacing = false;
    // whole_word: a match whose neighbours are not word characters. Off by
    // default, and a query or case change leaves it as it is.
    bool wholeWord = false;
    // The query is a regular expression. Off by default, and kept likewise.
    bool regex = false;

    ~SearchMatcher() {
        VecReset(ranges);
        VecReset(text);
        StrFree(query);
        RegexFree(pattern);
    }
};

// new(). A matcher is a plain value, so this is only for putting a used one
// back to the start.
void SearchMatcherReset(SearchMatcher* m);
// set_text: the source text right before a change that recomputes the matches.
void SearchMatcherSetText(SearchMatcher* m, Str text);
// update(&text): the text is what it is now, and the matches follow.
void SearchMatcherUpdate(SearchMatcher* m, Str text);
void SearchMatcherUpdateQuery(SearchMatcher* m, Str query, bool insensitive);
// set_whole_word / is_whole_word. The same value again does not rescan. In a
// regular expression search the word characters are the ones \w matches.
void SearchMatcherSetWholeWord(SearchMatcher* m, bool wholeWord);
inline bool SearchMatcherIsWholeWord(const SearchMatcher* m) {
    return m && m->wholeWord;
}
// set_regex / is_regex. The same value again does not rescan.
// InputSetSearchRegex says what a pattern matches.
void SearchMatcherSetRegex(SearchMatcher* m, bool regex);
inline bool SearchMatcherIsRegex(const SearchMatcher* m) {
    return m && m->regex;
}
// is_invalid: the query is not a valid regular expression, so nothing can
// match it. One that takes too much to compile is invalid too. A literal or
// an empty query never is.
inline bool SearchMatcherIsInvalid(const SearchMatcher* m) {
    return m && m->regex && len(m->query) > 0 && !m->pattern;
}
inline int SearchMatcherLen(const SearchMatcher* m) {
    return len(m->ranges);
}
inline bool SearchMatcherIsEmpty(const SearchMatcher* m) {
    return len(m->ranges) == 0;
}
inline int SearchMatcherIndex(const SearchMatcher* m) {
    return m->current;
}
// current(): the index of the current match into matched_ranges, -1 while
// there is no match — so "no match" is not mistaken for the first one.
inline int SearchMatcherCurrentIndex(const SearchMatcher* m) {
    return len(m->ranges) == 0 ? -1 : m->current;
}
// label(): "3/17", or "0/0" when nothing matched.
Str SearchMatcherLabel(Arena* a, const SearchMatcher* m);
// set_current_match_index: clamped into the list, as Rust's `.min(len - 1)`.
void SearchMatcherSetIndex(SearchMatcher* m, int ix);
// move_to_match_from: make the first match at or after `offset` the current
// one, wrapping to the first match when there is none.
void SearchMatcherMoveToMatchFrom(SearchMatcher* m, int offset);
void SearchMatcherBeginReplacement(SearchMatcher* m);
bool SearchMatcherHasNextWithoutWrap(const SearchMatcher* m);
// peek(): the range `next` would land on, without moving the cursor.
bool SearchMatcherPeek(const SearchMatcher* m, Selection* out);
// The current range, if there is one.
bool SearchMatcherCurrent(const SearchMatcher* m, Selection* out);
// update_cursor_by_offset: the first match at or after the offset, which is
// where a freshly opened panel starts from.
void SearchMatcherCursorByOffset(SearchMatcher* m, int offset);
// Iterator::next and DoubleEndedIterator::next_back, both of which wrap.
bool SearchMatcherNext(SearchMatcher* m, Selection* out);
bool SearchMatcherPrev(SearchMatcher* m, Selection* out);

/* Port of crates/base/src/input/editor/display_map/text_wrapper.rs — the wrap
   half of the display map, over the live editor.

   Every logical line's visual rows, for the text column width and font the
   editor element last laid out at: row 0 starts at the line's first byte,
   row k at its local `starts[k]`, and the rows after the first are shifted
   right by `indent` (WrappingIndent::Same's wrap_indent, the shaped width of
   the line's leading whitespace). The element builds one text element per
   visual row from it, and the hit test, the caret, Up/Down, Home/End and
   scroll_to all walk it, so a row is a row everywhere. A font, tab size or
   wrapping-indent change rebuilds every line. A width change reuses a line
   whose measured breaks stay valid (text_wrapper.rs WidthRange); an edit
   re-wraps only the lines it touched, and a chip that measured another
   width only its own line, TextWrapper::update and set_inline_metrics. */

// text_wrapper/wrap_width.rs WidthRange. Inclusive minimum, exclusive
// maximum, both rounded inward. All() is every viewport; Empty() never
// matches, which is how an inline chip refuses reuse.
struct WidthRange {
    // f32::MIN and f32::MAX, Pixels::MIN and Pixels::MAX.
    float minimum = -3.402823466e+38f;
    float maximum = 3.402823466e+38f;

    static WidthRange All() { return {}; }
    static WidthRange Empty() {
        WidthRange range;
        range.minimum = 0;
        range.maximum = 0;
        return range;
    }
    bool Contains(float width) const {
        return width >= minimum && width < maximum;
    }
    void Intersect(WidthRange other) {
        if (other.minimum > minimum) {
            minimum = other.minimum;
        }
        if (other.maximum < maximum) {
            maximum = other.maximum;
        }
    }
    // fits: record the comparison and report whether `measured` fits in
    // `available`. `indent` is 0 on the first visual row.
    bool Fits(float measured, float available, float indent);
};

struct InputWrapLine {
    int* starts = nullptr; // owned, local byte offsets, first is zero
    int nRows = 1;
    float indent = 0;
    // Widths at which `starts` is still the wrap. Empty when the line holds
    // an inline chip, whose element width is not a text measurement.
    WidthRange validWidths = {};
    // The map's generation when the line was wrapped. A lower one than the
    // map's means the line still waits to be wrapped at the current width,
    // and keeps its old rows, or rows estimated from its length, until then.
    uint32_t generation = 0;
};

struct InputWrapNode;
// An indexed AVL sum tree. Unchanged suffixes keep their nodes and row arrays;
// only summaries on the edited paths move, like TextWrapper's SumTree.
struct InputWrapTree {
    InputWrapNode* root = nullptr;
    InputWrapTree() = default;
    InputWrapTree(const InputWrapTree&) = delete;
    InputWrapTree& operator=(const InputWrapTree&) = delete;
    ~InputWrapTree();
    void Clear();
    int LineCount() const;
    int RowCount() const;
    int Height() const;
    const InputWrapLine* Line(int index) const;
    int RowsAbove(int index) const;
    int LineAtRow(int row) const;
    void Insert(int index, const int* starts, int nRows, float indent,
                WidthRange valid = {}, uint32_t generation = 0);
    void Remove(int index, int count);
    // The intersection of every line's valid widths contains `width`.
    bool ContainsWidth(float width) const;
};

// Bounded exact substring widths for width-only reflows. Defined in
// base/input.cpp; the map owns one.
struct WidthCache;

struct WrapCharWidthSlot {
    uint32_t c = 0;
    float width = 0;
    // 0 unknown, 1 additive, 2 contextual.
    uint8_t additive = 0;
};

struct InputWrapMap {
    // Empty while the text is not wrapped: every buffer line is one row then,
    // and the line starts answer the row questions.
    InputWrapTree tree;
    // Cumulative wrapped logical lines, for measuring incremental work.
    uint64_t wrappedLines = 0;
    // Raised by a font change, and by a width change that moves some line's
    // breaks; see InputWrapLine::generation. It cannot wrap in practice: that
    // takes four billion such changes.
    uint32_t generation = 0;
    // The generation the current font came with. A line with a lower one was
    // measured in an older font, so its validWidths don't count.
    uint32_t fontGeneration = 0;
    // How many times lines not wrapped yet were given estimated rows.
    uint32_t estimates = 0;
    bool buildingRows = false;
    bool valid = false;
    // The map was built by InputPrewrap before a layout prepared it.
    bool prospective = false;
    uint64_t docVersion = 0;
    // What the rows were made for. A width of 0 is no wrap.
    float width = 0;
    float fontSize = 0;
    uint16_t fontWord = 0;
    // Spaces per tab stop. Part of the wrap key: a new tab size rewraps.
    int tabSize = 2;
    uint8_t wrappingIndent = 1;
    uint64_t tokenKey = 0;
    int totalRows = 0;
    // Column width used for the most recently painted visual rows.
    float measuredWidth = 0;
    // LineWrapper's cached widths, for the font above: ASCII by code (a
    // negative entry is not measured yet), the rest in a small open hash.
    float charFont = 0;
    uint16_t charWord = 0;
    float asciiWidths[128] = {};
    Vec<WrapCharWidthSlot> otherWidths;
    int nOtherWidths = 0;
    float spaceWidth = 0;
    // measure_tokens' widths, one per inline token span in document order,
    // and the token revision they were measured at.
    Vec<float> tokenWidths;
    // char_widths.rs TextChecks: lines and pieces already compared with the
    // shaper. Kept across edits and width changes; dropped with the font.
    struct WrapTextChecks* wrapChecks = nullptr;
    bool wrapTabsMatch = false;
    // 0 unknown, 1 passed, 2 failed. Covers every printable ASCII and tab line.
    uint8_t asciiTabsCheck = 0;
    // Coalesced decoration runs in document bytes, kept in step with edits.
    Vec<TextFontRange> fontSpans;
    uint64_t fontSpansDocVersion = 0;
    uint64_t fontSpansDecorationRevision = 0;
    bool fontSpansMasked = false;
    bool fontSpansEstimated = false;
    // text_wrapper/measurements.rs. Kept across a width change and dropped
    // when the text, font, tab size, indent or inline metrics change.
    WidthCache* widths = nullptr;
    // The text edited since the rows were wrapped, every splice merged into
    // one: bytes [editStart, editOldEnd) of the document the rows were made
    // for are [editStart, editNewEnd) of the current one. A whole-value set
    // is editWhole, which re-wraps everything.
    bool hasEdit = false;
    bool editWhole = false;
    int editStart = 0;
    int editOldEnd = 0;
    int editNewEnd = 0;
    // Lines of the current document whose chips measured another width.
    Vec<int> dirtyLines;
};

/* Port of crates/base/src/input/editor/display_map — the folding half.

   Rust's display map is two projections stacked: buffer -> wrap (soft wrap)
   and wrap -> display (folding). The wrap half is InputWrapMap above, keyed
   by logical line, so the fold projection's two ends here are line and
   display row rather than wrap row and display row: a line a fold hides
   hides all its visual rows. Everything else is `fold_map.rs` as written.

   Where the candidates come from is the themed layer's business, the way it
   is Rust's: `apply_highlighter_fold_candidates` takes whatever the
   highlighter found. */

// folding.rs FoldRange. A foldable run of lines, both ends inclusive.
struct FoldRange {
    int startLine = 0;
    int endLine = 0;
};

// fold_map.rs HiddenRows: a run of lines hidden by folding, and how many
// lines the runs before it hide.
struct FoldHiddenRows {
    int start = 0;
    int end = 0;
    int hiddenBefore = 0;
};

// fold_map.rs FoldMap. `candidates` is what could be folded and `folded` is
// what is; the hidden runs are the projection built from them, rebuilt
// lazily because a keystroke changes the text far more often than it changes
// which lines are hidden.
struct FoldMap {
    uint64_t version = 0;
    // Sorted by startLine, at most one range per startLine.
    Vec<FoldRange> candidates;
    // A subset of `candidates`, sorted the same way.
    Vec<FoldRange> folded;
    // Header lines requested before their candidates arrive.
    Vec<int> pendingInitialFolds;
    // The lines hidden by folding: sorted, disjoint and non-adjacent runs.
    // Kept as runs rather than a table per line, so rebuilding after an edit
    // costs the number of folds, not the length of the document, and both
    // directions are a binary search.
    Vec<FoldHiddenRows> hidden;
    // How many lines `hidden` hides in total.
    int totalHidden = 0;
    bool needsRebuild = true;
    // The line count the projection was last built against, so a rebuild can
    // be skipped when neither the text nor the folds have moved.
    int cachedLineCount = 0;
};

// set_candidates: a full replacement. Sorts, drops all but the first range
// per start line, and forgets any fold whose candidate is gone.
void FoldMapSetCandidates(FoldMap* m, const FoldRange* ranges, int n);
// set_folded / toggle_fold. A start line that is not a candidate is ignored.
void FoldMapSetFolded(FoldMap* m, int startLine, bool folded);
// Replaces the folded set with the candidates at these start lines.
void FoldMapSetFoldedLines(FoldMap* m, const int* starts, int count);
// insert_folds: folds `ranges` whether or not they are candidates, which they
// are from here until the next ones come in. For the ones that an edit moved,
// before the highlighter reports them in their new place.
void FoldMapInsertFolds(FoldMap* m, const FoldRange* ranges, int n);
void FoldMapToggle(FoldMap* m, int startLine);
bool FoldMapIsFolded(const FoldMap* m, int startLine);
bool FoldMapIsCandidate(const FoldMap* m, int startLine);
// clear_folds: everything opens, the candidates stay.
void FoldMapClearFolds(FoldMap* m);
// adjust_folds_for_edit: a fold or a candidate overlapping the edited lines
// is dropped, and one after them is shifted by however many lines the edit
// added or removed. Cheaper than re-extracting on every keystroke, and what
// keeps a fold attached to its text while it is typed above.
void FoldMapAdjustForEdit(FoldMap* m, int editStartLine, int editEndLine,
                          int lineDelta);
// rebuild: the projection, against a document of `lineCount` lines. A no-op
// unless something moved.
void FoldMapRebuild(FoldMap* m, int lineCount);
// set_hidden_rows: the projection for `lineCount` lines with `ranges` (line
// ranges, end exclusive) hidden. What FoldMapRebuild does with the folds;
// sorts `ranges` in place.
void FoldMapSetHiddenRows(FoldMap* m, int lineCount, Selection* ranges, int n);
// How many rows are on screen — the line count when nothing is folded.
int FoldMapDisplayRowCount(const FoldMap* m);
// wrap_row_to_display_row / display_row_to_wrap_row, on lines. -1 for a line
// that is hidden, or a display row past the end.
int FoldMapDisplayRow(const FoldMap* m, int line);
int FoldMapLineAt(const FoldMap* m, int displayRow);
// True when a closed fold hides the line outright.
bool FoldMapLineHidden(const FoldMap* m, int line);
// nearest_visible_display_row, answered as a line: the line itself when it is
// visible, and the nearest one above it when it is not.
int FoldMapNearestVisibleLine(const FoldMap* m, int line);

// One chevron's box, from the frame the gutter last built. Rust inserts a
// hitbox per icon during prepaint and hangs a mouse-down listener on it; a
// press here is routed by the window through the field it landed in, so what
// the frame has to leave behind is where the icons were.
struct FoldIconBox {
    int line = 0;
    Bounds bounds = {};
};

// highlighting.rs FoldPlaceholderRenderer. The element drawn right after the
// text of a folded line. `line` is that line's buffer row. Clicking the
// element unfolds the line; the rest of the row still places the caret.
struct FoldPlaceholderRenderer {
    void* data = nullptr;
    El* (*render)(void* data, Ctx* cx, int line) = nullptr;
    void (*drop)(void* data) = nullptr;
};

// SearchSession: one search over an input. Read it on the field; write it
// only through the search methods. It grows, so leave unused fields alone.
struct SearchSession {
    // The built-in search panel is showing.
    bool open = false;
    bool replaceMode = false;
    bool caseInsensitive = true;
    Str query = {};       // owned
    Str replacement = {}; // owned
    // anchor_offset: where the view was when the panel opened, so the first
    // match chosen is the one nearest what you were looking at. -1 is None.
    int anchorOffset = -1;
    SearchMatcher matcher;
    // A search is in progress and its matches are highlighted: the panel is
    // open, or a query was set without it and not closed since.
    bool active = false;

    ~SearchSession() {
        StrFree(query);
        StrFree(replacement);
    }
};

// is_active(): the built-in panel is open, or a query was set without it and
// close_search has not run since. Matches are highlighted while this holds.
inline bool SearchSessionIsActive(const SearchSession* s) {
    return s && s->active;
}
inline bool SearchSessionIsWholeWord(const SearchSession* s) {
    return s && s->matcher.wholeWord;
}
inline bool SearchSessionIsRegex(const SearchSession* s) {
    return s && s->matcher.regex;
}

void SearchSessionSetQuery(SearchSession* s, Str query, bool insensitive);
void SearchSessionSetReplacement(SearchSession* s, Str replacement);

// input/editor/diagnostics.rs DiagnosticSeverity, in the order the colours
// are read by.
enum class DiagnosticSeverity : uint8_t {
    Hint,
    Error,
    Warning,
    Info
};

// lsp_types::DiagnosticTag. The numeric values are the LSP wire values, so a
// provider can translate them without a switch.
enum class DiagnosticTag : uint8_t {
    Unnecessary = 1,
    Deprecated = 2
};

// lsp_types::DiagnosticRelatedInformation, flattened to this editor's byte
// range convention. `uri` names the related document; empty means the
// document already in the field.
struct DiagnosticRelatedInformation {
    Str uri = {};
    Selection range = {};
    Str message = {};
};

using RelatedInformation = DiagnosticRelatedInformation;

// One diagnostic over a range of the document. Rust keeps the LSP's own
// struct — related information, tags and a serde_json payload with it — and
// this keeps what an editor draws and says: where it is, how bad it is, what
// it says, and where it came from.
struct Diagnostic {
    Selection range = {};
    DiagnosticSeverity severity = DiagnosticSeverity::Info;
    Str message = {};
    Str source = {};
    Str code = {};
    Str codeDescriptionUri = {};
    const DiagnosticRelatedInformation* relatedInformation = nullptr;
    int nRelatedInformation = 0;
    const DiagnosticTag* tags = nullptr;
    int nTags = 0;
    // The dependency-free form of LSP's arbitrary JSON `data`: a provider
    // may preserve its serialized spelling and hand it back with an action.
    Str data = {};
};

// lsp_types::CompletionItem, cut to what the menu shows and what accepting
// one writes. Rust carries the whole LSP struct — the sort text, the edits,
// the command that may follow — and the menu reads these five of it.
// lsp_types::TextEdit: a range of the document and what replaces it. Rust's
// range is a pair of positions; every seam in this tree speaks byte offsets,
// so this is the same edit written the way the rest of the input engine
// writes one.
struct TextEditItem {
    Selection range = {};
    Str newText = {};
};

// apply_lsp_edits: a list of them, in order. Each edit's range is resolved
// against the document *as the edits before it left it*, which is why a
// server sends them last-first — and each is its own undo step, which is what
// Rust's loop over `replace_text_in_range_silent` records (the `silent` there
// suppresses the completion trigger and says nothing about the history).
void InputApplyEdits(InputState* s, App* app, Window* win,
                     const TextEditItem* edits, int n);

// A byte range of a completion label. `end` is exclusive.
struct ByteRange {
    int start = 0;
    int end = 0;
};

struct CompletionItem;

// CompletionHighlighter: which bytes of a label the menu paints as the
// match. Writes the first `cap` ranges and returns how many there are.
// `highlight_prefix`, `highlight_contains` and `highlight_characters`.
using CompletionHighlightFn = int (*)(void* data, Str query,
                                      const CompletionItem* item,
                                      ByteRange* out, int cap);

// Rc<dyn CompletionHighlighter>: the function plus the host's capture.
// The built-in matchers pass a null `data`.
struct CompletionHighlighter {
    void* data = nullptr;
    CompletionHighlightFn fn = nullptr;
};

int HighlightPrefix(void* data, Str query, const CompletionItem* item,
                    ByteRange* out, int cap);
int HighlightContains(void* data, Str query, const CompletionItem* item,
                      ByteRange* out, int cap);
int HighlightCharacters(void* data, Str query, const CompletionItem* item,
                        ByteRange* out, int cap);
// retained_highlight_ranges: drop empty ranges, ranges past the label and
// ranges that split a character, then sort and merge overlaps.
int RetainHighlightRanges(Str label, const ByteRange* ranges, int n,
                          ByteRange* out, int cap);

// lsp_types::InsertTextFormat: whether `insertText` is a snippet.
enum class InsertTextFormat : uint8_t {
    PlainText,
    Snippet,
};

// lsp_types::InsertTextMode: whether further lines of a snippet take the
// indent of the line it is inserted in.
enum class InsertTextMode : uint8_t {
    AdjustIndentation,
    AsIs,
};

struct CompletionItem {
    // What is shown, and what the query is matched against.
    Str label = {};
    // Shown muted and italic beside the label; the LSP's `detail`.
    Str detail = {};
    // What replaces the query. Empty means the label itself.
    Str insertText = {};
    // Markdown, in the pane beside the list.
    Str documentation = {};
    bool deprecated = false;
    // Whether `completionItem/resolve` has been asked about this item. An
    // item that came with documentation is never asked about.
    bool resolved = false;
    // `additionalTextEdits`: what else accepting this item writes — the
    // import a name needs, at the top of the document, while the name itself
    // goes in at the caret. Applied with the insert, as one undo step.
    const TextEditItem* additionalEdits = nullptr;
    int nAdditionalEdits = 0;
    // CompletionItem::filter_text. None uses the query's length for a
    // prefix highlight; Some, even Some(""), uses this string's length.
    // An empty `filterText` cannot say which, so `hasFilterText` does.
    // Kept last so existing positional item lists stay label, detail,
    // insert text, documentation, deprecated.
    Str filterText = {};
    bool hasFilterText = false;
    // A snippet goes in without its syntax, and Tab walks through its stops.
    InsertTextFormat insertTextFormat = InsertTextFormat::PlainText;
    InsertTextMode insertTextMode = InsertTextMode::AdjustIndentation;
};

// lsp_types::CompletionTriggerKind. A typed trigger carries the query as its
// character, the way the editor's trigger path always has. A manual request
// is Invoked and has no character.
enum class CompletionTriggerKind : uint8_t {
    Invoked = 1,
    TriggerCharacter = 2,
    TriggerForIncompleteCompletions = 3,
};

struct CompletionContext {
    CompletionTriggerKind triggerKind = CompletionTriggerKind::Invoked;
    // None in Rust. Empty for a manual request.
    Str triggerCharacter = {};
};

// CompletionProvider::completions, without the task: the provider is handed
// the document, where the caret is, the word being typed, and why it was
// asked. It returns the total number of available items and writes the first
// min(total, cap) when `out` is non-null. Returning the total is important:
// the caller retries with a larger buffer instead of silently turning Rust's
// Vec into a C++ limit. Rust answers a future; there is nothing to await on
// here, so a provider that has to go somewhere slow does the going itself
// and answers what it has.
using CompletionFn = int (*)(void* data, Str text, int offset, Str query,
                             const CompletionContext* context,
                             CompletionItem* out, int cap);

// ColorInformation: a range of the document that names a colour, and the
// colour it names — `#1e90ff`, `rgb(0 0 0)`, and what a provider makes of
// them. The range is painted in that colour behind the text it covers.
struct DocumentColor {
    Selection range = {};
    Rgba color = {};
};

// DocumentColorProvider::document_colors, without the task: the provider is
// handed the document and writes what it found, in document order. Like all
// input collection providers it returns the total and writes at most `cap`.
using DocumentColorFn = int (*)(void* data, Str text, DocumentColor* out,
                                int cap);

// The one intentional limit in this family. Rust rejects an entire provider
// response above 10,000 rather than displaying a truncated prefix.
const int kMaxDocumentColors = 10000;

// CodeAction, flattened: a title, and the one edit it makes — the range it
// replaces and what it puts there. Rust carries a WorkspaceEdit, which is a
// map of documents to edit lists; a field is one document and every action
// upstream writes makes one edit, so this is that edit.
struct CodeActionItem {
    Str title = {};
    // LSP `disabled: { reason }`: the action cannot be applied now. The menu
    // keeps it with the reason, so the user sees why it is not available.
    bool disabled = false;
    Str disabledReason = {};
    // Which provider answered with it, so performing it goes back to that
    // one — Rust's `provider_id`.
    int provider = 0;
    Selection range = {};
    Str newText = {};
    // The whole edit list, for an action that is more than one. Rust carries
    // a WorkspaceEdit — a map of documents to edit lists — and a field is one
    // document, so an action is that document's list; the pair above is the
    // shorthand that every action upstream writes fits in, and is what is
    // used when this is empty.
    const TextEditItem* edits = nullptr;
    int nEdits = 0;
};

// CodeActionProvider::perform_code_action: the provider does the action
// itself rather than leaving its edits to the editor. True when it did.
struct CodeActionItem;
using CodeActionPerformFn = bool (*)(void* data, InputState* s, App* app,
                                     Window* win, const CodeActionItem* item);

// CodeActionProvider::code_actions, without the task: the provider is handed
// the document and what is selected, returns the total action count and
// writes at most `cap`. Strings it answers are allocated out of `a`, which
// lives as long as the menu is up.
using CodeActionFn = int (*)(void* data, Arena* a, Str text, Selection sel,
                             CodeActionItem* out, int cap);

// One entry in Rust's Vec<Rc<dyn CodeActionProvider>>. Function pointers and
// explicit capture data are the dependency-free equivalent of the trait
// object; the Vec preserves Rust's unbounded provider count.
struct CodeActionProviderEntry {
    CodeActionFn provide = nullptr;
    void* data = nullptr;
    CodeActionPerformFn perform = nullptr;
};

// The code action menu while it is up — CodeActionMenu's own state.
struct CodeActionSession {
    bool open = false;
    int selected = 0;
    Vec<CodeActionItem> items;
    // Bumped whenever the content changes. See CompletionSession::revision.
    uint64_t revision = 0;
    // What the titles and the replacement texts were written into, thrown
    // away and taken again each time the menu is asked for.
    Arena* arena = nullptr;

    ~CodeActionSession();
};

// HoverProvider::hover, without the task: the provider is handed the document
// and the offset the pointer is over, and answers the markdown to show, or an
// empty string for nothing to say. What it answers has to outlive the frame —
// a provider answers out of its own store, not off the stack.
using HoverFn = Str (*)(void* data, Str text, int offset);

// lsp_types::ParameterInformation. ParameterLabel::Simple is `label`;
// ParameterLabel::LabelOffsets is the pair, UTF-16 offsets into the
// signature's label, when labelEnd is not negative. The documentation is
// markdown.
struct ParameterInformation {
    Str label = {};
    int labelStart = 0;
    int labelEnd = -1;
    Str documentation = {};
};

// lsp_types::SignatureInformation. -1 is a missing index.
struct SignatureInformation {
    Str label = {};
    Str documentation = {};
    const ParameterInformation* parameters = nullptr;
    int nParameters = 0;
    int activeParameter = -1;
};

// lsp_types::SignatureHelp.
struct SignatureHelp {
    const SignatureInformation* signatures = nullptr;
    int nSignatures = 0;
    int activeSignature = -1;
    int activeParameter = -1;
};

// lsp_types::SignatureHelpTriggerKind.
enum class SignatureHelpTriggerKind : uint8_t {
    Invoked = 1,
    TriggerCharacter = 2,
    ContentChange = 3,
};

struct SignatureHelpContext {
    SignatureHelpTriggerKind triggerKind = SignatureHelpTriggerKind::Invoked;
    // None in Rust. Empty unless a character was typed.
    Str triggerCharacter = {};
    bool isRetrigger = false;
    // The answer on screen, or null.
    const SignatureHelp* activeSignatureHelp = nullptr;
};

// SignatureHelpProvider::signature_help, without the task: the signatures of
// the call around the byte `offset`. False, or no signatures, closes
// signature help. Whatever `out` points at is allocated out of `a`, which
// lives as long as the answer is shown.
using SignatureHelpFn = bool (*)(void* data, Arena* a, Str text, int offset,
                                 const SignatureHelpContext* context,
                                 SignatureHelp* out);
// SignatureHelpProvider::is_signature_help_trigger: whether typing `newText`
// at the byte `offset` should open signature help, or ask again while it is
// open, for example `(` or `,`. Null is Rust's default, which says no.
using SignatureHelpTriggerFn = bool (*)(void* data, int offset, Str newText);

// The signature help of an editor: the answer on screen, and the requests
// that keep it in step with the call being typed.
struct SignatureHelpSession {
    // The provider's last answer, while `shown`.
    SignatureHelp help = {};
    bool shown = false;
    // Open or opening: Rust's `window` is Some.
    bool open = false;
    // An edit or a caret move asks again, once it is done: the next frame.
    bool refresh = false;
    // Dropping a request in flight. The provider answers synchronously, but
    // may re-enter the editor.
    uint64_t request = 0;
    Arena* arena = nullptr;

    ~SignatureHelpSession();
};

// lsp_types::DocumentHighlightKind. Text is also Rust's None.
enum class DocumentHighlightKind : uint8_t {
    Text = 1,
    Read = 2,
    Write = 3,
};

// lsp_types::DocumentHighlight, over byte offsets.
struct DocumentHighlight {
    Selection range = {};
    DocumentHighlightKind kind = DocumentHighlightKind::Text;
};

// DocumentHighlightProvider::document_highlights, without the task: the ranges
// to highlight for the name at the byte `offset`, appended to `out`.
//
// The offset is the caret, or the start of a selection inside the name. A caret
// can be right after the name, also at the end of `text`. The ranges should not
// overlap: of two that do, the one that starts later loses the part they share.
// An empty answer highlights nothing.
using DocumentHighlightsFn = void (*)(void* data, Str text, int offset,
                                      Vec<DocumentHighlight>* out);

// The brackets outlined at the carets (base/input_bracket_match.h).
struct InputBracketMatches {
    // The text and the carets that the search is for.
    uint64_t revision = 0;
    Vec<int> carets;
    // In document order. Those of the last search, moved with the edits after
    // it.
    Vec<Selection> ranges;
    // The search to come, once the text and the carets rest: at `dueAt`.
    bool isWaiting = false;
    double dueAt = 0;
    // The highlighter parsed the same text again.
    bool hasNewTree = false;
    // The language and the highlighter that the brackets are of.
    uint64_t highlighter = 0;
};

struct DocumentHighlightRange {
    Selection range = {};
    // Whether the name is written there.
    bool isWrite = false;
};

// The ranges of the provider's last answer, and what it was asked about.
struct InputDocumentHighlights {
    // Sorted, without overlaps.
    Vec<DocumentHighlightRange> ranges;
    // The document revision and selection that `ranges`, or the request that
    // waits, belong to, when `asked`.
    bool asked = false;
    uint64_t revision = 0;
    Selection selection = {};
    // The caret has to rest for a moment first: until `dueAt`.
    bool pending = false;
    double dueAt = 0;
};

// lsp_types::PrepareRenameResponse, over byte offsets.
enum class PrepareRenameKind : uint8_t {
    Range,
    RangeWithPlaceholder,
    // The word at the caret, if `defaultBehavior` is set.
    DefaultBehavior,
};

struct PrepareRenameResponse {
    PrepareRenameKind kind = PrepareRenameKind::DefaultBehavior;
    Selection range = {};
    Str placeholder = {};
    bool defaultBehavior = true;
};

// RenameProvider::rename, without the task: the edits of `text` that give the
// symbol starting at the byte `offset` the name `newName`, as it was typed.
// Append them to `edits` in any order; their ranges are all of `text`. False
// is Rust's Err, with `error` the message shown under the field, which stays
// open to correct the name. Strings are allocated out of `a`, which lives until
// the edits are applied.
//
// A language server answers with a WorkspaceEdit. Check its URI, its version
// and the confirmations it asks for, and append the edits of this document. If
// the rename changes other files, apply those edits as the last step here, or
// answer with an error if you do not support them. The two parts are not
// atomic, and undo in this editor restores only this document.
//
// The caret ends after the new name, or after the whole replacement when an
// edit rewrites more than the name. Edits that overlap, or none of which
// touches the symbol, are refused as a whole.
using RenameFn = bool (*)(void* data, Arena* a, Str text, int offset,
                          Str newName, Vec<TextEditItem>* edits, Str* error);
// RenameProvider::prepare_rename: the symbol to rename at the byte `offset`,
// before the field opens. False is Rust's None, or its Err when `error` is set.
// The editor says so instead of opening the field, also for a range that is
// empty or does not touch `offset`. Null is Rust's default, the word there.
using PrepareRenameFn = bool (*)(void* data, Arena* a, Str text, int offset,
                                 PrepareRenameResponse* out, Str* error);

// Why nothing was renamed, for the application to word.
enum class RenameError : uint8_t {
    None,
    // There is no symbol to rename at the caret.
    Refused,
    // The edits overlap, or none of them touches the symbol.
    Unchanged,
    // The message of the provider.
    Provider,
};

// A rename in progress, from the provider's answer about the symbol until the
// new name is applied or given up. Rust's is an Option; `open` is its Some.
struct RenameSession {
    bool open = false;
    // The provider that found the symbol, the only one to ask about it.
    RenameFn provider = nullptr;
    void* data = nullptr;
    // The bytes of the symbol, or an empty range at the caret when it was
    // refused.
    Selection symbolRange = {};
    // The name the field opened with.
    Str name = {};
    // The field with the new name, which the application's input element
    // draws; null when the symbol was refused.
    InputState* input = nullptr;
    RenameError error = RenameError::None;
    Str message = {};
    uint64_t documentRevision = 0;
    // The window with the field.
    Window* window = nullptr;
    // Drawn once, so the caret it is placed at has been scrolled to.
    bool placed = false;
    // The layout found the caret out of view: the next frame closes it.
    bool closing = false;
    // The fields of closed renames, until no frame or event names them.
    Vec<InputState*> retired;

    ~RenameSession();
};

// CompletionProvider::is_completion_trigger: whether what was just typed at
// that offset should open, keep or close the menu. Rust asks the provider on
// every keystroke; a provider that names none of this gets the rule below,
// which is what every provider in this tree has wanted.
enum class CompletionTrigger : uint8_t {
    // A word character: carry a menu that is up, open one that is not.
    Continue,
    // `.` and the like: open one where the caret stands, whatever is behind
    // it.
    Open,
    // Anything else, which puts the menu away.
    Close
};

using CompletionTriggerFn = CompletionTrigger (*)(void* data, Str text,
                                                  int offset, Str typed);

// CompletionProvider::resolve_completions — `completionItem/resolve`. The
// menu asks about the item the selection is on, once, when it arrived with
// no documentation of its own: a server that sends a thousand items sends
// them thin and fills one in when it is looked at. What it answers is
// allocated out of `a`, which lives as long as the menu.
using CompletionResolveFn = Str (*)(void* data, Arena* a,
                                    const CompletionItem* item);

// CompletionMenuOptions: how wide the popover may be. 320 is Rust's default,
// "fine for most identifiers"; a host that surfaces longer labels widens it.
const float kCompletionMenuMaxW = 320.f;

// CompletionProvider::inline_completion, without the task: the provider is
// handed the document and the caret and answers the text to suggest after it,
// or nothing. `textDocument/inlineCompletion` — the ghost text a suggestion
// engine puts in front of the caret, which Tab accepts. What it answers is
// allocated out of `a`, which lives until the suggestion is dropped.
using InlineCompletionFn = Str (*)(void* data, Arena* a, Str text, int offset);

// DEFAULT_INLINE_COMPLETION_DEBOUNCE: how long the typing has to stop before
// the provider is asked.
const float kInlineCompletionDebounceMs = 300.f;

// The suggestion in front of the caret, while there is one.
struct InlineCompletion {
    // What the provider answered, and where the caret was when it did. A
    // caret that has moved since drops it.
    Str text = {};
    int at = -1;
    // The preview contributes to painted y coordinates, outside DisplayMap.
    int layoutLine = -1;
    int layoutBoundary = 0;
    int layoutRows = 0;
    // When the provider may be asked, and whether it has been. Rust spawns a
    // task with a timer; the frame is the clock here, the way every other
    // delay in this tree is.
    double dueAt = 0;
    bool asked = true;
    Arena* arena = nullptr;

    ~InlineCompletion();
};

// ─── range semantic tokens (input/editor/lsp/semantic_tokens.rs) ─────────
//
// The highlighting a language server publishes, layered over the built-in
// highlighter rather than replacing it. A token arrives delta-encoded — five
// numbers, each position relative to the token before it — and names its type
// by an index into a legend the provider declares. The *name* is what is
// cached: the colour is resolved from it at paint, so a theme change recolours
// with nothing refetched.

// One token as the wire carries it.
struct SemanticToken {
    uint32_t deltaLine = 0;
    uint32_t deltaStart = 0;
    uint32_t length = 0;
    uint32_t tokenType = 0;
    uint32_t tokenModifiers = 0;
};

// One decoded token: where it is in line and column — a token never spans a
// line — and the legend name of its type.
struct SemanticSpan {
    int line = 0;
    int col = 0;
    int len = 0;
    Str name = {};
};

// A decoded token resolved against a document: the bytes it covers, and the
// name a caller looks a colour up by.
struct SemanticRange {
    Selection range = {};
    Str name = {};
};

// DocumentRangeSemanticTokensProvider::semantic_tokens, without the task: the
// provider is handed the document and a byte range, returns the total token
// count and writes at most `cap`, delta-encoded as a server would send them.
// The legend beside it is `DocumentRangeSemanticTokensProvider::legend`.
using SemanticTokensFn = int (*)(void* data, Str text, Selection range,
                                 SemanticToken* out, int cap);

enum class InlayHintKind : uint8_t {
    Other,
    Type,
    Parameter
};

struct InlayHint {
    // Zero-based line and Unicode scalar column, as Rope::position_to_offset.
    RopePoint position = {};
    Str label = {};
    const Str* labelParts = nullptr;
    int nLabelParts = 0;
    InlayHintKind kind = InlayHintKind::Other;
    bool paddingLeft = false;
    bool paddingRight = false;
    // Whatever the provider needs to tell its hints apart.
    intptr_t data = 0;
};

// Returns the total hint count, writing at most cap results. The editor
// copies labels and joins label parts after the provider returns.
using InlayHintsFn = int (*)(void* data, Str text, Selection range,
                             InlayHint* out, int cap);

// InlayHintProvider::inlay_hint_color: the color to draw `hint` in. False, or
// no function, is None: the muted foreground color.
//
// Called once or more in a frame for every hint of the lines in view, also for
// those out of view to the side, so keep it cheap: search no list in it. A
// redraw is enough to change a color, such as one read from the theme of
// `app`; Lsp::Update asks for new hints.
//
// `hint` comes from this provider's own last answer, as it was then: its
// `position` does not follow later edits. The color is of the whole label, also
// of one in parts.
using InlayHintColorFn = bool (*)(void* data, const InlayHint& hint, App* app,
                                  Rgba* color);

// decode_semantic_tokens: the delta encoding unpacked into absolute
// positions, in document order. A token whose type is not in the legend is
// skipped, which is what an out-of-range index means.
int SemanticTokensDecode(const SemanticToken* toks, int n, const Str* names,
                         int nNames, SemanticSpan* out, int cap);

// semantic_tokens_for_range: the tokens touching `visible`, as byte ranges.
// The cache is in document order, so the window is binary-searched rather
// than scanned — a document of ten thousand tokens pays for the ones on
// screen. A token resolving to an empty range is skipped.
int SemanticTokensForRange(const SemanticSpan* toks, int n, Str text,
                           Selection visible, SemanticRange* out, int cap);

// LocationLink, flattened. `uri` is the document the target is in: empty
// means this one, and the target range is then an offset pair into the text
// being edited. An `http`/`https` uri is a page rather than a document, and
// goes to whatever the desktop opens links with.
struct DefinitionLink {
    // origin_selection_range: the symbol that was asked about. Empty lets the
    // word under the offset stand for it, which is what Rust falls back to.
    Selection origin = {};
    Str uri = {};
    // target_selection_range: what to select once we are there.
    Selection target = {};
};

// DefinitionProvider::definitions, without the task: the provider is handed
// the document and the offset, returns the total location count and writes at
// most `cap`. Strings it answers are allocated out of `a`, which lives until
// the next question is asked.
using DefinitionFn = int (*)(void* data, Arena* a, Str text, int offset,
                             DefinitionLink* out, int cap);

// ShowDocumentHandler: the host's chance to show a document itself, which is
// the `window/showDocument` request. True means it did and the built-in
// handling is skipped — an external uri going to the browser, anything else
// jumping inside this document.
using ShowDocumentFn = bool (*)(void* data, Str uri, bool external,
                                Selection selection);

// HoverDefinition: what a secondary-hover found under the pointer.
struct HoverDefinition {
    Selection symbolRange = {};
    Vec<DefinitionLink> locations;
    // Where the symbol was last painted, in window coordinates — Rust inserts
    // a hitbox over exactly this, to put the hand cursor on it.
    Bounds bounds = {};
    // What the uris were written into, taken again each time the provider is
    // asked.
    Arena* arena = nullptr;

    ~HoverDefinition();
};

// The completion menu while it is up — CompletionMenu's own state.
struct CompletionSession {
    bool open = false;
    // Where the word being completed began, and the caret it was asked at.
    int triggerStart = -1;
    int offset = 0;
    int selected = 0;
    // ContextMenuDelegate::query. The menu keeps its own copy so a provider's
    // transient query can still color the matching label prefix next frame.
    Str query = {};
    // What the provider answered, in its own order.
    Vec<CompletionItem> items;
    // Bumped whenever the content changes. A renderer that mirrors this menu
    // — a host drawing its own popover — compares revisions to decide whether
    // to rebuild, so it never has to compare the item list itself.
    uint64_t revision = 0;
    // What `completionItem/resolve` wrote into, dropped with the menu.
    Arena* arena = nullptr;

    ~CompletionSession();
};

// EditorStyle::diagnostics: the colour a severity underlines in.
struct DiagnosticColors {
    Rgba error = {};
    Rgba warning = {};
    Rgba info = {};
    Rgba hint = {};
};
// Declared here because the overlay hook below names it and the state that
// holds the hook comes before the action table.
enum class InputAction : uint8_t;

struct InputActionCapture {
    InputAction action;
    bool shift;
    bool secondary;
    bool& consumed;
};

enum class InputOverlayKind : uint8_t {
    Completion,
    CodeAction
};

// set_overlay_action_handler: asked before the editor's own menu handling,
// with the menu that is open and the action that arrived. True means the host
// took it.
using OverlayActionFn = bool (*)(void* data, InputOverlayKind kind,
                                 InputAction action);

// tree_sitter::InputEdit: where an edit began and where the old and new text
// end, in bytes and in points. `oldEndByte` of -1 is Rust's `edit: None` —
// the edit could not be tracked (several splices piled up, or the whole
// value was replaced) and an incremental implementation should re-scan the
// document. The text funnels fill only the byte half; `New` computes the
// points from the old text for an implementation that wants them.
// (Lived in input_rope.h until InputState carried one.)
struct InputEdit {
    int startByte = 0;
    int oldEndByte = 0;
    int newEndByte = 0;
    RopePoint startPosition = {};
    RopePoint oldEndPosition = {};
    RopePoint newEndPosition = {};

    static InputEdit New(Str oldText, Selection range, Str inserted);
};

// One entry of InputHighlighter::update_batch: an edit, and the document as
// it stood right after it.
struct InputEditWithText {
    InputEdit edit = {};
    Str text = {};
};

// InputEditsEvent::edits. One applied edit and where its document snapshot
// sits in InputEditsEvent::bytes. The snapshot is the text immediately
// after that edit, in application order.
struct InputEditSnapshot {
    InputEdit edit = {};
    int textOff = 0;
    int textLen = 0;
};

// InputEditsEvent. Emitted just before InputEvent::Change. The pointers are
// the field's batch and stay valid through the listener call.
struct InputEditsEvent {
    const InputEditSnapshot* edits = nullptr;
    int count = 0;
    const char* bytes = nullptr;
};

// An edit the highlighter has not been handed yet: its envelope, and where
// in InputState::highlightRemoved the bytes it took out are kept, which is
// what turns the text after it back into the text before it.
struct InputHighlightEdit {
    InputEdit edit = {};
    int removedAt = 0;
    int removedLen = 0;
};

// highlighting.rs HighlightStyleResolver: semantic capture names resolved
// into renderable styles. Base deliberately knows nothing about a concrete
// syntax theme; the themed layer provides the resolver.
struct HighlightStyleResolver {
    void* data = nullptr;
    bool (*style)(void* data, Str name, TextSpan* out) = nullptr;

    bool Style(Str name, TextSpan* out) const;
};

using SharedHighlightStyleResolver = HighlightStyleResolver;

/* crates/base/src/input/editor/highlighting.rs `InputHighlighter`: the
   parser-independent highlighting seam the editor consumes. Implementations
   own parsing, incremental state and language behaviour; the element only
   asks for styled runs over a range and for fold candidates. Rust spells it
   as a trait object behind a factory, and upstream's tree-sitter lives
   *behind* this seam as an optional cargo feature — crates/base itself
   depends on no parser, and the wasm build highlights nothing. Here it is
   function pointers and a data word, the way the LSP providers are carried;
   the one implementation is the hand-written lexer in src/ui/highlighter.cpp,
   installed by the themed editor. The scanner owns synchronous and
   background scans and publishes their completed ranges through this
   interface. */
enum class SyntaxContext : uint8_t; // base/input_editor.h
struct SyntaxContextRange {
    Selection range = {};
    SyntaxContext context = {};
};

struct InputHighlighter {
    void* data = nullptr;
    Str (*language)(void* data) = nullptr;
    // The document changed: bring whatever is cached up to date. `edit` null
    // means re-scan whole, the way Rust's `edit: None` does. The driver
    // gates calls on InputState::docVersion, which is the flat-buffer
    // spelling of upstream's `self.text.eq(text)` early-out.
    void (*update)(void* data, const InputEdit* edit, Str text,
                   bool folding) = nullptr;
    // update_batch: several edits applied as one change -- a multi-cursor
    // keystroke, replace_text_in_ranges -- each with the text right after it,
    // in the order they were applied. Null replays them through `update` one
    // at a time; an implementation sets it to reparse once for the change.
    void (*updateBatch)(void* data, const InputEditWithText* edits, int n,
                        bool folding) = nullptr;
    // Ordered, non-overlapping runs covering `range`, allocated from `a`;
    // answers how many. A gap between runs is unstyled text. Only ever asked
    // for the visible band — element.rs groups the visible lines and asks
    // per group — which is what lets a document of any size highlight
    // correctly with no whole-document span list anywhere.
    int (*styles)(void* data, Selection range,
                  const HighlightStyleResolver* resolver, Arena* a,
                  TextSpan** out) = nullptr;
    // Every foldable block, allocated from `a`. `changedRange` is
    // fold_ranges_for_edit's refinement; an implementation may ignore it and
    // answer for the whole document.
    int (*foldRanges)(void* data, Str text, Selection changedRange, Arena* a,
                      FoldRange** out) = nullptr;
    // The strings and comments in `range`, a byte range of the text last handed
    // over, as ordered, non-overlapping ranges clipped to `range`, allocated
    // from `a`; answers how many. The rest is code, also inside a string, as in
    // an interpolation, so none means only code. Character literals and regular
    // expressions count as strings.
    //
    // It answers from what is already parsed. -1, and a null function, leave
    // the answer to the language's SyntaxContextProvider. After a parse in the
    // background, call InputRefreshBracketMatches to be asked again.
    int (*syntaxContexts)(void* data, Selection range, Arena* a,
                          SyntaxContextRange** out) = nullptr;
    // The state is going away; free `data`.
    void (*drop)(void* data) = nullptr;

    Str Language() const;
    void Update(const InputEdit* edit, Str text, bool folding) const;
    void UpdateBatch(const InputEditWithText* edits, int n, bool folding) const;
    int Styles(Selection range, const HighlightStyleResolver* resolver,
               Arena* a, TextSpan** out) const;
    int FoldRanges(Str text, Selection changedRange, Arena* a,
                   FoldRange** out) const;
    int SyntaxContexts(Selection range, Arena* a,
                       SyntaxContextRange** out) const;
};

// element.rs compose_decoration_collections: decorations override the
// properties they set in application order. The input spans and result
// are ordered by `lo`. The caller supplies `cap` entries in each buffer.
int InputComposeSpans(TextSpan* spans, int n, const TextSpan* decs, int nDecs,
                      int cap, TextSpan* tmp);

struct NativeMenu;
struct InputContextMenuCapabilities;
// on_context_menu's handler: the native menu to fill (empty), what the field
// can do, and where the press was. base/input_core.h.
using InputContextMenuFn = void (*)(void* data, NativeMenu* menu,
                                    const InputContextMenuCapabilities& caps,
                                    Point position, App* app, Window* win);

// input::EditorScrollbarContext. The full record lives with the editor;
// the state only stores the renderer that receives it.
struct EditorScrollbarContext;
// input::EditorScrollbarRenderer. A frame element, or null to keep the
// integrated bar. The pointer is the caller's and is not notified.
using EditorScrollbarRenderer = El* (*)(void* user,
                                        EditorScrollbarContext* context,
                                        Ctx* cx);

struct InputState {
    InputKind kind = InputKind::Input;
    LayoutMode mode = {};
    // InputBaseState::focus_handle. All three mode aliases expose this same
    // retained handle, and AnyInputState forwards it without inspecting the
    // frame tree.
    FocusHandle focus = {};
    // selection_focus: a popup whose focus keeps the selection and the focus
    // ring. It does not keep the caret. The handle does not own the popup.
    FocusHandle selectionFocus = {};
    void SetSelectionFocus(FocusHandle popup);
    bool HasSelectionFocus(const Window* win) const;
    // input.rs's ("input-frame-focus", state id) keyed handle: what the
    // component's frame tracks, so it reads as focused while the focus is
    // anywhere inside it — on the editor or on a prefix or suffix control.
    // Not a tab stop. Made by the first frame that draws one.
    FocusHandle frameFocus = {};
    // InputAccessibility, copied for this frame. The strings are not owned.
    bool accessibilitySet = false;
    bool accessibilityHasRole = false;
    AccessibilityRole accessibilityRole = AccessibilityRole::None;
    Str accessibilityLabel = {};
    Str accessibilityPlaceholder = {};
    Str accessibilityAuthorId = {};
    bool accessibilityHasExpanded = false;
    bool accessibilityExpanded = false;
    bool accessibilityValueExposed = true;
    // Rust's `Rope`. NUL-terminated past `len` so a `const char*` reader still
    // works; the terminator is not counted.
    Vec<char> text;
    // Bumped by every splice of `text`, so whatever is derived from the whole
    // document — the syntax cache below — can tell an unchanged document from
    // a changed one without comparing it.
    uint64_t docVersion = 0;
    // ropey's line index, flat: the byte offset each line starts at, one
    // entry per line, lineStarts[0] = 0. Rust's Rope answers line_to_byte_idx
    // and byte_to_line_idx in O(log n) from its tree; this is the same answer
    // as a lookup, rebuilt lazily when docVersion moves. Read it through
    // InputLineStarts, never directly.
    Vec<int> lineStarts;
    uint64_t lineStartsVersion = 0;
    bool lineStartsValid = false;
    // The installed highlighter, if any — Rust's
    // `Rc<RefCell<Option<Box<dyn InputHighlighter>>>>` on the editor mode.
    // The facade that knows the language installs one; the destructor drops
    // it. The element queries it for the visible range every frame; the
    // implementation caches across frames and keys on docVersion.
    InputHighlighter highlighter = {};
    // The edits since the highlighter was last driven, in the order the text
    // funnels applied them -- what Rust hands to `update` (one) or
    // `update_batch` (several) from on_text_changed. Recorded only while a
    // highlighter is installed; a whole-value set, or more edits than the
    // log keeps, is highlightWhole, the whole-document update. hasPendingEdit
    // is Rust's `_pending_update`: the text moved since the last drive.
    Vec<InputHighlightEdit> highlightEdits;
    Vec<char> highlightRemoved;
    bool highlightWhole = false;
    int highlightChangeDepth = 0;
    bool hasPendingEdit = false;
    // last_input_edits: the batch copied into InputEditsEvent when a change
    // is emitted. A grouped replace accumulates; the next change clears it.
    // Snapshots live in lastInputEditBytes, not in a Vec of Str.
    Vec<InputEditSnapshot> lastInputEdits;
    Vec<char> lastInputEditBytes;
    // Set while replace_text_in_ranges owns the batch, so each splice adds
    // an edit and only the batch emits.
    bool holdEditBatch = false;
    // ime_original_text: the document before an unannounced composition.
    // The next change reports one replacement of this whole text. Empty is
    // a real original, so the flag is what distinguishes it from none.
    bool imeHaveOriginal = false;
    Str imeOriginal = {};
    Selection selectedRange = {};
    bool selectionReversed = false;
    // The word or line selected by a double or triple click. Dragging keeps
    // this range selected and extends by units of the same kind.
    bool hasSelectedWordRange = false;
    bool selectedRangeIsLine = false;
    Selection selectedWordRange = {};
    // selections.rs: the cursors other than the active one, in the order
    // they were added. Multi-line fields only; every single-cursor path
    // clears it, and the active one stays in `selectedRange`.
    Vec<CursorSelection> extraCursors;
    // column_select_start: where an alt(+shift) press landed, including how
    // far it sat past a short row's end. A negative offset means none.
    struct ColumnarPoint {
        int offset = -1;
        int columnsPastLineEnd = 0;

        bool IsValid() const { return offset >= 0; }
    } columnSelectStart;
    UndoManager undo;
    MaskPattern maskPattern = {};
    bool maskPatternSet = false;
    Str placeholder = {}; // owned
    bool focused = false;
    // The window this field is the focused one of, so that a field taken out
    // of the tree while focused can take its registration with it. Rust drops
    // a stale one lazily — `focused_input` checks the handle is still focused
    // — which needs a handle that outlives the view; here the state *is* the
    // registration, so it clears itself when it goes.
    Window* focusWin = nullptr;
    bool disabled = false;
    bool readonly = false;
    // enable_context_menu: whether a right-click opens the context menu. On
    // by default; off turns the menu off entirely, a custom one included.
    bool enableContextMenu = true;
    // on_context_menu: what a right click inside the field shows. The
    // themed field installs its menu here; handle_right_click_menu runs it
    // after the press is over.
    InputContextMenuFn contextMenuHandler = nullptr;
    struct Spelling* spelling = nullptr;
    InputContextMenuJob* contextMenuJobs = nullptr;
    void* contextMenuData = nullptr;
    // Frees contextMenuData when the handler is replaced or the state goes:
    // what the handler captured is the state's, as Rust's closure is.
    void (*contextMenuDrop)(void* data) = nullptr;
    // set_editor_paddings. The track includes them; the scroll range does not.
    Edges editorPaddings = {};
    bool editorPaddingsSet = false;
    // set_scrollbar_renderer. Null keeps the integrated bar. Not notified,
    // so a render pass can install it.
    EditorScrollbarRenderer scrollbarRenderer = nullptr;
    ScrollbarPlacement scrollbarPlacement = ScrollbarPlacement::BottomRight;
    void* scrollbarRendererUser = nullptr;
    void (*scrollbarRendererDrop)(void* data) = nullptr;
    // pending_context_menu: a right press waiting for its release, where it
    // was and the offset it landed on.
    bool hasPendingContextMenu = false;
    Point pendingContextMenuAt = {};
    int pendingContextMenuOffset = 0;
    InputHit pendingContextMenuHit = {};
    bool hasPendingContextMenuHit = false;
    int contextMenuOffset = -1;
    InputHit contextMenuHit = {};
    bool hasContextMenuHit = false;
    bool loading = false;
    // NumberInput's current directional bounds. Builder bounds are refreshed
    // each frame unless the state has been updated explicitly. Blur uses the
    // same bounds to clamp a completed numeric value.
    bool numberHasMin = false;
    bool numberHasMax = false;
    bool numberMinSet = false;
    bool numberMaxSet = false;
    double numberMin = 0;
    double numberMax = 0;
    // set_step. When set, it replaces the builder's step and the field
    // re-renders, because the step is reported to assistive technology.
    // A by-value step is not a single size, so only a fixed step is stored.
    bool numberStepSet = false;
    bool numberHasFixedStep = false;
    double numberFixedStep = 0;
    // A masked field draws one bullet per character. InputMode only.
    bool masked = false;
    // The projected Base/Themed Input style can also mask the rendered text.
    bool spellingMask = false;
    // last_layout.masked: the field was last drawn with bullets, by its own
    // flag or its element's, which is what its geometry is measured in.
    bool maskDrawn = false;
    // Atomic inline tokens. Owned; created on first use. Coordinates are
    // UTF-8 byte ranges of `text`.
    struct InlineTokenStore* tokens = nullptr;
    // Escape clears the field. Not on Android, where Escape is also back
    // (PlatCleanOnEscape).
    bool cleanOnEscape = false;
    bool submitOnEnter = false;
    // Overrides for InputTextInputConfiguration. Unset keeps assistance off.
    // The action key is Done unless the field is multi-line and does not
    // submit on enter, in which case it is Enter.
    bool hasInputAction = false;
    TextInputAction inputAction = TextInputAction::Unspecified;
    bool hasAutocorrect = false;
    bool autocorrect = false;
    bool hasAutocapitalize = false;
    Autocapitalize autocapitalize = Autocapitalize::None;
    // Input/Editor/Textarea::on_paste. The current frame's themed facade sets
    // this before BindInput points the window at the state. Returning true
    // consumes the action; false falls through to normal text insertion.
    InputPasteFn pasteHandler = nullptr;
    void* pasteHandlerData = nullptr;
    // Editor-only language editing preferences. They survive language
    // changes; the active LanguageConfig is resolved at each edit.
    bool autoClose = true;
    bool smartIndent = true;
    // Whether to outline the bracket at the caret and its partner.
    bool matchBrackets = true;
    // In multiline input, false makes Tab insert a literal tab at the caret.
    bool indentWithTab = true;
    // Delimiters this editor inserted, retained across edits and undo.
    Vec<AutoClosedPairRange> autoClosed;
    // searchable / replaceable: whether the built-in search panel and its
    // shortcut are enabled. Off by default, on for the code editor. This only
    // concerns the panel — an input that is not searchable still answers
    // InputSetSearchQuery and the other search methods, and lets Ctrl-F /
    // Cmd-F bubble up so an application can put its own search UI on top of
    // the same engine. replaceable defaults true; a field that cannot be
    // edited is not replaceable anyway, which InputIsReplaceable is what says.
    bool searchable = false;
    bool replaceable = true;
    SearchSession search;
    uint64_t searchActivationRevision = 0;
    // Code folding. The projection survives an edit; the icon boxes are the
    // last frame's and are rebuilt with it.
    FoldMap folds;
    Vec<FoldIconBox> foldIcons;
    // set_fold_placeholder_renderer / set_fold_background. Unset draws
    // nothing past the chevron. The boxes are where the last frame's
    // placeholders landed, the way the chevrons leave theirs.
    FoldPlaceholderRenderer foldPlaceholder = {};
    bool hasFoldBackground = false;
    Rgba foldBackground = {};
    Vec<FoldIconBox> foldPlaceholders;
    bool lastFoldBackgroundSet = false;
    Bounds lastFoldBackground = {};
    // The line-number + fold strip, which is what says where the gutter is.
    // Rust hangs a hitbox over the whole column and shows the chevrons
    // while it is hovered; the column is the same x for every row, so one
    // visible row's cell locates it. y/h of this box are one row; the
    // hover test uses the editor's clip for the vertical extent.
    Bounds gutterBox = {};
    float gutterLaneW = 0;
    float gutterGap = 0;
    float scrollbarClearance = 0;
    Side gutterSide = Side::Left;
    GutterColumn gutterOrder[kGutterColumnCount] = {
        kDefaultGutterOrder[0], kDefaultGutterOrder[1], kDefaultGutterOrder[2],
        kDefaultGutterOrder[3]};
    bool softWrap = true;
    // show_whitespaces: paint a mid-dot on every space and an arrow on
    // every tab. Off until the editor's status bar turns it on.
    bool showWhitespaces = false;
    // scroll_beyond_last_line / cursor_surrounding_lines: -1 is None
    // (the default heuristic), >= 0 is Some(n). VSCode's
    // editor.scrollBeyondLastLine and editor.cursorSurroundingLines.
    int scrollBeyondLastLine = -1;
    int cursorSurroundingLines = -1;
    // text_align: 0 left, 1 center, 2 right.
    int align = 0;
    // A press is down and every move until the release extends the selection.
    bool selecting = false;
    // A selection drag that has reached the edge of a scrolled field keeps
    // scrolling it. Single-line fields have nowhere to go and never set it.
    AutoScroll autoScroll;
    // This field's caret clock, InputState::blink_cursor. Created on first
    // use, so an InputState stays a plain value.
    EntityId blink = {};
    Listener onChange = {};
    // The themed input binds its frame-owned suggestion popup here.
    Listener onSuggestionEvent = {};
    Listener captureSuggestionAction = {};
    // Subscribe to InputEditsEvent. Runs before onChange for the same edit.
    Listener onEdits = {};
    // validate: `Fn(&str, &mut App) -> bool`. A plain function pointer plus
    // its captured value, the way Listener carries one.
    bool (*validate)(Str text, int64_t arg) = nullptr;
    int64_t validateArg = 0;
    // The text run the element last painted, so a press can be turned into an
    // offset. Rust keeps `last_bounds` + `last_layout` for the same reason;
    // in a multi-line field this is the *first* row, and the ones under it are
    // found by stepping `lastLineH` down from it, a wrapped line taking as
    // many steps as the wrap map gives it visual rows.
    Bounds lastBounds = {};
    float lastFont = 0;
    float lastLineH = 0;
    // The weight word those rows were drawn with — weight, italic, mono,
    // features and the family's bits — so a press is measured against the
    // same advances they were laid out with. Render seeds it from the
    // field's own style merged with `cascadeFontWord`; PrepareEl replaces it
    // with the bound run's word once the text style has cascaded onto it.
    uint16_t lastFontWord = 0;
    // The bound run's whole word as PrepareEl last resolved it: what the
    // ancestors' text style (a view root's font_family or font_weight)
    // added to the field's own. Render cannot see its ancestors, so it reads
    // last frame's answer here and ShowTabs and the wrap map measure in the
    // face the run will paint with.
    uint16_t cascadeFontWord = 0;
    // display_map/text_wrapper.rs: every logical line's visual rows.
    InputWrapMap wrap;
    // WrappingIndent: 1 is Same (the default), 0 is None.
    uint8_t wrappingIndent = 1;
    // DiagnosticSet: what a provider published over this document, in
    // document order. Rust keeps a SumTree so a range query is a seek; there
    // are tens of these on a screen, so this is the flat list the painter and
    // the hover both walk.
    Vec<Diagnostic> diagnostics;
    // The one the pointer is over, and where it was — `state.diagnostic_
    // popover()` in Rust, which the overlay turns into a popover. -1 is none.
    int hoverDiagnostic = -1;
    float hoverDiagnosticX = 0;
    float hoverDiagnosticY = 0;
    // The symbol under the pointer or caret, and who is asked about it —
    // `hover_popover` in Rust. The range is the word it was asked for, which
    // is what keeps it from asking again while the pointer stays inside it.
    HoverFn hoverProvider = nullptr;
    void* hoverData = nullptr;
    Str hoverText = {};
    Selection hoverRange = {};
    float hoverX = 0;
    float hoverY = 0;
    // The 150 ms Rust waits before asking, and only when nothing is showing:
    // a popover already up moves from word to word with no delay at all,
    // which is `should_delay = hover_popover.is_none()`. A frame is the clock
    // here, so this is when the question may be asked and what it is about.
    double hoverDueAt = 0;
    Selection hoverPending = {};
    bool hoverAsked = true;
    // A caret-opened or dismissed popover is stable until the pointer moves.
    bool hoverWaitForMouse = false;
    Point hoverMousePosition = {};
    // Also invalidates a synchronous answer if the provider re-enters input.
    uint64_t hoverRequestVersion = 0;
    // Lsp::signature_help_provider and what it answered.
    SignatureHelpFn signatureHelpProvider = nullptr;
    SignatureHelpTriggerFn signatureHelpTrigger = nullptr;
    void* signatureHelpData = nullptr;
    SignatureHelpSession signatureHelp;
    // Lsp::document_highlight_provider and its last answer.
    DocumentHighlightsFn documentHighlightProvider = nullptr;
    void* documentHighlightData = nullptr;
    InputDocumentHighlights documentHighlights;
    InputBracketMatches bracketMatches;
    // The words that SelectNextOccurrence selected at the carets and their
    // matches. While these are the selections, it matches whole words.
    Vec<Selection> selectedWords;
    // Lsp::rename_provider and the rename in progress.
    RenameFn renameProvider = nullptr;
    PrepareRenameFn prepareRename = nullptr;
    void* renameData = nullptr;
    RenameSession rename;
    // The editor this field renames a symbol of.
    InputState* renameEditor = nullptr;
    // has_overlay_action_handler: the element that draws this editor draws its
    // overlays too. The unstyled one by itself does not.
    bool drawsOverlays = false;
    // The colours a provider found in the document, and who is asked. Rust
    // asks on a timer after every edit and diffs the answer; this asks the
    // frame after the edit, which is the same answer a frame sooner.
    DocumentColorFn documentColorProvider = nullptr;
    void* documentColorData = nullptr;
    Vec<DocumentColor> documentColors;
    bool documentColorsDirty = true;
    InputInlayHints* inlayHints = nullptr;
    // The snippets being filled in (base/input_snippet.h).
    struct InputSnippets* snippets = nullptr;
    // EditorExtras::range_decorations: the geometric range decorations
    // (base/input_editor.h), made on the first
    // InputCreateRangeDecorationsCollection and dropped with the state.
    RangeDecorationsState* rangeDecorations = nullptr;
    // EditorExtras::gutter_decorations / overview_ruler_decorations. The
    // strip width is 3px until set_gutter_decorations_width says otherwise.
    // editorForeground is the fallback a mark with no color paints in.
    GutterDecorationsState* gutterDecorations = nullptr;
    EditorSpacers* spacers = nullptr;
    OverviewRulerDecorationsState* overviewDecorations = nullptr;
    float gutterDecorationsWidth = 3.f;
    Rgba editorForeground = {0x17, 0x17, 0x17, 255};
    // EditorExtras::decorations: the text decoration collections
    // (base/input_editor.h), made on the first
    // InputCreateDecorationsCollection and dropped with the state. Edits move
    // both stores the same way (InputDecorationsAdjustForEdit).
    DecorationCollectionsState* textDecorations = nullptr;
    // The rows the editor element painted last frame, for element.rs's
    // geometry queries (InputLastRangeCorners and its siblings in
    // base/input.h). Frame-arena memory, written while the frame is built
    // and read only once it is over; `paintedRowsFrame` says which frame.
    struct InputPaintedRows* paintedRows = nullptr;
    uint64_t paintedRowsFrame = 0;
    // Width of the most recently laid-out left gutter, or -1 before layout.
    float textOriginOffset = -1.f;
    // EditorLanguage::syntax: the SyntaxContextProvider this editor's
    // language answered, kept while neither the language nor the
    // LanguageProvider changes — the provider owns a parse of this document.
    // Made on the first question, dropped with the state.
    InputSyntaxCache* syntaxCache = nullptr;
    // The code action menu, and who fills it — cmd-. / ctrl-. asks whatever
    // is selected. Rust asks every registered provider and puts the answers
    // in one list.
    CodeActionSession codeActions;
    // Rust holds a `Vec<Rc<dyn CodeActionProvider>>` and asks every one of
    // them, putting the answers in one list; each item remembers which
    // provider it came from so performing it goes back to that one.
    Vec<CodeActionProviderEntry> codeActionProviders;
    // The first slot, under the name the one-provider callers already use.
    // Writing it is the same as registering one provider.
    CodeActionFn codeActionProvider = nullptr;
    void* codeActionData = nullptr;
    // The inline suggestion in front of the caret, and who is asked for one.
    // A field with no provider never shows one.
    InlineCompletionFn inlineCompletionProvider = nullptr;
    void* inlineCompletionData = nullptr;
    // CompletionProvider::inline_completion_debounce. Rust defaults to 300
    // ms but a provider may choose another duration.
    float inlineCompletionDebounceMs = kInlineCompletionDebounceMs;
    InlineCompletion inlineCompletion;
    // The semantic tokens a provider published, and who is asked. Rust
    // debounces the request 100 ms after an edit and diffs the answer; this
    // asks the frame after the edit, like the document colours beside it.
    SemanticTokensFn semanticTokensProvider = nullptr;
    void* semanticTokensData = nullptr;
    // The legend the provider's `token_type` indexes into. Rust asks the
    // provider for it every time; a provider here declares it once beside
    // the function.
    const Str* semanticLegend = nullptr;
    int nSemanticLegend = 0;
    Vec<SemanticSpan> semanticTokens;
    bool semanticTokensDirty = true;
    // Go to definition: who is asked, what the last question found, and the
    // host's hook for showing a document itself. A state with no provider
    // never underlines anything and never answers the action.
    DefinitionFn definitionProvider = nullptr;
    void* definitionData = nullptr;
    ShowDocumentFn showDocument = nullptr;
    void* showDocumentData = nullptr;
    HoverDefinition hoverDef;
    // The completion menu, and who fills it. A state with no provider never
    // opens one, which is every field that is not a code editor.
    CompletionSession completion;
    CompletionFn completionProvider = nullptr;
    void* completionData = nullptr;
    // set_overlay_action_handler: a host drawing its own popover takes the
    // keys before the editor's own menu does.
    OverlayActionFn overlayAction = nullptr;
    void* overlayActionData = nullptr;
    // completion_inserting / silent_replace_text: an edit the editor made on
    // the reader's behalf — accepting an item, performing an action — is not
    // typing, so it does not open a menu or ask for a suggestion.
    bool silentReplace = false;
    // is_completion_trigger and completionItem/resolve, both optional: the
    // built-in rule and no resolving are what a provider that names neither
    // gets.
    CompletionTriggerFn completionTrigger = nullptr;
    CompletionResolveFn completionResolve = nullptr;
    // CompletionMenuOptions::max_width, which the menu is drawn to.
    float completionMenuMaxW = kCompletionMenuMaxW;
    // Lsp::completion_highlighter. Defaults to highlight_prefix. The menu
    // reads it every frame, so swapping it repaints an open menu.
    CompletionHighlighter completionHighlight = {nullptr, HighlightPrefix};
    // The box the rows were laid out in as a whole, which is the scrolled
    // height once soft wrap has had its say.
    Bounds contentBox = {};
    // A single-line field drew its inline tokens as chips this frame, in one
    // row whose box is lastBounds: the hit test and the caret walk that row's
    // text runs and chips rather than one shaped run.
    bool chipLine = false;
    bool revealSingleLineCaret = false;
    // The height inside the box of an auto-grow field that something, such as
    // max_h, keeps from the height of its rows. 0 while it has room for them.
    float limitedViewH = 0;
    // Where the caret of an empty field stands, from the left of the element
    // that draws it: the placeholder has no say in that beyond its edge.
    float emptyCaretX = 0;
    // A reveal asked for while lines above its target still waited to be
    // wrapped: the target, or -1, which the next frame reveals again once it
    // has wrapped them. The surrounding-lines edge goes with it.
    int revealAfterWrap = -1;
    bool revealAfterWrapEdge = false;
    // input_bounds: the whole field, what a press outside the run maps against.
    Bounds inputBounds = {};
    // revealed_viewport: the fully visible part of the window this field
    // last asked a scroller to bring it into. Cleared when focus really
    // leaves, including a blur while the field is not mounted, so the next
    // focus asks again. A field that is merely not drawn keeps it, and
    // manual scrolling in between is left alone.
    bool hasRevealedViewport = false;
    Bounds revealedViewport = {};
    // The frame that published caretWinX/Y. A multi-line reveal uses them
    // only when they belong to this frame.
    uint64_t caretGeomFrame = 0;
    // input/popovers::Popover's trigger and laid-out surface. RangeOut fills
    // the first from the active symbol/diagnostic; BoundsOut fills the second
    // after Positioner has moved it. Together they keep the hover alive while
    // the pointer crosses from the editor into its popover.
    Selection popoverTriggerRange = {};
    Bounds popoverTriggerBounds = {};
    Bounds popoverBounds = {};
    // scroll_handle: how far the field has scrolled under its own box, and
    // the box it scrolls inside. Positive-down, as El::ScrollY takes it; Rust
    // keeps the same pair, negative, on a ScrollHandle.
    float scrollX = 0;
    double scrollY = 0;
    // A virtualized band is laid out relative to its first row in a tall
    // document, so a physical float never carries the full document Y.
    double layoutOriginY = 0;
    double deferredScrollY = 0;
    float deferredScrollX = 0;
    bool hasDeferredScroll = false;
    float viewW = 0;
    float viewH = 0;
    // Where the caret last landed, in window coordinates: the bottom of the
    // glyph, so a menu under it is `caretWinY + 4`. Written at write-back
    // (this frame, for a menu's prepaint) and again at paint. `cursor_layout()`
    // in Rust. A reader during render still sees the previous frame.
    float caretWinX = 0;
    float caretWinY = 0;
    // The caret's x inside the run, measured when it was last painted, and
    // the whole scrolled height. `last_layout` is what Rust reads them off.
    float caretX = 0;
    float contentW = 0;
    double contentH = 0;
    // longest_line_width: the widest unwrapped line for this document and
    // font. The byte-longest line is only a candidate; a shorter visible
    // line can render wider, and the stored width does not shrink when
    // that line scrolls out of view. Empty text stays 0 so a placeholder
    // is not scrollable content. element.rs LongestLineKey.
    // InputLongestRow's answer, and the document it is for. -1 is not asked.
    mutable int longestRow = -1;
    mutable uint64_t longestRowDoc = 0;
    bool longestLineSet = false;
    uint64_t longestLineDoc = 0;
    int longestLineRow = -1;
    int longestLineLen = 0;
    float longestLineFont = 0;
    uint16_t longestLineWord = 0;
    int longestLineTab = 0;
    float longestLineW = 0;
    struct InputLongLineCache* longLines = nullptr;
    bool revealCellCaret = false;
    // The same for the caret of any line, measured if no cell index has it.
    bool revealCaretX = false;
    // scroll_bounce: precise scrolling stretches a multi-line field past its
    // ends. A line wheel only scrolls. The default follows the platform.
    bool scrollBounce = base::PlatScrollBounce();
    // Owned by input.cpp. Null until the field first scrolls.
    ScrollOverscroll* overscroll = nullptr;
    // Suppressed while set_value writes the text, so a programmatic write is
    // not reported as the user having typed.
    bool emitEvents = true;
    // ime_marked_range: the text the input method has put in provisionally,
    // which is the document's until the composition commits or is abandoned.
    // Rust keeps an Option; `imeMarking` is the Some.
    Selection imeMarked = {};
    bool imeMarking = false;
    // InputState is held by the view in C++. Remember the view to notify
    // when the platform input handler clears its composition.
    EntityId imeRenderOwner = {};
    // ime_anchor: the field origin and caret the platform was last told
    // about. Invalid after blur, so the next focus reports the caret again.
    bool imeAnchorValid = false;
    float imeAnchorOriginX = 0;
    float imeAnchorOriginY = 0;
    float imeAnchorCaretX = 0;
    float imeAnchorCaretY = 0;
    // caretX is relative to the run. A single-line field does not publish
    // caretWin, so the anchor needs this half too.
    float imeAnchorCaretRelX = 0;
    // preferred_column: the column a vertical move aims for, so walking down
    // past a short line and back up returns to where it started. -1 for none.
    int preferredColumn = -1;
    // The x Rust remembers beside it, which is what a walk over *display*
    // rows aims at — a column means nothing halfway through a wrapped line.
    // -1 for none; cleared by every move that is not part of the walk.
    float preferredX = -1;
    // Which side of a soft-wrap boundary the live caret belongs to. The byte
    // offset alone cannot distinguish the previous row's end from the next
    // row's start.
    bool cursorLineEndAffinity = false;
    // prepaint_caret_geometry. Document coordinates: y is the caret top with
    // no vertical scroll applied, x is the content x. A resize keeps owning
    // the vertical reveal while the new row is still unshaped, until a scroll
    // moves the offset (a wheel packet included, even before the next paint).
    bool caretGeomValid = false;
    bool resizeRevealOwned = false;
    float caretGeomX = 0;
    double caretGeomY = 0;
    float caretGeomW = 0;
    float caretGeomH = 0;
    float caretGeomScrollX = 0;
    double caretGeomScrollY = 0;
    float caretGeomViewW = 0;
    float caretGeomViewH = 0;
    float caretGeomLineH = 0;
    // touch.rs TouchSelection: the range the last touch gesture left, the
    // edit menu, and the handle a finger is dragging. `touchLive` is Rust's
    // `range.is_some()`; the handles and the menu are gone the moment the
    // selection is anything else (InputTouchSelection, base/input.h). The
    // edge is a SelectionEdge (base/touch_selection.h): 0 start, 1 end.
    bool touchLive = false;
    Selection touchRange = {};
    bool touchMenuOpen = false;
    bool touchDragging = false;
    uint8_t touchDragEdge = 0;
    Point touchDragOffset = {};

    ~InputState();
};

// Which way a move went, which decides whether scroll_to may pull the view
// back the other way. Rust's MoveDirection.
enum class InputMoveDir : uint8_t {
    None,
    Up,
    Down
};

// scroll_to: the offset that brings the caret into view, from where the field
// is now. `caretY` is the top of the caret's visual row and `caretX` its
// position across the run. reveal_row keeps that whole row inside the
// viewport, then the content clamp. A move that went up will not be answered
// with a downward scroll, and the other way about.
void InputScrollToCaret(InputState* s, float caretX, float caretY,
                        InputMoveDir dir);
// reveal_row. Positive-down: Rust's offset is this value negated. The row
// occupies [rowTop, rowTop + lineH]. A viewport shorter than a row aligns
// the row's start and stays there when asked again.
float InputRevealRow(float scrollY, float rowTop, float lineH, float viewH,
                     float edge);
// layout_cursors' resize half. Vertical only: a focused caret that was fully
// inside the previous viewport (or a resize that still owns it, and whose
// scroll has not moved) is revealed when the view size or the line height
// changes. `lineH` <= 0 uses the field's last line height.
bool InputRevealCaretOnResize(InputState* s, float newViewW, float newViewH,
                              float lineH);
// The caret box paint just measured, kept for the next resize check.
void InputRememberCaretGeometry(InputState* s);
// element.rs request_reveal: a focused field asks once per fully-visible
// viewport. A single-line field asks for all of itself. A multi-line one
// asks for the caret's line, or its top 120px when it has no caret this
// frame. The box is dilated by 8px for the field's padding and border.
void InputRequestReveal(InputState* s, Window* win);
// ScrollPadding: the vertical clearance to retain when revealing a text
// position. `scroll_to` picks SurroundingLines for a directed move and Minimal
// otherwise; search picks the two on its own.
enum class InputScrollPadding : uint8_t {
    Minimal,
    SurroundingLines
};
// scroll_to_with_padding: the same reveal with the direction restriction and
// the padding chosen independently. Search uses surrounding lines without
// restricting movement to match order: after a manual scroll the order of
// the matches says nothing about which way the viewport has to go.
void InputScrollToCaretWithPadding(InputState* s, float caretX, float caretY,
                                   InputMoveDir dir,
                                   InputScrollPadding padding);
// empty_bottom_height / cursor_surrounding_padding. `overrideRows` and
// `overrideLines` are -1 for None. The editor example's status bar is
// what turns the overrides.
float InputEmptyBottomHeight(bool isCodeEditor, int overrideRows,
                             float viewportH, float lineH);
// clamp_vertical_scroll_offset. Positive-down: the range is
// [0, max(0, scroll height − viewport)]. Content shorter than the
// viewport stays at the top.
float InputClampVerticalScrollOffset(float scroll, float scrollHeight,
                                     float viewportH);
// line_number_len: the gutter reserves three digits for a small document,
// then follows the line count up to seven. displayed_line_number: a number
// past nine digits shows as 999,999,999 rather than widening the gutter.
int InputLineNumberLen(int totalLines);
int InputDisplayedLineNumber(int number);
// Width the last layout reserved for the gutter, including its text gap and
// any enabled folding or decoration lanes. Zero before layout.
float InputLineNumberWidth(const InputState* s);
// Input offsets use positive-right/down DIPs. Read the current offset, or
// request one to be clamped and applied by the next layout.
Point InputScrollOffset(const InputState* s);
void InputSetScrollOffset(InputState* s, App* app, Window* win, Point offset);
// Keep the horizontal offset and avoid float quantization on the Y axis.
double InputScrollYF64(const InputState* s);
double InputContentHeightF64(const InputState* s);
void InputSetScrollYF64(InputState* s, App* app, Window* win, double y);
void InputScrollByYF64(InputState* s, App* app, Window* win, double deltaY);
float InputCursorSurroundingPadding(bool isAutoGrow, int overrideLines,
                                    int visibleLines, float lineH);
// A negative `caretX` leaves the sideways offset alone, which is what
// scrolling to something that is not the caret wants: a search match is a
// row to bring into view, and how far across it sits is not measurable
// outside a paint.
void InputScrollToOffset(InputState* s, int offset, InputMoveDir dir);
// update_scroll_offset: clamp `offset` (null is the current one) into what
// the content leaves to scroll — a single line never scrolls down — and
// store it. Notifies, and answers true, only when the offset moved.
// Positive-down here, where Rust's ScrollHandle is negative-down.
bool InputUpdateScrollOffset(InputState* s, App* app, Window* win,
                             const Point* offset);
// on_scroll_wheel: the wheel's delta in pixels, applied through
// update_scroll_offset. A diagnostic popover is put away (and notified) even
// when the clamp kept the offset. True when the offset moved, or when the
// text has room to scroll along the axis the wheel mostly moves on, so a
// field that can scroll keeps the wheel even at its end.
// `phase` is the wheel's touch phase: a finger scrolling the field steps the
// touch selection's edit menu aside until it lifts (edit_menu_on_scroll).
// `precise` is ScrollDelta::Pixels. A line wheel never stretches.
bool InputOnScrollWheel(InputState* s, App* app, Window* win, float dx,
                        float dy, TouchPhase phase = TouchPhase::Moved,
                        bool precise = false, bool mayStretch = true);
// How far the text is drawn from its clamped scroll this frame. Steps the
// spring and asks for another frame while it is moving.
float InputBouncePaint(InputState* s, Window* win);
void InputSetScrollBounce(InputState* s, bool on);
void InputScrollToOffsetWithPadding(InputState* s, int offset, InputMoveDir dir,
                                    InputScrollPadding padding);
// The same, for wherever the caret is now: the row it is on and the x the
// last paint measured.
void InputScrollToCursor(InputState* s, InputMoveDir dir);

// value() / the NUL-terminated view of it. Neither allocates.
Str InputValue(const InputState* s);
// The line index over the document — InputState::lineStarts, rebuilt here
// when docVersion moved. Every answer the flat Rope* helpers scan the
// document for is a lookup against it; use these wherever an InputState is
// in hand and the Rope* spelling only where there is none. The pointer they
// take is const because reading a lazily filled cache is a read.
const Vec<int>& InputLineStarts(const InputState* s);
int InputLinesLen(const InputState* s);
int InputLineStartOffset(const InputState* s, int row);
Str InputSliceLine(const InputState* s, int row);
RopePoint InputOffsetToPoint(const InputState* s, int offset);
const char* InputCStr(const InputState* s);
// unmask_value(): the text with the mask's separators taken back out.
Str InputUnmaskValue(Arena* a, const InputState* s);
// selected_text().
Str InputSelectedValue(const InputState* s);
bool InputIsMultiLine(const InputState* s);
bool InputIsSingleLine(const InputState* s);
bool InputIsEditable(const InputState* s);
// Undo and redo do nothing while the field is disabled or read-only. Their
// history is kept for when it is editable again, unless the text changes in
// the meantime.
void InputSetEditability(InputState* s, bool disabled, bool readonly);
// Returns true if an IME composition is in progress.
bool InputIsComposing(const InputState* s);
// state.rs PasteTarget: the document and selections a Paste was asked to
// replace, taken when the action ran so a clipboard read that resolves later
// can tell whether it still applies. Two equal targets mean an edit made for
// one still applies to the other.
struct InputPasteTarget {
    uint64_t documentRevision = 0;
    Selection active = {};
    bool reversed = false;
    Vec<Selection> extra;

    bool operator==(const InputPasteTarget& o) const;
    bool operator!=(const InputPasteTarget& o) const { return !(*this == o); }
};
// paste_target.
InputPasteTarget InputPasteTargetOf(const InputState* s);
// insert_clipboard: the clipboard's text inserted the way Paste does. A
// clipboard without text leaves the selection alone.
void InputInsertClipboard(InputState* s, App* app, Window* win,
                          const ClipboardItem& item);
// is_copyable: any non-empty cursor may leave the field. A caret plus a
// range still copies the range. A masked field may not — what it shows is
// not what it holds, and a copy or a cut would put what it holds on the
// clipboard.
bool InputIsCopyable(const InputState* s);
// cursor(): the caret offset, which end of the selection depends on which way
// it was dragged.
int InputCursor(const InputState* s);
// UTF-8 byte offset of the text under the right click that last opened the
// context menu, or of the caret when InputShowContextMenu opened it. Returns
// -1 before a context menu has opened, including during a pending press.
int InputContextMenuOffset(const InputState* s);
// What that right click was over. False when InputShowContextMenu opened it.
bool InputContextMenuHit(const InputState* s, InputHit* out);
// show_context_menu: opens the context menu at the caret, as a right click
// there would. The selection is kept, so the menu's Cut and Copy act on it.
// The menu opens below the caret, inside the field when the caret is scrolled
// out of view. False, opening nothing, while the field is disabled, its
// context menu is off, no menu is set, a popup owns the interaction, or before
// the field is laid out, so the key can reach an enclosing menu.
bool InputShowContextMenu(InputState* s, App* app, Window* win);
// cursor_position(): the row the caret is on, and its column counted in
// characters (Position::character), not bytes; InputOffsetToPoint has bytes.
RopePoint InputCursorPosition(const InputState* s);

// set_value(): replaces the text, resets the selection to the end, and clears
// the undo history — the programmatic write, not an edit.
void InputSetValue(InputState* s, Str value);
void InputSetUndoGroupInterval(InputState* s, double milliseconds);
// default_value(): the builder's initial text, put in as it is — normalized
// the way typed input is, but not validated, so a value a mask would refuse
// is still shown and the user can edit their way out of it. Not an edit:
// no history, no event, and the selection stays where it was.
void InputDefaultValue(InputState* s, Str value);
// replace_all():the same replacement, but recorded so it can be undone.
void InputReplaceAll(InputState* s, App* app, Window* win, Str value);
void InputSetPlaceholder(InputState* s, Str value);
// TextareaState::set_auto_grow / set_rows: grow between the two row counts,
// or a fixed row count (which an auto-growing textarea also takes as its
// maximum). Both only make sense on a textarea.
void TextareaSetAutoGrow(InputState* s, int minRows, int maxRows);
void TextareaSetRows(InputState* s, int rows);
void InputSetMaskPattern(InputState* s, MaskPattern pattern);
// input_action / autocorrect / autocapitalize. Each stores an override.
// The action key still emits PressEnter. Autocorrect also enables word
// suggestions. Capitalization is independent of autocorrect.
void InputSetInputAction(InputState* s, TextInputAction action);
void InputSetAutocorrect(InputState* s, bool autocorrect);
void InputSetAutocapitalize(InputState* s, Autocapitalize mode);
// text_input_configuration. Masking is presentation, not content type, so
// revealing a password does not turn assistance on.
TextInputConfiguration InputTextInputConfiguration(const InputState* s);
// clean(): empties the field.
void InputClean(InputState* s, App* app, Window* win);
// insert() / replace(): a programmatic edit, recorded as one atomic step.
// Insert puts the text at the caret; replace puts it over the selection (or
// the input method's marked text). Either leaves the caret after it.
void InputInsert(InputState* s, App* app, Window* win, Str value);
void InputReplace(InputState* s, App* app, Window* win, Str value);

// previous_boundary / next_boundary: one character either way.
int InputPreviousBoundary(const InputState* s, int offset);
int InputNextBoundary(const InputState* s, int offset);
// start_of_line / end_of_line, and the two word boundaries movement.rs asks
// for. A single-line field answers 0 and len for the first pair, as Rust does.
// A code editor that soft-wraps answers the *visual* row's ends first and the
// logical line's on a second press, which is what `soft_wrap &&
// is_code_editor()` gates in Rust; the window is what the wrapped row is
// measured against, and without one the answer is the logical line.
int InputStartOfLine(const InputState* s, Window* win = nullptr);
int InputEndOfLine(const InputState* s, Window* win = nullptr);
int InputPreviousStartOfWord(const InputState* s);
int InputNextEndOfWord(const InputState* s);
int InputPreviousStartOfWordAt(const InputState* s, int offset);
int InputNextEndOfWordAt(const InputState* s, int offset);
int InputNextWordDeleteEndAt(const InputState* s, int offset,
                             bool stopAtWhitespace);

// move_to(): drops the selection and puts the caret at `offset`.
void InputMoveTo(InputState* s, App* app, Window* win, int offset);
void InputMoveToWithAffinity(InputState* s, App* app, Window* win, int offset,
                             bool lineEndAffinity);
// select_to(): drags the live end of the selection to `offset`.
void InputSelectTo(InputState* s, App* app, Window* win, int offset);
void InputSelectToWithAffinity(InputState* s, App* app, Window* win, int offset,
                               bool lineEndAffinity);
void InputSelectAll(InputState* s, App* app, Window* win);
void InputUnselect(InputState* s, App* app, Window* win);
void InputSetSelectedRange(InputState* s, App* app, Window* win, int a, int b);
// is_selection_reversed: the caret is at the start of a non-empty range.
bool InputIsSelectionReversed(const InputState* s);
// set_selected_range_with_direction. `reversed` puts the caret at `a` and
// the anchor at `b`. An empty range, including one whose start is past its
// end, collapses to a caret and is not reversed.
void InputSetSelectedRangeWithDirection(InputState* s, App* app, Window* win,
                                        int a, int b, bool reversed);
// EntityInputHandler::set_selected_text_range. `startUtf16`/`endUtf16` are
// UTF-16 offsets, which may arrive backwards. The end that moved becomes
// the cursor, so dragging the start handle leaves a reversed selection.
// Text and undo history are left alone. Out of range clamps to the document.
void InputSetSelectedTextRangeUtf16(InputState* s, App* app, Window* win,
                                    int startUtf16, int endUtf16);
// EntityInputHandler::text_for_range: the text the platform's input method
// asks for around the caret, `startUtf16..endUtf16` snapped to characters
// and clamped to the document. `*adjustedStart`/`*adjustedEnd` (either may
// be null) receive the UTF-16 range actually answered. A masked field
// answers one bullet per UTF-16 unit instead, so the redacted text stays
// aligned with the platform's range and the secret never leaves the field.
TempStr InputTextForRangeUtf16Temp(const InputState* s, int startUtf16,
                                   int endUtf16, int* adjustedStart,
                                   int* adjustedEnd);
// EntityInputHandler::text_length_utf16: the whole document's length in
// UTF-16 units. A platform uses it to learn the handler has a document at
// all — iOS only makes the view first responder, and so only shows the
// on-screen keyboard, when it can tell the document's range — so a mobile
// host's text-input adapter answers with it.
int InputTextLengthUtf16(const InputState* s);
// selection.rs: what a double and a triple click take.
void InputSelectWord(InputState* s, App* app, Window* win, int offset);
void InputSelectLine(InputState* s, App* app, Window* win, int offset);

// ─── multiple cursors (selections.rs, cursor.rs Selections) ───────────────
//
// A multi-line field can carry more than one cursor. The active one is
// `selectedRange`; the rest are `extraCursors`. Every keyboard move, select
// and edit fans out over all of them, and anything that places the caret
// outright — a click, set_selected_range, select_all — drops the extras.

struct InputSelection {
    Selection range = {};
    bool reversed = false;
};

// UTF-8 byte ranges with their direction, active selection first and the
// rest in text order. A caret is never reversed.
Vec<InputSelection> InputSelections(const InputState* s);
// InputState::begin_undo_group: edits made until the matching
// InputEndUndoGroup, typing and IME commits included, undo and redo as one
// step.
//
// A group can stay open across key events and cursor moves, which is what a
// modal editing layer needs for an insert session. Calls nest and only the
// outermost pair makes the step. Undo restores the selections from when the
// group opened and redo those from when it closed. Undo and redo close an open
// group first, and a later InputEndUndoGroup with nothing open does nothing.
void InputBeginUndoGroup(InputState* s);
void InputEndUndoGroup(InputState* s);
// Restore the full set in the same format. Overlaps merge and the active
// selection keeps its direction. Single-line inputs use the first entry.
// An empty list leaves the current selections untouched.
void InputSetSelections(InputState* s, App* app, Window* win,
                        const InputSelection* selections, int count);
inline void InputSetSelections(InputState* s, App* app, Window* win,
                               const Vec<InputSelection>& selections) {
    InputSetSelections(s, app, win, selections.els, len(selections));
}

// selections.len().
int InputCursorCount(const InputState* s);
// remove_all_but_active.
void InputRemoveExtraCursors(InputState* s);
// merge_overlapping: cursors that overlap or touch become one, keeping the
// active one active.
// Two selections that only touch stay apart: typing replaces each of them.
void InputMergeOverlappingCursors(InputState* s);
// add_cursor_at: an alt-click. Refused inside an existing selection or on
// top of an existing caret, and in a single-line field.
void InputAddCursorAt(InputState* s, App* app, Window* win, int offset);
// add_selection: another cursor over `a..b`, keeping the ones already there.
// A range already inside a selection adds nothing. Overlaps merge. A
// single-line field has no second cursor, so the call replaces the selection.
void InputAddSelection(InputState* s, App* app, Window* win, int a, int b);
// build_columnar_selection: an alt+shift drag. One selection per row between
// the two offsets, each over the same column span.
void InputBuildColumnarSelection(InputState* s, App* app, Window* win,
                                 InputState::ColumnarPoint start,
                                 InputState::ColumnarPoint end);
inline void InputBuildColumnarSelection(InputState* s, App* app, Window* win,
                                        int startOffset, int endOffset) {
    InputBuildColumnarSelection(s, app, win, {startOffset, 0}, {endOffset, 0});
}
// replace_text_in_ranges: disjoint edits applied highest-first in one undo
// step, leaving one collapsed cursor after each. `ranges[0]` is the active
// cursor's edit and stays active. Returns false when the field is not
// editable.
bool InputReplaceTextInRanges(InputState* s, App* app, Window* win,
                              const Selection* ranges, const Str* texts, int n);
// EditorState::replace_ranges: replace disjoint UTF-8 byte ranges in the
// current text as one undo step.
//
// Each edit's range is read against the text before the edits, in any order,
// and clipped to character boundaries like InputSetSelectedRange. No edits,
// or overlapping ranges, leave the document unchanged. Goes through on a
// disabled or readonly editor, as every programmatic write does.
void InputReplaceRanges(InputState* s, App* app, Window* win,
                        const Selection* ranges, const Str* texts, int n);

// The actions state.rs binds, one per `impl` method there. The window turns a
// key chord into one of these with InputActionForKey and hands it over — which
// is what GPUI's action dispatch does for the focused element.
enum class InputAction : uint8_t {
    None,
    MoveLeft,
    MoveRight,
    MoveUp,
    MoveDown,
    MoveHome,
    MoveEnd,
    MoveToStart,
    MoveToEnd,
    MoveToPreviousWord,
    MoveToNextWord,
    MovePageUp,
    MovePageDown,
    // ctrl-up / ctrl-down off macOS: the view moves a line and the caret
    // stays where it is, the way Windows editors scroll. Not in Rust.
    ScrollLineUp,
    ScrollLineDown,
    SelectLeft,
    SelectRight,
    SelectUp,
    SelectDown,
    // shift-pageup / shift-pagedown: the same extension as SelectUp /
    // SelectDown, by a viewport of rows instead of one.
    SelectPageUp,
    SelectPageDown,
    SelectAll,
    SelectToStart,
    SelectToEnd,
    SelectToStartOfLine,
    SelectToEndOfLine,
    SelectToPreviousWordStart,
    SelectToNextWordEnd,
    // add_cursor_above / add_cursor_below: one more caret a row away from
    // each existing one, at the same column.
    AddCursorAbove,
    AddCursorBelow,
    Backspace,
    Delete,
    DeleteToBeginningOfLine,
    DeleteToEndOfLine,
    DeleteToPreviousWordStart,
    DeleteToNextWordEnd,
    Enter,
    Escape,
    // indent.rs IndentInline / OutdentInline, which is what tab and shift-tab
    // are bound to inside a field. A single-line input, or one whose layout
    // has nothing to indent, does not handle them — that is Rust's
    // cx.propagate(), and here it is `false` back out of InputPerform, which
    // leaves the keystroke to the window's focus ring.
    IndentInline,
    OutdentInline,
    // The block pair, ctrl-] / ctrl-[. They work on whole lines: a caret
    // sitting halfway along one still moves the line, where the inline pair
    // would have put the tab where the caret is.
    Indent,
    Outdent,
    Copy,
    Cut,
    // shift-delete off macOS: the Windows cut chord when there is a
    // selection, and still a forward delete when there is only a caret.
    CutOrDelete,
    Paste,
    Undo,
    Redo,
    // Shift+F10, and the menu key off macOS: the right-click menu, opened at
    // the caret. A field with no menu to show leaves the key to an enclosing
    // one.
    ShowContextMenu,
    // ctrl-f and ctrl-h, which open the find bar over the field — the second
    // with its replace row already out. Rust binds both in the input's key
    // context. An input that is not searchable leaves the shortcut to its
    // ancestors, so a custom search UI can take it.
    Search,
    Replace,
    // cmd-. / ctrl-.: the code action menu over whatever is selected.
    ToggleCodeActions,
    // ShowCompletions: ask for suggestions without typing. Editor only, and
    // bound by the host — there is no default chord, because ctrl-space
    // belongs to input methods.
    ShowCompletions,
    // ActivateToken: the token the selection is exactly, handed to
    // on_token_click as a keyboard click. Rust binds no key to it; an
    // application that wants one binds it in the `Input` context.
    ActivateToken,
    // The other signatures of an open signature help answer.
    SignatureHelpPrevious,
    SignatureHelpNext,
    // Editor-only caret hover, bound by the host.
    ShowHover,
    // Editor-only signature help at the caret, bound by the host.
    ShowSignatureHelp,
    // Editor-only rename of the symbol at the caret, bound by the host.
    Rename,
    // Editor-only commands on the selected lines, bound by the host.
    ToggleComments,
    MoveLineUp,
    MoveLineDown,
    CopyLineUp,
    CopyLineDown,
    DeleteLine,
    // Editor-only: the word at the caret, then its other places in the text.
    SelectNextOccurrence,
    SelectAllOccurrences
};

// `platform` is Command on macOS and the Windows key elsewhere;
// `KeySecondary(ctrl, platform)` is the shortcut modifier the copy, paste and
// undo chords are written with.
InputAction InputActionForKey(const InputState* s, int vk, bool shift,
                              bool ctrl, bool alt, bool platform = false);
// True when the input consumed it, so the window does not also treat Enter as
// a click on the focused element. Enter carries the shift and secondary
// modifiers that control newline insertion and submission.
bool InputPerform(InputState* s, App* app, Window* win, InputAction action,
                  bool shift, bool secondary = false);

// ─── completion ───────────────────────────────────────────────────────────

// The word being typed in front of the caret: where it starts, and what it
// is. A caret that is not after a word answers an empty query starting where
// it stands, which is what a trigger character like `.` completes on.
Str InputCompletionQuery(const InputState* s, int* startOut);
// Ask the provider and open the menu if it answered anything. Rust does this
// from the editor's own `on_input` when the typed character is a trigger.
// `force` asks even when the prefix is empty. `kind` is TriggerCharacter for
// that path and Invoked for ShowCompletions. A response that finds the
// document, the caret, the focus, or the editability changed is dropped.
void InputRequestCompletion(
    InputState* s, App* app, Window* win, bool force,
    CompletionTriggerKind kind = CompletionTriggerKind::TriggerCharacter);
// Escape, a click elsewhere, or an edit that leaves nothing to complete.
void InputDismissCompletion(InputState* s);
// Accept the selected item: the query range is replaced by its insert text.
void InputAcceptCompletion(InputState* s, App* app, Window* win);
// The four keys the menu takes while it is up, answering whether it took the
// chord — `CompletionMenu::handle_action`.
bool InputCompletionAction(InputState* s, App* app, Window* win,
                           InputAction action);
// show_completions: request suggestions at the caret and focus the editor,
// without editing text. Disabled, readonly, a composition, an edit the
// editor itself is inserting, an open completion menu, and a missing
// provider are left alone. An open menu keeps the item it had selected.
void InputShowCompletions(InputState* s, App* app, Window* win);

// ─── document colours ─────────────────────────────────────────────────────

// Ask the provider what colours the document names, if it has changed since
// it was last asked. The row builder does this; a caller that publishes its
// own set writes `documentColors` and leaves the provider null.
void InputUpdateDocumentColors(InputState* s);

// ─── code actions ─────────────────────────────────────────────────────────

// ─── the overlay seam (input/editor/lsp/overlay.rs) ──────────────────────
//
// Rust keeps only the *state* of the two menus in the editor and hands the
// drawing to whoever is hosting it: an application can present its own items,
// draw its own popover, and take the keys the menu would have taken. This
// tree draws both menus itself — `component::Highlighter` does, under the
// caret — and everything below is the same seam beside it, so a host that
// wants its own can have one.

// present_completion_items: the host pushing a list in, rather than the
// editor pulling one from a provider. The items are the caller's and outlive
// the menu, the way a provider's do.
void InputPresentCompletionItems(InputState* s, int triggerStart, Str query,
                                 const CompletionItem* items, int n);
// present_code_actions, the same for the other menu.
void InputPresentCodeActions(InputState* s, const CodeActionItem* items, int n);
// present_hover / present_diagnostic / clear_diagnostic_popover: the two
// popovers, put up by the host rather than found by the editor.
void InputPresentHover(InputState* s, Selection symbolRange, Str text);
// Request the provider's hover at the caret and focus the editor.
void InputShowHover(InputState* s, App* app, Window* win);
// Close hover and cancel its request independently of the definition underline.
bool InputDismissHover(InputState* s);
// show_signature_help: ask the provider about the call around the caret and
// open signature help there. Focuses the editor. While signature help is open
// this is a retrigger. Disabled editors, editors without a provider and IME
// preedit issue no request.
void InputShowSignatureHelp(InputState* s, App* app, Window* win);
// signature_help: the answer on screen, or null while signature help is
// closed.
const SignatureHelp* InputSignatureHelp(const InputState* s);
// dismiss_signature_help: close it and cancel its requests.
void InputDismissSignatureHelp(InputState* s);
// rename: ask the provider about the symbol at the caret and open a field
// there to type its new name. Focuses the editor.
//
// There is no default keybinding; applications can dispatch input::Rename in
// the `Input && mode == editor` context or call this from a command.
//
// Enter applies the provider's edits in one undo step, and an empty or
// unchanged name only closes the field, as Escape, moving the focus away and
// scrolling or folding the caret out of view do. Disabled and readonly editors,
// editors without a provider or whose overlays nobody draws, and IME preedit
// issue no request.
void InputRename(InputState* s, App* app, Window* win);
// rename_session: the rename in progress, for the application to draw, or
// null.
const RenameSession* InputRenameSession(const InputState* s);
// close_rename: give up the rename in progress. If its field had the focus,
// the editor gets it, or nothing does when the editor is disabled.
void InputCloseRename(InputState* s);
void InputPresentDiagnostic(InputState* s, int index);
void InputClearDiagnosticPopover(InputState* s);
// route_overlay_action: whichever menu is open takes the action. True when
// one did.
bool InputRouteOverlayAction(InputState* s, App* app, Window* win,
                             InputAction action);
// dismiss_completion_overlay / dismiss_code_action_overlay /
// dismiss_lsp_overlays.
void InputDismissLspOverlays(InputState* s);
// is_context_menu_open: either menu.
bool InputIsContextMenuOpen(const InputState* s);
// insert_completion: write one item in over `fallback`, which is what the
// menu's own accept does with the range the query occupied. A host that drew
// its own popover calls this with the item the reader picked.
void InputInsertCompletion(InputState* s, App* app, Window* win,
                           const CompletionItem* item, Selection fallback);

// The documentation of the item the selection is on, resolved through the
// provider the first time it is looked at. Empty when there is none, and
// what the item already carried when it came with some.
Str InputCompletionDocumentation(InputState* s);

// schedule_inline_completion: the typing stopped, so the provider may be
// asked once the debounce has run. Called by every edit, which is also what
// drops the suggestion that was showing.
void InputScheduleInlineCompletion(InputState* s);
// The frame's half of that clock: ask the provider if the debounce is up and
// nothing has moved. True when it wants another frame to keep waiting.
bool InputUpdateInlineCompletion(InputState* s, bool menuOpen);
// has_inline_completion / clear_inline_completion / accept_inline_completion.
bool InputHasInlineCompletion(const InputState* s);
void InputClearInlineCompletion(InputState* s);
bool InputAcceptInlineCompletion(InputState* s, App* app, Window* win);

// CodeActionProvider registration. The one-provider form is the field above;
// this is what a second and a third go through.
void InputAddCodeActionProvider(InputState* s, CodeActionFn fn, void* data,
                                CodeActionPerformFn perform = nullptr);

// Lsp::update: what the document changing under the LSP layer means — the
// caches that are derived from it are asked for again. Rust calls it from
// the edit path; the frame builder is where it is called here, since the
// answers are wanted for the frame being built.
void InputLspUpdate(InputState* s);
// Lsp::reset: everything the layer had cached or was showing, dropped.
void InputLspReset(InputState* s);

// Lsp::update's semantic half: ask the provider again when the document has
// changed under it. Nothing happens without a provider, which is every field
// that is not a code editor.
void InputUpdateSemanticTokens(InputState* s);

// handle_hover_definition: ask the definition provider about the offset the
// pointer is over, unless the last answer already covers it. What it finds is
// underlined in the editor and takes the hand cursor.
void InputHoverDefinition(InputState* s, int offset);
// The other half: the modifier came up, or the pointer left the field.
void InputClearHoverDefinition(InputState* s);
// handle_click_hover_definition: a secondary-click inside a symbol the hover
// found goes to its first location. True when it did, which is what keeps the
// same press from also moving the caret.
bool InputClickDefinition(InputState* s, App* app, Window* win, int offset,
                          bool secondary);
// The GoToDefinition action: asks the provider about the caret, hovered or
// not, and follows the first location.
void InputGoToDefinition(InputState* s, App* app, Window* win);
// `can_go_to_definition`: whether the field has a provider at all, which is
// what greys the menu row out.
bool InputCanGoToDefinition(const InputState* s);
// go_to_definition: the host first, then the browser for an external uri, and
// otherwise the selection moved to the target inside this document.
void InputFollowDefinition(InputState* s, App* app, Window* win,
                           const DefinitionLink& link);

// ToggleCodeActions: ask the provider about what is selected and open the
// menu on what it offers, replacing one already up. Nothing offered leaves the
// menu down.
void InputToggleCodeActions(InputState* s, App* app, Window* win);
void InputDismissCodeActions(InputState* s);
void InputHideContextMenu(InputState* s);
// Perform the selected action: its range is replaced by its text, as one
// undo step, and the menu goes away.
void InputPerformCodeAction(InputState* s, App* app, Window* win);
// The four keys the menu takes while it is up — `CodeActionMenu::
// handle_action`, which is the completion menu's, over the other list.
bool InputCodeActionAction(InputState* s, App* app, Window* win,
                           InputAction action);

// replace_text_in_range: the one path every edit goes through. A null range is
// the current selection. Returns false when the edit was rejected — readonly,
// or a mask or validator that said no.
bool InputReplaceTextInRange(InputState* s, App* app, Window* win,
                             const Selection* range, Str newText);
// last_input_edits. The text is a view of the field's snapshot buffer.
int InputLastEditCount(const InputState* s);
const InputEditSnapshot* InputLastEditAt(const InputState* s, int index);
Str InputLastEditText(const InputState* s, int index);
void InputSetAutoClose(InputState* s, bool enabled, App* app,
                       Window* win = nullptr);
void InputSetSmartIndent(InputState* s, bool enabled, App* app,
                         Window* win = nullptr);
// Set the multiline Tab preference and invalidate the window when it changes.
void InputSetIndentWithTab(InputState* s, bool enabled, App* app,
                           Window* win = nullptr);
// set_line_number. A code editor whose gutter is already as asked says
// nothing. Any other layout mode still notifies, and changes nothing.
void InputSetLineNumber(InputState* s, bool lineNumber, App* app,
                        Window* win = nullptr);
// EditorState::active_line_only_when_focused / its runtime setter: when on,
// the active line number, the active-line wash and the caret's fold control
// show only while the editor or a popup it owns (SetSelectionFocus) has
// focus. Notifies only when the value changes.
void InputSetActiveLineOnlyWhenFocused(InputState* s, bool enabled, App* app,
                                       Window* win = nullptr);
// Input methods count in UTF-16 on both platforms that have one to talk to;
// a field counts in bytes. These are the two directions across. An offset
// past the end clamps to it, which is what a platform handing over a stale
// range needs.
int Utf8OffsetToUtf16(Str s, int u8);
int Utf16OffsetToUtf8(Str s, int u16);
// marked_text_range(): what the input method is still deciding, if anything.
bool InputMarkedRange(const InputState* s, Selection* out);
// replace_and_mark_text_in_range(): the input method's provisional insert.
// A null `range` means "over the mark, or the selection if there is none",
// which is what makes each keystroke of a composition replace the last one.
// `sel` is where the caret should sit inside the new text, in bytes from its
// start; null puts it at the end. Empty text ends the composition.
void InputReplaceAndMarkText(InputState* s, App* app, Window* win,
                             const Selection* range, Str newText,
                             const Selection* sel);
// unmark_text(): the composition is over and what it left stands. Commits the
// undo transaction the composition opened, so the whole of it undoes at once.
void InputUnmarkText(InputState* s, App* app, Window* win);
// The typed character, once the platform has decoded it.
void InputTypeChar(InputState* s, App* app, Window* win, uint32_t ch);

// ─── the find bar, crates/base/src/input/editor/search.rs ─────────────────

// open_search: the bar opens over the field, with whatever is selected as
// its first query and the match nearest the top of the view as its first
// match. A field that is not searchable ignores it.
void InputOpenSearch(InputState* s, App* app, Window* win, bool replaceMode);
uint64_t InputSearchActivationRevision(const InputState* s);
// close_search: hide the built-in panel and the match highlights. The query
// is kept so the next open_search resumes it.
void InputCloseSearch(InputState* s, App* app, Window* win);
// is_replaceable(): the field allows it and is editable right now.
bool InputIsReplaceable(const InputState* s);
void InputSetSearchReplaceMode(InputState* s, App* app, Window* win, bool on);
// set_search_query: highlight matches. This is the entry point for a custom
// search UI: it needs neither searchable nor the built-in panel. A changed
// query or case mode starts at the current viewport. The same query and
// case again keep the current occurrence.
void InputSetSearchQuery(InputState* s, App* app, Window* win, Str query,
                         bool insensitive);
// set_search_whole_word: keep or drop matches that are not whole words.
// The same value again does nothing. A change starts at the viewport.
void InputSetSearchWholeWord(InputState* s, App* app, Window* win,
                             bool wholeWord);
// set_search_regex: treat the query as a regular expression, in the syntax of
// the regex crate (base/regex.h). Unless the pattern sets other flags, '^' and
// '$' match at every line and '.' stops at the end of one. A pattern that names
// a line break, as \n or \s does, can match across lines. Matches of no
// characters, as a* finds between other letters, are left out. Replacements
// stay literal: $1 inserts $1. While a pattern is not valid there are no
// matches, and SearchMatcherIsInvalid tells it from one that finds nothing.
// Off by default. Combines with the case mode and whole words, and stays in
// effect across query changes like them.
void InputSetSearchRegex(InputState* s, App* app, Window* win, bool regex);
// next_search_match / previous_search_match: the cursor moves, wrapping, and
// the view follows. False when nothing matched.
bool InputSearchNext(InputState* s, App* app, Window* win, Selection* out);
bool InputSearchPrev(InputState* s, App* app, Window* win, Selection* out);
// replace_current_search_match: the match under the cursor becomes the
// replacement, and the cursor is left on what is now under it.
bool InputSearchReplaceOne(InputState* s, App* app, Window* win, Str with);
// replace_all_search_matches: every match, back to front so the earlier
// offsets stay good. Answers how many there were.
int InputSearchReplaceAll(InputState* s, App* app, Window* win, Str with);
// update_search: the matcher takes the text as it is now. Every edit goes
// through this, so a find bar left open follows what is typed.
void InputUpdateSearch(InputState* s);

// on_focus / on_blur. Points win->input at this field, starts its caret, and
// emits the event; blurring commits the typing session, which is what makes a
// later undo stop at the right place.
void InputFocus(InputState* s, App* app, Window* win);
void InputCancelMouseGesture(InputState* s);
void InputBlur(InputState* s, App* app, Window* win);

// index_for_mouse_position: the offset a press at (x, y) lands on, against the
// run the element last painted.
int InputIndexForPosition(const InputState* s, PaintCtx* ctx, float x, float y,
                          bool* lineEndAffinity = nullptr,
                          int* columnsPastLineEnd = nullptr);
bool InputHitTest(const InputState* s, Window* win, Point position,
                  InputHit* out);
// The fold chevron a press at (x, y) landed on, or -1. The boxes are the ones
// the last frame's gutter left behind.
int InputFoldIconAt(const InputState* s, float x, float y);
// Open or close the fold that starts on `line`, and redraw.
void InputToggleFold(InputState* s, App* app, Window* win, int line);
// unfold_at: open every fold that hides `position`, and only those. A fold
// keeps its own first and last line visible, so a position on either opens
// nothing; nested folds all open, since opening only the outermost would
// leave the position hidden; sibling folds stay shut and the candidates stay,
// so the gutter can fold the ranges again. What a caller reveals a target
// with before moving the caret to it, since the caret stops at a fold
// boundary. Rust takes an lsp `Position`; the row and byte column are what
// this tree spells a document position as. Returns whether any fold opened.
bool InputUnfoldAt(InputState* s, App* app, Window* win, RopePoint position);
// apply_highlighter_fold_candidates: what the highlighter found, taken only
// when this field is a code editor with folding on.
void InputSetFoldCandidates(InputState* s, const FoldRange* ranges, int n);
const FoldRange* InputFoldCandidates(const InputState* s, int* count);
void InputSetFolding(InputState* s, App* app, Window* win, bool enabled);
// Fold known headers now and wait for candidates for the remaining lines.
// Call after loading the text. A new request replaces pending lines.
void InputSetInitialFoldedLines(InputState* s, App* app, Window* win,
                                const int* lines, int count);
bool InputSetFolded(InputState* s, App* app, Window* win, int startLine,
                    bool folded);
void InputFoldAll(InputState* s, App* app, Window* win);
void InputUnfoldAll(InputState* s, App* app, Window* win);
// Level 1 is an outermost candidate. Folding one level opens the others.
void InputFoldAtLevel(InputState* s, App* app, Window* win, int level);
// set_fold_placeholder_renderer. Null `render` clears it. Clicking the
// element the renderer returns unfolds that line.
void InputSetFoldPlaceholderRenderer(InputState* s,
                                     FoldPlaceholderRenderer renderer);
// set_fold_background. Null clears it. The colour fills each folded line
// across the editor, under the text, as VS Code's editor.foldBackground.
void InputSetFoldBackground(InputState* s, const Rgba* color);
// The fold-background quad the last frame painted, the first folded line
// when several are on screen. False when it painted none.
bool InputLastFoldBackground(const InputState* s, Bounds* out);
// The placeholder a press at (x, y) landed on, or -1.
int InputFoldPlaceholderAt(const InputState* s, float x, float y);
// The field a press at (x, y) landed in, or null.
InputState* InputAtPosition(PaintCtx* ctx, float x, float y);

// crates/base/src/slider.rs. SliderValue is Rust's enum — `Single(f32)` or
// `Range(f32, f32)` — flattened into the pair plus the flag that says which
// variant this is. `hi` is `end()`, the one a single-value slider uses.
struct SliderValue {
    float lo = 0;
    float hi = 0;
    bool range = false;

    float Start() const { return range ? lo : hi; }
    float End() const { return hi; }
};

inline SliderValue SliderSingle(float v) {
    return {0, v, false};
}
inline SliderValue SliderRange(float lo, float hi) {
    return {lo, hi, true};
}
// SliderValue::clamp.
SliderValue SliderValueClamp(SliderValue v, float min, float max);
// SliderValue::set_start / set_end: a range keeps its ends in order.
void SliderValueSetStart(SliderValue* v, float value);
void SliderValueSetEnd(SliderValue* v, float value);

// Legacy spelling. Use ValueMapping and SliderSetMapping for new code.
enum class SliderScale : uint8_t {
    Linear,
    Logarithmic
};

// SliderEvent. Change comes on every press and every move that shifts the
// value; Release comes once, when the button goes up after one of those.
enum class SliderEventKind : uint8_t {
    Change,
    Release
};

struct SliderEvent {
    SliderEventKind kind = SliderEventKind::Change;
    SliderValue value = {};
};

// SliderState: what a slider is between frames, the way InputState is what an
// input is. Rust keeps it in an `Entity<SliderState>` and the element closures
// capture that handle; an element here names its state with `El::BindSlider`
// and the window applies the same behavior, which is how InputState works.
// `onChange` is `cx.subscribe(&state, |ev: &SliderEvent| ...)`.
struct SliderState {
    float min = 0;
    float max = 100;
    float step = 1;
    SliderValue value = {};
    // percentage: Range<f32>. A single-value slider only uses `hi`, with `lo`
    // pinned at 0, which is what Rust's `0.0..percentage` says.
    float pctLo = 0;
    float pctHi = 0;
    // The box the value maps against, recorded when the slider is pressed.
    Bounds bounds = {};
    ValueMapping mapping = {};
    // Set by a press, cleared by the release, so a release with no press
    // behind it emits nothing.
    bool dragging = false;
    // Which end of a range the press took, for the moves that follow. Rust
    // carries it in the DragThumb payload, which a drag here has no room for.
    bool dragStart = false;
    Listener onChange = {};
};

// SliderState::new().min(..).max(..).step(..).mapping(..).default_value(..),
// which is a builder chain in Rust and one call here, so a view can write its
// slider as a field initializer.
SliderState SliderStateNew(float min, float max, SliderValue value,
                           float step = 1, ValueMapping mapping = {});
SliderState SliderStateNew(float min, float max, SliderValue value, float step,
                           SliderScale scale);

// `.min()` / `.max()`, which re-derive the thumb position. Rust panics when a
// logarithmic slider is given a min <= 0 or a max <= min; there are no
// exceptions here, so the limits are pushed to the nearest usable pair
// instead — a widget that draws itself wrong is better than one that exits.
void SliderSetLimits(SliderState* s, float min, float max);
// Change one limit, keeping the value and clamping its drawn position.
// Passing the owning context triggers a redraw without a slider event.
void SliderSetMin(SliderState* s, float min, Ctx* cx = nullptr);
void SliderSetMax(SliderState* s, float max, Ctx* cx = nullptr);
// Change the quantum used by the next drag or key, keeping the current value.
void SliderSetStep(SliderState* s, float step, Ctx* cx = nullptr);
// `.mapping()` uses the same logarithmic limits as SliderSetLimits.
void SliderSetMapping(SliderState* s, ValueMapping mapping);
// Legacy `.scale()`.
void SliderSetScale(SliderState* s, SliderScale scale);
// `.default_value()` / `set_value()`.
void SliderSetValue(SliderState* s, SliderValue v);
// set_bounds, the box a position maps against. The same box is left
// alone: Rust skips the entity update so a retained reader is not built
// again, and assigning it here would change nothing either.
inline void SliderSetBounds(SliderState* s, Bounds b) {
    if (s->bounds.x == b.x && s->bounds.y == b.y && s->bounds.w == b.w &&
        s->bounds.h == b.h) {
        return;
    }
    s->bounds = b;
}

// percentage_to_value / value_to_percentage.
float SliderPctToValue(const SliderState* s, float pct);
float SliderValueToPct(const SliderState* s, float value);
// update_thumb_pos: the percentages that follow from the value.
void SliderUpdateThumbPos(SliderState* s);

// snap_to_step: the nearest step counted from `min`, kept inside the range.
// A step that is not a positive finite number leaves the value continuous.
float SliderSnapToStep(float value, float min, float max, float step);

// update_value_by_position. `isStart` moves the low end of a range. Rust ends
// this with `cx.emit(SliderEvent::Change)`; the window here raises the event
// instead, so this returns whether the value actually moved.
bool SliderUpdateByPosition(SliderState* s, Axis axis, Point pos, bool isStart,
                            bool rtl = false);
// Which end of a range a press at `pos` takes, by the midpoint between the two
// thumbs — the `is_start` arm of SliderTrack's mouse-down handler.
bool SliderIsStartAt(const SliderState* s, Axis axis, Point pos,
                     bool rtl = false);
// handle_release: true when a Release event is due.
bool SliderHandleRelease(SliderState* s);
// accessibility_step and step_thumb. The window emits Change when the thumb
// moves. Continuous sliders report and move by a hundredth of their range.
float SliderAccessibilityStep(const SliderState* s);
bool SliderStepThumb(SliderState* s, bool isStart, float delta);
bool SliderSetThumbValue(SliderState* s, bool isStart, float target);
// Step a focused slider from the keyboard. dir is +1 or -1.
bool SliderStepBy(SliderState* s, int dir, bool isStart);
// Moves one end of the value to `want`, clamped the way a drag is: inside the
// range, and short of the other end of a range. Answers whether it moved.
bool SliderMoveTo(SliderState* s, float want, bool isStart);
// What a key does to a focused slider. Not in slider.rs, which leaves keys to
// the accessibility layer: the arrows step (SliderStepBy), Page Up / Page Down
// move a tenth of the range and Home / End go to its ends, as an HTML range
// input does. Answers whether `key` is one of those, moved or not.
bool SliderKeyMove(SliderState* s, int key, bool isStart,
                   Axis axis = Axis::Horizontal, bool rtl = false,
                   bool* moved = nullptr);

struct Overlay {
    int kind = 0; // 0 none, 1 dialog, 2 sheet
    char title[128] = {};
    char body[2048] = {};
};

struct MenuState {
    bool open = false;
    float x = 0, y = 0;
    char items[8][32] = {};
    int nItems = 0;
    int clickBase = 0;
};

struct WinSize {
    float dipW = 0;
    float dipH = 0;
    int pxW = 0;
    int pxH = 0;
};

float PxToDip(PaintCtx* ctx, int px);
int DipToPx(PaintCtx* ctx, float dip);

Size MeasureText(PaintCtx* ctx, Str s, float fontSize, float maxW,
                 bool wrap = false, int weight = 0, float lineH = 0);
// One run drawn from its baseline rather than from the top of its line box,
// which is the point an SVG <text> names. Its one caller is drawops.cpp, and
// it lives here rather than there because the run has to go through the
// frame's measurement cache: the cache is what holds the shaped run after the
// walk that drew it returns, and the scene replays a text primitive by the
// pointer it recorded.
void DrawTextBaseline(PaintCtx* ctx, Str s, float x, float baselineY,
                      float fontSize, Rgba color, int weight = 0);
void TextMeasBeginFrame(PaintCtx* ctx);
void TextMeasEndFrame(PaintCtx* ctx);
void TextMeasClear(PaintCtx* ctx);
// The inverse of TextIndexAt: where a UTF-8 offset sits in a run once it has
// been laid out and wrapped. `outY` is the top of the visual row the offset
// is on and `outH` that row's height. False when there was nothing to
// measure against.
//
// `font` (the weight word: kFontMono and the family's bits) and
// `lineHeight` have to be the ones the run was painted with: Consolas
// advances differently from the proportional face, and one mono family from
// another, so measuring a code editor's row without them answers for a line
// of text that was never drawn.
// The font word MeasureText uses for this element: weight, mono, italic.
uint16_t ElTextWeight(const El* e);
// The packed weight bits (kFontWeight*) for a FontWeight; `unknown` for a
// value that is not one of the nine (0, unset, among them).
uint8_t FontWeightBits(FontWeight weight, uint8_t unknown);
// The same for a style's FontWeight, or for its bold / semibold / medium
// flags when no weight is set; `unset` when neither.
uint16_t StyleFontWeightBits(const Style& s, uint16_t unset);

// Width of a shaped hard line, including trailing spaces.
bool TextMeasureAdvance(PaintCtx* ctx, Str text, float fontSize, uint16_t font,
                        float* out, TextFontRanges fonts = {});
bool TextPointAt(PaintCtx* ctx, Str s, float fontSize, float maxW, bool wrap,
                 int off, float* outX, float* outY, float* outH,
                 uint16_t font = 0, float lineHeight = 0,
                 bool lineEndAffinity = true);
bool TextLayoutPointAt(TextLayout* layout, Str text, bool wrap, int offset,
                       float* x, float* y, float* height, bool lineEndAffinity);
int TextIndexAt(PaintCtx* ctx, Str s, float fontSize, float maxW, bool wrap,
                float relX, float relY, uint16_t font = 0, float lineHeight = 0,
                TextAlign align = TextAlign::Left);
// `weight` and `lineH` have to be the ones the run was laid out with, or the
// rects come back measured against a different font: the mono family is a
// weight sentinel here, so a code row measured with 0 drifts further from the
// glyphs the further along the line it is.
void PaintTextRange(PaintCtx* ctx, Str s, float fontSize, float maxW, bool wrap,
                    uint16_t weight, float lineH, float x, float y, int u8a,
                    int u8b, Rgba color, TextAlign align = TextAlign::Left);
// inline.rs GlyphBox: where one character of laid-out text paints -- its
// row, its horizontal extent from the text's origin with alignment applied,
// and the top and height of that row -- and [lo, hi), the text it draws. A
// combining mark with no glyph of its own is drawn by the one before it. A
// line break is not: it stays out of every glyph's range, and an empty row
// still takes a row index. Rust reads glyphs off the shaped lines; the
// backends here answer per character, which is the same boxes but for a
// ligature.
struct TextGlyphBox {
    int lo = 0;
    int hi = 0;
    int row = 0;
    float left = 0;
    float right = 0;
    float top = 0;
    float h = 0;
};
// glyph_boxes: every character's box, in text order, appended to `out`.
int TextGlyphBoxes(TextLayout* layout, Str text, Vec<TextGlyphBox>* out);
// aligned_row_left: where a row `width` wide starts in `alignWidth`.
float TextAlignedRowLeft(TextAlign align, float alignWidth, float width);
// range_boxes: the boxes behind [lo, hi) -- every glyph drawing some of it,
// joined where they touch on a row -- by row, left to right.
int TextRangeBoxes(const TextGlyphBox* glyphs, int n, int lo, int hi,
                   Vec<TextGlyphBox>* out);
// A range highlight, and a TextView selection, painted the way inline.rs
// paints them: the range's glyph boxes, each the height of its row.
// PaintTextRange is the editor selection's painter: a range that continues
// past a line covers the rest of that line.
// inline_flow.rs image_size for a picture with neither dimension, then the
// narrowing layout_measured_flow applies when that picture is wider than
// the wrap. A zero intrinsic size is the not-yet-loaded square. `wrapW` of
// 0 does not narrow.
Size InlineImageExtent(Size intrinsic, float lineH, float wrapW);
void PaintTextRangeBoxes(PaintCtx* ctx, Str s, float fontSize, float maxW,
                         bool wrap, uint16_t weight, float lineH, float x,
                         float y, int lo, int hi, Rgba color,
                         TextAlign align = TextAlign::Left);
void PaintTextUnderline(PaintCtx* ctx, Str s, float fontSize, float maxW,
                        bool wrap, uint16_t weight, float lineH, float x,
                        float y, int u8a, int u8b, Rgba color,
                        bool wavy = false, TextAlign align = TextAlign::Left,
                        float thickness = 1.f, TextFontRanges fonts = {});
// The taffy tree a window lays out in, kept between frames so taffy's own
// per-node caches are. It is reconciled against the element tree rather than
// rebuilt: an element whose style and content are the ones its node already
// has is not laid out again, and a subtree of them is not walked at all.
// See the block above `LayoutNode` in gpui.cpp, and `__layout_reuse=off`
// to take it back out. `GPUI_LAYOUT_REUSE=off` is the same switch if argv
// did not set it.
struct LayoutCache;

// Consumed by GpuiTakeRuntimeArgs: `__layout_reuse=off|on` (also 0|1).
// Invalid values are still consumed and leave the current/default choice.
bool LayoutReuseTakeArg(Str arg);
// Whether the taffy tree is kept between frames. Default on.
bool LayoutReuseOn();

LayoutCache* LayoutCacheNew();
void LayoutCacheFree(LayoutCache* lc);

// What the last frame's reconcile did, for GPUI_FRAME_BENCH.
struct LayoutCacheStats {
    // Nodes the element tree asked for.
    int nodes = 0;
    // Of those, the ones that had to be made — a page that has just changed
    // makes them all, a page that has not makes none.
    int made = 0;
    int dropped = 0;
    // Nodes told about a new style, and measured leaves told their content
    // moved. Each of those is a node taffy has to lay out again, and its
    // ancestors with it.
    int restyled = 0;
    int remeasured = 0;
    // Measured leaves whose content moved but which answered every question
    // taffy had asked them the way they did before, so stayed clean: a
    // price ticking in a fixed-width cell.
    int remeasureHeld = 0;
    // Times InsertNode actually `new`'d a NodeData this pass. Recycled
    // slots do not count. `__layout_reuse=off` still rebuilds, but this
    // stays 0 after the tree has reached its peak size.
    int allocs = 0;
};

LayoutCacheStats LayoutCacheLastStats(const LayoutCache* lc);
// Live taffy nodes in the cache, including ones the last reconcile no longer
// has an element for. A virtualized list that leaks on scroll grows this.
int LayoutCacheNodeCount(const LayoutCache* lc);
// Taffy node slots that have ever been allocated, including dead ones on
// the free list. A virtualized list that InsertNode's on every scroll
// grows this even when the live count does not.
int LayoutCacheSlotCount(const LayoutCache* lc);
// The scratch cache MeasureEl and a cache-less LayoutEl share, given back at
// AppFree.
void LayoutScratchFree();

// `lc` is the window's cache, and the reason layout is cheap on a frame that
// changed little. A caller without one — a test, a measurement — passes none
// and gets a scratch cache that is reset per call, which is what every caller
// got before there was a cache at all.
void LayoutEl(PaintCtx* ctx, El* e, float x, float y, float availW,
              float availH, float inheritFont, Rgba inheritFg,
              LayoutCache* lc = nullptr);
// Update an arranged scroller's offset and its in-flow children's positions.
void LayoutSetScrollY(PaintCtx* ctx, El* e, float offset);
// Move a laid-out box and its in-flow subtree before hit testing and paint.
void LayoutMoveEl(El* e, float x, float y);

// The scroll range of e comes from its widget, not from taffy's overflow
// rect: virtual rows, a text document, a mask over someone else's scroller.
void LayoutMarkOwnScrollExtent(PaintCtx* ctx, const El* e);
bool LayoutOwnsScrollExtent(PaintCtx* ctx, const El* e);
Bounds BoundsIntersect(Bounds a, Bounds b);
// AnyElement::layout_as_root(size(MinContent, MinContent)): what one element
// wants to be, laid out on its own and away from the tree it will go into.
// A virtualized list measures a row this way and then places every row at
// that size, since it cannot ask the layout what the rows it did not build
// would have come out as.
//
// It runs the same pass `LayoutEl` does and leaves the boxes on the element,
// so the caller may either read the returned size or go on to use `e`. It has
// a layout cache of its own, reset per call, so a measure in the middle of a
// frame does not disturb the window's.
Size MeasureEl(PaintCtx* ctx, El* e, float inheritFont = 0,
               Rgba inheritFg = {});
// Measure a row at the width its virtual-list viewport will give it.
Size MeasureElAtWidth(PaintCtx* ctx, El* e, float width);
// Whether a MeasureEl or a cache-less LayoutEl is running. An element that
// rebuilds its children at prepaint and lays them out again does it in that
// same scratch cache, so it leaves them alone inside one.
bool LayoutInScratchPass();
// The layout cache a virtual list's row `index` is laid out in, kept from one
// frame to the next the way the window's own is, so a row still on screen is
// reconciled against the nodes it had rather than laid out from nothing.
// gpui-fast keys a list row's layout nodes by its index for the same reason.
// `list` names the list; two lists that happened to share a key would only
// cost each other the reuse, since reconciling is correct against any tree.
// Null (the scratch cache) with no window or inside a scratch pass. A cache
// unclaimed for kRowLayoutKeepFrames frames is freed; so are all of them
// with the window.
LayoutCache* LayoutRowCache(PaintCtx* ctx, uint64_t list, int index);
void LayoutRowCachesFree(Window* win);
void PaintEl(PaintCtx* ctx, El* e);
// Where the bytes [lo, hi) of a laid-out text run landed in window
// coordinates. A bidirectional visual line can have several rectangles.
Bounds ElTextContentBounds(const El* e);
TextLayout* ElTextLayout(PaintCtx* ctx, const El* e);
Bounds ElTextRangeBounds(PaintCtx* ctx, const El* e, int lo, int hi);
// Shows `text` in a laid-out run that does not wrap, each line of it on its own
// ending in an ellipsis when it is wider than `width`. A line that would be
// nothing else stays whole. The run takes the width of its widest line; the
// caller places it.
void ElShortenLines(PaintCtx* ctx, El* e, Str text, float width);
Point ElTextCaretPoint(PaintCtx* ctx, const El* e, int offset,
                       bool lineEndAffinity);
int ElTextRangeRects(PaintCtx* ctx, const El* e, int lo, int hi, Bounds* out,
                     int cap);
// In-place conversion of line-ordered text rectangles into code boxes.
// Zero leaves a single-line span's own box in use.
int InlineCodeLineBoxes(Bounds* rects, int count, Bounds box, Bounds content);
// A link inside a shaped text run uses its painted glyph ranges for input.
void PaintInlineLinkHit(PaintCtx* ctx, const El* link, Bounds bounds,
                        uint32_t path);
// The advance of a space in the run's font: the cell a selected newline gets.
float ElTextSpaceWidth(PaintCtx* ctx, const El* e);
int HitTest(PaintCtx* ctx, float x, float y);
const HitRect* HitTestRect(PaintCtx* ctx, float x, float y);
// The scroll box of an id as the frame before this one painted it — the
// `bounds()` a Rust `ScrollHandle` remembers from its last layout. Null for an
// id nothing painted, and for 0, which several boxes share.
const ScrollRect* WindowLastScrollRect(const Window* win, int id);
// The topmost element under the pointer that takes a drag of this kind, of
// those that asked for one at all. A drop target that does not want what is
// being dragged is not in the way of one that does.
const HitRect* HitTestDrop(PaintCtx* ctx, float x, float y, Str kind);
int TextHitOffsetAt(PaintCtx* ctx, float x, float y, bool nearest);
// The same, confined to one selection scope (-1 for any), and reporting the
// scope the point landed in. `minLayer` skips runs painted on a stacking
// layer below it, so a popup does not inherit the I-beam of the page.
// The pointer is over a selectable run. A paragraph without a flow uses the
// glyphs; an inline-flow fragment uses its share of the line, padding included.
bool TextPointerOverText(PaintCtx* ctx, float x, float y, int minLayer);
int TextHitOffsetIn(PaintCtx* ctx, float x, float y, bool nearest, int scope,
                    int* outScope, int minLayer = 0,
                    const Bounds* cell = nullptr, int containment = -1,
                    int* outContainment = nullptr);
// The offset nearest to `at` in the runs that start within a range.
int TextHitOffsetWithin(PaintCtx* ctx, Point at, SelRange within);
int TextHitLocal(PaintCtx* ctx, const TextHit* hit, Point relative);
Bounds TextHitCaretBounds(PaintCtx* ctx, const TextHit& hit, int offset,
                          bool trailing);
Point TextHitCaretPoint(PaintCtx* ctx, const TextHit& hit, int offset,
                        bool trailing);
// The table cell painted around `x, y`, if the point is inside one.
bool TextTableCellAt(const PaintCtx* ctx, float x, float y, Bounds* out);
// What the selection between `a` and `b` takes of the `size` bytes at
// `docOff`, by PaintCtx::selRanges when there are any.
bool TextHitSelected(const PaintCtx* ctx, int a, int b, int docOff, int size,
                     int* lo, int* hi);
int CopyTextHits(PaintCtx* ctx, int selA, int selB, char* out, int cap);
// node.rs custom_block_is_selected: a drag selects the whole block when it
// starts or ends inside the box, or the box sits inside the drag. A click
// (the two points equal) does not.
bool CustomBlockIsSelected(Bounds bounds, Point start, Point end);
// `fmt` is what each run contributes: its rendered text, or — where the run
// carries a SelSource — the Markdown it was rendered from.
int CopyTextHitsIn(PaintCtx* ctx, int selA, int selB, int scope, char* out,
                   int cap, SelectionFormat fmt = SelectionFormat::Plain,
                   const Bounds* cell = nullptr, int containment = -1);
int CopyTextHitsIn(PaintCtx* ctx, int selA, int selB, int scope,
                   StrBuilder* out, SelectionFormat fmt, const Bounds* cell,
                   int containment = -1);
bool TextHitsUseSourceAcrossStyles(const PaintCtx* ctx, int a, int b, int scope,
                                   EntityId owner, int containment = -1);
int CopyTextHitsInEntity(PaintCtx* ctx, int selA, int selB, int scope,
                         EntityId owner, char* out, int cap,
                         SelectionFormat fmt = SelectionFormat::Plain,
                         const Bounds* cell = nullptr, int containment = -1,
                         StrBuilder* builder = nullptr);
// points_for_multi_click: the document range a press of `clickCount` selects
// under (x, y) — 2 takes the word, 3 or more the whole run — in the same
// offsets TextHitOffsetAt and CopyTextHits speak. False for a single click,
// or when no selectable text is there.
bool TextMultiClickRange(PaintCtx* ctx, float x, float y, int clickCount,
                         int* outA, int* outB);
bool TextMultiClickRangeIn(PaintCtx* ctx, float x, float y, int clickCount,
                           int scope, int* outA, int* outB, int* outScope,
                           Point* paragraphEnds = nullptr,
                           int containment = -1);
int HashClickId(Str s);
// FNV-1a, the hash element ids, action names and content keys are taken with.
// Each continues from h over n bytes at p; a fresh hash starts from the offset
// basis.
const uint32_t kFnv1aBasis32 = 2166136261u;
const uint64_t kFnv1aBasis64 = 14695981039346656037ull;
uint32_t Fnv1a32(uint32_t h, const void* p, size_t n);
uint64_t Fnv1a64(uint64_t h, const void* p, size_t n);

// Which of the three fills a box paints. GPUI resolves this by refining the
// hovered style and then the active one over the base, so the pressed fill
// wins where a box has both and is being held. Split out from the paint pass
// because it is the whole of what `Style::activeBg` means and the pointer
// cannot be driven from a test.
//
// Both states need a click id of their own: without one the box would match a
// `hoverId` / `activeId` of 0, which is what "nothing is hovered" and
// "nothing is held" are spelled as.
enum class BoxFill : uint8_t {
    Base,
    Hover,
    Active
};
BoxFill BoxFillFor(bool hasActiveBg, bool hasHoverBg, int clickId, int activeId,
                   int hoverId);

// Whether a release makes a click. GPUI holds the press as
// `pending_mouse_down` and fires on_click from the mouse-up handler, where it
// asks three things: that a press is waiting at all, that the button coming
// up is the one that went down, and that the element under the pointer is the
// one the press landed on. A press that slid off somewhere else is no click,
// and a drag takes the release the click would have had.
//
// `pending` is Rust's Option being Some: a press the scrollbar, the inspector
// or a non-focusing button took is nobody's pending click. `upId` and
// `pressedId` are 0 for the page itself, which is a click too — that is the
// outside press an overlay dismisses on.
bool ClickFromRelease(bool pending, int pressedId, MouseButton pressedButton,
                      bool dragged, int upId, MouseButton upButton);

// The same for the keyboard: whether the release of Enter or Space makes a
// click. GPUI arms on the key down — `pending_keyboard_down` is the focus
// generation the keystroke went down at — and makes the click from the key
// up, if that stamp still matches. A generation rather than the focused
// element itself, because focus that left and came back is not the same
// press; any other key in between clears the stamp, and a modifier held on
// either half means the keystroke was a shortcut, not an activation.
bool ClickFromKeyRelease(bool pending, int pendingGen, int focusGen, int key,
                         bool modified);

// The window chrome's own click ids (WM_NCHITTEST). Negative, so they cannot
// collide with a hashed one: HashClickId is non-negative by construction.
// They were 100/101/102/200 once, and collided with the showcase overview
// grid — which is what a flat id space costs when two people pick numbers.
enum : int8_t {
    ClickWinMin = -1,
    ClickWinMax = -2,
    ClickWinClose = -3,
    ClickWinCaption = -4,
};

struct App;
struct Window;

// gpui::Tiling: the client-frame sides a window manager has placed flush
// against another surface. UI's WindowBorder consumes it, while the platform
// owns the state because decorations are a property of the native window.
struct Tiling {
    bool top = false;
    bool bottom = false;
    bool left = false;
    bool right = false;

    bool IsTiled() const { return top || bottom || left || right; }
    bool AllTiled() const { return top && bottom && left && right; }
};

// client_frame_insets: how far the visible frame sits inside the window, per
// side.
Edges WindowBorderInsets(float shadowSize, Tiling tiling);

// ResizeEdge, numbered as _NET_WM_MOVERESIZE numbers its directions —
// clockwise from the top-left corner — because that is what the X11 window
// sends when one of them is grabbed. None is -1.
enum class WindowEdge : int8_t {
    None = -1,
    TopLeft = 0,
    Top = 1,
    TopRight = 2,
    Right = 3,
    BottomRight = 4,
    Bottom = 5,
    BottomLeft = 6,
    Left = 7
};

// resize_edge: which edge a press at (x, y) grabs, or None. Each edge only
// counts along its own segment of the inner frame — it does not run on down
// the shadow padding past the corner — and a tiled side is never grabbed.
WindowEdge WindowResizeEdge(float x, float y, float w, float h, Edges insets,
                            Tiling tiling, float hitSize);

// window_border.rs returns before it starts a resize, and omits the hit
// zones, when the window is not resizable or every side is tiled. The edge
// grab here is the platform hit-test, which asks this before it looks.
inline bool WindowBorderOffersResize(bool clientDecorated, bool resizable,
                                     Tiling tiling) {
    return clientDecorated && resizable && !tiling.AllTiled();
}

// gpui::WindowKind, without AnchoredPopup and LayerShell.
enum class WindowKind : uint8_t {
    Normal,
    // Above every other window, never in the taskbar.
    PopUp,
    // Above its parent window.
    Floating,
    // Above its parent window, which takes no input while it is shown.
    Dialog,
};

// A rectangle in screen coordinates, in the unit the platform places windows
// in: device pixels on Windows, points on macOS, DIPs on X11 (device pixels
// at SetX11Options' default scale of 1). The origin is the
// top left of the primary display and y grows down. Rust's window bounds are
// logical pixels; see port-status.md.
struct ScreenBounds {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    bool IsEmpty() const { return w <= 0 || h <= 0; }
    bool operator==(const ScreenBounds& o) const {
        return x == o.x && y == o.y && w == o.w && h == o.h;
    }
    bool operator!=(const ScreenBounds& o) const { return !(*this == o); }
};

// `r` moved into `area`, the way Windows keeps a window on a monitor: with
// `fully` it is moved until it is entirely inside (as far as it fits), else
// only until some of it is. An empty `area` leaves it where it is.
ScreenBounds ScreenBoundsShiftInto(ScreenBounds r, ScreenBounds area,
                                   bool fully);
// A rectangle of `size`'s w and h, centered on `over`.
ScreenBounds ScreenBoundsCentered(ScreenBounds size, ScreenBounds over);

// What WindowOnBoundsChanged reports.
enum class WindowBoundsEvent : uint8_t {
    // Moved or sized, by the user or by the program.
    Changed,
    // The user let go of a move or a resize (WM_EXITSIZEMOVE).
    MoveResizeEnded,
    // Minimized or brought back; AppIsMinimized says which (macOS). Timers
    // of a minimized window run late, so an app that pauses work while
    // minimized learns it here rather than by polling.
    MinimizedChanged,
};
using WindowBoundsFn = void (*)(void* data, Window* win, WindowBoundsEvent ev);
using WindowActivationFn = void (*)(void* data, Window* win, bool active);

// How the native frame (caption, border) is drawn.
enum class FrameAppearance : uint8_t {
    System,
    Light,
    Dark,
};

struct WinOpts {
    bool borderless = false;
    // The view draws the title bar. Cocoa keeps its traffic-light controls
    // above a transparent full-size content view; Windows drops the caption
    // but keeps the rest of the frame, and X11 drops the frame outright. On
    // all three the view supplies the title-bar background, its drag region
    // and — off macOS — the minimize / maximize / close controls, which is
    // what component::TitleBar builds.
    bool clientTitleBar = false;
    // GPUI's WindowOptions::is_resizable. A window that is not resizable does
    // not grow a thick frame, and a client-decorated one does not start a
    // resize from its edge band. The default matches GPUI: resizable.
    bool resizable = true;
    // GPUI's WindowBackgroundAppearance::Transparent: the window is cleared
    // to nothing each frame and keeps the alpha of what is drawn, so a root
    // with a translucent background, or none, lets what is behind the window
    // show while text and controls stay solid. It is a property of the window
    // from its first frame on: Windows keeps showing the last frame an
    // ordinary swap chain presented, so a window cannot turn transparent
    // later. Windows with the Direct2D renderer only — the target is a
    // composition swap chain with premultiplied alpha, and text is drawn
    // grayscale, since ClearType needs an opaque surface. Ignored elsewhere;
    // WindowIsTransparent says which it was.
    bool transparent = false;
    bool anim = false;
    int timerMs = 500;
    // GPUI's WindowOptions::kind. Floating and Dialog stay above `parent`;
    // a Dialog also keeps it from taking input while the dialog is shown.
    WindowKind kind = WindowKind::Normal;
    // The window a Floating or Dialog one belongs to: it stays above it,
    // goes with it when it is minimized and has no taskbar entry of its own.
    // Rust takes the active window for a Dialog; here the caller names it.
    Window* parent = nullptr;
    // No native frame at all: no caption, border or resize band (WS_POPUP,
    // NSWindowStyleMaskBorderless, no X11 decorations). Unlike `borderless`,
    // which keeps the frame and draws the caption in the view.
    bool frameless = false;
    // A tool window's frame: the small caption and no taskbar button on
    // Windows (WS_EX_TOOLWINDOW), NSWindowStyleMaskUtilityWindow on macOS,
    // _NET_WM_WINDOW_TYPE_UTILITY on X11.
    bool utility = false;
    // WindowOptions::is_minimizable, and its maximize twin. A captioned
    // window without either has only the close box.
    bool minimizable = true;
    bool maximizable = true;
    // WindowOptions::focus and ::show: whether the window is activated as
    // it is shown, and whether it is shown at all. One opened hidden is
    // shown with WindowSetVisible.
    bool focus = true;
    bool show = true;
    // False: the window never becomes the active one; showing or clicking it
    // leaves the active window active (WS_EX_NOACTIVATE). True lets a
    // frameless window on macOS take keys at all.
    bool activatable = true;
    // WindowOptions::window_bounds, as the outer frame in screen units.
    // Empty: centered in the primary display's work area at dipW x dipH.
    ScreenBounds bounds = {};
    // WindowOptions::window_min_size, and a maximum Rust does not have: the
    // content size in DIPs the user can size the window to. A 0 side is
    // unbounded.
    Size minSize = {};
    Size maxSize = {};
    // Desktop launcher ID and PNG window icon, consumed during window open.
    // X11 uses them for WM_CLASS and _NET_WM_ICON.
    Str appId;
    Str iconPng;
};

// gpui::FrameTiming. One drawn frame, as measured by the window itself, so the
// FPS HUD reports what the runtime actually spent rather than an approximation
// taken from the outside. GPUI gates recording behind
// `set_frame_trace_enabled`; here it is two QPC reads per frame and always on.
struct FrameTiming {
    // When drawing began, on TimeNow()'s clock. The FPS sampler uses this to
    // match a frame to the invalidation that requested it.
    double drawAt = 0;
    float drawSecs = 0;
    // How many invalidations were coalesced into this frame: the AppInvalidate
    // calls since the previous frame was recorded, which is what GPUI's
    // `invalidations` counts. An animation frame is one of them, the way
    // `request_animation_frame` is a `refresh()` there.
    uint64_t invalidations = 0;
    // When the frame reached the screen, on TimeNow()'s clock, or negative for
    // a frame that was drawn but not presented — the scene found it identical
    // to the last one. GPUI stamps `present_end` from inside its renderer;
    // this tree has no seam under the swap chain, so the stamp is taken as
    // PaintTargetEnd returns, which is after paint_win.cpp's Present, the X11
    // flush, the CGContext flush, or the canvas draw of the
    // requestAnimationFrame callback on wasm.
    double presentAt = -1;
    // The three phases of this draw, the same split GPUI_FRAME_BENCH prints.
    // Build is EntityRender, layout is LayoutEl, paint is PaintEl plus
    // PaintTargetEnd. Zero on a frame that has not been drawn yet.
    float buildSecs = 0;
    float layoutSecs = 0;
    float paintSecs = 0;
};

enum : uint16_t {
    kFrameTraceCap = 256
};

// Process-wide state: the Direct2D / DirectWrite factories, the shared font
// cache, the entity store and the open windows. GPUI's `App`.
// One live cx.subscribe. GPUI keys its subscriber lists by the emitter and
// hands back a Subscription that unsubscribes when it drops; a handle here is
// an id, and a subscription whose emitter or subscriber has gone stale is
// swept the next time the emitter emits.
struct EntitySub {
    int id = 0;
    EntityId emitter = {};
    const void* eventType = nullptr;
    Listener handler = {};
};

// App::global<T>: application-owned services and configuration shared by
// views. Rust keys these slots by TypeId; an inline template key gives C++ the
// same stable identity without RTTI. Values have explicit ownership and are
// released by AppFree, so two Apps never share mutable component state.
using AppGlobalFreeFn = void (*)(void* value);

struct AppGlobalSlot {
    const void* key = nullptr;
    void* value = nullptr;
    AppGlobalFreeFn freeValue = nullptr;
};

void* AppGlobalGetRaw(const App* app, const void* key);
void AppGlobalSetRaw(App* app, const void* key, void* value,
                     AppGlobalFreeFn freeValue);
bool AppGlobalRemoveRaw(App* app, const void* key);
void AppGlobalClear(App* app);

template <typename T>
const void* AppGlobalKey() {
    static const uint8_t key = 0;
    return &key;
}

template <typename T>
T* AppGlobalGet(const App* app) {
    return (T*)AppGlobalGetRaw(app, AppGlobalKey<T>());
}

template <typename T>
void AppGlobalDelete(void* value) {
    delete (T*)value;
}

template <typename T>
T* AppGlobalEnsure(App* app) {
    T* value = AppGlobalGet<T>(app);
    if (value || !app) {
        return value;
    }
    value = new T();
    AppGlobalSetRaw(app, AppGlobalKey<T>(), value, &AppGlobalDelete<T>);
    return value;
}

template <typename T>
bool AppGlobalRemove(App* app) {
    return AppGlobalRemoveRaw(app, AppGlobalKey<T>());
}

// GPUI's WindowAppearance: whether the system asks apps for light or dark.
// The vibrant variants are not ported.
enum class WindowAppearance : uint8_t {
    Light,
    Dark
};

struct App {
    PaintApp* paint = nullptr;
    Vec<Window*> windows;
    // An embedding host may request a theme mode while the app is running.
    // The app layer carries the callback; a platform never names src/ui.
    void (*hostThemeHandler)(App*, bool dark) = nullptr;
    void (*onOpenUrls)(App*, const Str* urls, int n) = nullptr;
    // AppOnWindowAppearanceChanged, and the appearance it was last told of
    void (*onWindowAppearance)(App*, WindowAppearance) = nullptr;
    WindowAppearance lastWindowAppearance = WindowAppearance::Light;
    bool driverAppearanceOverridden = false;
    WindowAppearance driverAppearance = WindowAppearance::Light;
    // AppOnWindowClosed.
    void (*onWindowClosed)(void* data, Window* win) = nullptr;
    void* onWindowClosedData = nullptr;
    // cx.observe_keystrokes. One observer: the app menu bar.
    void (*onKeystroke)(Window* win, KeystrokeEvent* ev) = nullptr;
    // cx.intercept_keystrokes: listeners run before the keymap. One that
    // clears `propagate` keeps the keystroke from bindings and observers.
    Vec<Listener> keystrokeInterceptors;
    // Entity store; see Entity.h. Slots are recycled, so a handle carries a
    // generation and goes stale instead of dangling.
    Vec<EntitySlot> entities;
    Vec<int32_t> freeSlots;
    // cx.subscribe: every live subscription, in the order they were made.
    Vec<EntitySub> subs;
    // cx.observe: the same for the untyped channel, where `emitter` is the
    // entity being watched.
    Vec<EntitySub> observers;
    // Theme, registries and behavior defaults owned by this application.
    Vec<AppGlobalSlot> globals;
    int nextSubId = 1;
    int exitCode = 0;
    // App asset table for img resources and encoded Image values. Unbounded,
    // like GPUI's loading_assets HashMap; an entity ImageCache on the window
    // stack intercepts Resource lookups.
    ImageStore* images = nullptr;
    // cx.set_prompt_builder(fallback_prompt_renderer) is in force.
    bool fallbackPrompts = false;
    // AppNew and AppNewHeadless manage the executor through AppFree.
    bool ownsExecutor = false;

    App() = default;
};

// One platform window: its render target, frame arena, hover / focus state
// and the view it renders. GPUI's `Window`.
// The OS window: an HWND wrapper on Windows, an X11 Window on Linux.
struct PlatWindow;
// One pending window.prompt (gpui/platform.h).
struct PromptRequest;
// The WindowStartDragOut in flight (gpui/platform.h).
struct DragOutRequest;

// crates/base/src/text_selection.rs WindowSelectionState, one per window.
struct WindowSelection;

// The element that took a contact's Started, by its listener: the tree is
// rebuilt every frame, the listener's entity is not.
struct TouchCapture {
    uint32_t pointerId = 0;
    Listener listener = {};
};

// Contacts tracked at once; Windows reports up to 10 fingers.
static constexpr int kTouchCaptureMax = 10;

// One live cx.on_blur: `handler` runs when `focusId` held the focus and the
// focus moves off it.
struct WindowBlurSub {
    int id = 0;
    int focusId = 0;
    Listener handler = {};
};

struct ScrollFade;

struct Window {
    App* app = nullptr;
    PlatWindow* plat = nullptr;
    Str driverTitle = {};
    int driverId = 0;
    bool driverObserved = false;
    bool driverInputDenied = false;
    PaintCtx paint = {};
    // paint.inputs has listed a field, so this window is in the list a freed
    // field searches.
    bool listsInputs = false;
    Arena* frameArena = nullptr;
    // The taffy tree this window lays out in, kept between frames. Made on
    // the first frame and freed with the window.
    LayoutCache* layout = nullptr;
    // Virtual-list rows' layout caches (LayoutRowCache), one per list and
    // row index, with the frame each was last claimed in.
    struct RowLayout {
        uint64_t list = 0;
        int32_t index = 0;
        uint64_t lastFrame = 0;
        LayoutCache* cache = nullptr;
    };
    Vec<RowLayout> rowLayouts;
    uint64_t rowLayoutSweptAt = 0;
    // The selection over this window's selectable runs. Made on the first
    // press that lands on text and dropped with the window.
    WindowSelection* sel = nullptr;
    // The view this window renders. GPUI's Window holds a root view too.
    EntityId root = {};
    // Every entity `EntityRender` was asked for while the last frame was
    // built — GPUI's `Window::dirty_views`, and what makes `Notify` name a
    // window rather than every window. Rebuilt each frame.
    Vec<EntityId> rendered;
    struct PaintedNativeSurface {
        Listener onOmitted;
        Listener onMouseDown;
        uint64_t frame;
    };
    Vec<PaintedNativeSurface> paintedNativeSurfaces;
    // A debug build's paint_debug_info. The element each view rendered this
    // frame, which is where GPUI's ViewElement puts ElementId::View on the
    // id stack; and the elements whose hitboxes last frame's hit test found
    // under the pointer -- Hitbox::is_hovered -- by path.
    struct DebugViewRoot {
        const El* el = nullptr;
        EntityId view = {};
    };
    Vec<DebugViewRoot> debugViewRoots;
    Vec<uint32_t> debugHoveredPaths;
    // Whether a debug label painted this frame, which a change of the
    // secondary modifier repaints; and the label the pointer is over while
    // that modifier is held, whose press prints where the element was made.
    bool debugLabelShown = false;
    bool hasDebugSource = false;
    Bounds debugSourceBounds = {};
    const char* debugSourceFile = nullptr;
    int debugSourceLine = 0;
    int debugSourceColumn = 0;
    // How many times a press printed a source location, for the tests.
    int debugSourcePrints = 0;
    // window.modifiers(): what is held now, from the last key or pointer
    // event, a modifier key on its own included.
    Modifiers modifiers = {};
    // The modifiers of the last ModifiersChanged, and whether anything else
    // happened while exactly one of them was down. A release back to none
    // with nothing else seen is the lone-modifier keystroke.
    Modifiers pendingModifier = {};
    bool pendingModifierSawOther = false;
    // Window::image_cache_stack. `image_cache(entity)` / El::WithImageCache
    // on a container pushes for the layout and paint of its descendants.
    Vec<EntityId> imageCacheStack;
    // plot/appear.rs SCOPES: the PlotAppearScope keys being painted,
    // innermost last. Only non-empty while a scope paints its subtree.
    Vec<uint32_t> plotAppearScopes;
    // TextSelectionScopeStacks, for this window: the scopes of the elements
    // painting around the one painting now, innermost last.
    // with_text_selection_scope pushes and pops it.
    Vec<uint64_t> textSelectionScopes;
    // window.request_autoscroll: a box, in window coordinates, that what is
    // being built wants scrolled into view. An enclosing list takes it once it
    // has bound its rows (WindowTakeAutoscroll); one nobody took is dropped
    // when the next frame starts.
    bool hasAutoscroll = false;
    Bounds autoscroll = {};
    // The scroll boxes the frame before this one painted, swapped out of
    // `paint.scrolls` as the frame starts. Rust's `ScrollHandle::bounds()`
    // answers with the box the last layout gave it. Virtual lists bind rows
    // in prePaint from this frame's laid-out box, so they do not read this.
    Vec<ScrollRect> prevScrolls;
    // Keyboard-focus reveal notes from the frame on screen, and the stack of
    // reveal scrollers whose children are painting. Cleared as a frame starts.
    Vec<RevealFocusNote> revealNotes;
    Vec<RevealScrollSlot> revealStack;
    RevealFrame revealFrame;
    // Named Group(name) boxes from the last layout, read while preparing the
    // next one so a group_hover can change size before taffy runs. The
    // staging array is filled at the end of the layout that produced them.
    NamedGroupBound prevNamedGroups[kNamedGroupCap] = {};
    int prevNamedGroupCount = 0;
    NamedGroupBound namedGroups[kNamedGroupCap] = {};
    int namedGroupCount = 0;
    // Scroll ids whose bar the pointer covers with an occluder painted above
    // it, taken from the frame that just finished. Hover mode reads this
    // while painting, before that occluder exists again.
    Vec<int> scrollbarOccluded;
    // Rebuilt after layout from the frame's element tree. Platform adapters
    // read this; it owns no strings or callbacks beyond the frame arena.
    Vec<AccessibilityNode> accessibility;
    Vec<AccessibilityIdentity> accessibilityIdentities[2];
    int accessibilityIdentityFrame = 0;
    uint64_t accessibilityNextId = 1;
    Vec<AccessibilityLiveSnapshot> accessibilityLive[2];
    int accessibilityLiveFrame = 0;
    Listener onAccessibilityAnnouncement;
    bool accessibilityAnnouncementInitial = false;
    Vec<AccessibilityDocumentRevision> accessibilityDocuments[2];
    int accessibilityDocumentFrame = 0;
    bool hasLiveRegions = false;
    // Semantic-content hash from the last frame. Native adapters receive one
    // children-invalidated event only when it changes, not on every animation
    // repaint.
    uint64_t accessibilityHash = 0;
    // The element the pointer is over, for hover styles and on_hover. 0
    // while the last input was a key: GPUI's Hitbox::is_hovered answers
    // false in keyboard modality, so a key press ends the hover under a
    // still pointer and the next move or press brings it back.
    int hoverId = 0;
    // tooltip_pressed_trigger. A press keeps that trigger's tooltip
    // dismissed until the pointer moves outside these bounds. w < 0 is none.
    Bounds tooltipPressedTrigger = {0, 0, -1, 0};
    // The trigger that owns the pending or visible tooltip, by its
    // path id. A frame that no longer paints that trigger drops the
    // tooltip, which is the leave a removed element never reports.
    // The TextView whose link hover was last reported.
    EntityId linkHoverView;
    bool tooltipOwner = false;
    uint32_t tooltipOwnerPath = 0;
    // Window::last_input_modality == Keyboard: set by a key press, cleared by
    // a pointer move or press. A modifier on its own is not a key press, as
    // GPUI reads it as ModifiersChanged.
    bool lastInputKeyboard = false;
    // The held Alt was used for the mouse, a resize, or leaving the window.
    // GPUI 0.3.0 still reports that release as the keystroke "alt"; the
    // menu bar reads this and leaves the keyboard alone.
    bool altUsed = false;
    // A non-modifier key went down while Alt was held, so the release is
    // not the keystroke "alt".
    bool altChord = false;
    // The app menu bar drawn in this window, for Alt and F10.
    EntityId appMenuBar = {};
    // The pointer's last move was a finger's (on Windows, a tap, or a move
    // while the cursor still rests where the finger left it). Hover tooltips
    // don't show then: TooltipRequestShow ignores them, until the mouse moves.
    bool pointerFromTouch = false;
    bool hasRovingTabs = false;
    bool hasRovingRadios = false;
    bool hasRovingToggles = false;
    // Window::rem_size: what one rem is, in DIPs -- GPUI's default 16 until
    // something (Component's WindowState, every frame) sets it. It is the
    // font size the window's text starts at, and what an explicit font size,
    // written against a 16 px rem, scales with.
    float remSize = 16;
    int focusId = 0;
    // window.focus_generation: bumped every time the focus moves, so a
    // keystroke can tell that it stayed put without holding onto the element.
    int focusGen = 0;
    // cx.on_blur's listeners, oldest first; see WindowOnBlur.
    Vec<WindowBlurSub> blurSubs;
    int nextBlurSubId = 1;
    // Root's listener when the focused element leaves the rendered tree.
    Listener onFocusLost = {};
    float mouseX = 0;
    float mouseY = 0;
    bool pointerInWindow = false;
    // The modifiers the pointer last moved or pressed under. Rust reads them
    // off the MouseMoveEvent inside its handler; a hover here is worked out
    // by the frame builder, which has no event to read, so the window keeps
    // the last ones. What wants them: a secondary-hover over a symbol.
    Modifiers mouseModifiers = {};
    // What the pointer looks like right now; the OS is only told on a change.
    CursorKind cursor = CursorKind::Arrow;
    // The image shown in place of `cursor`, when the element asked for one.
    CursorImage* cursorImage = nullptr;
    bool cursorHidden = false;
    bool maximized = false;
    // The desktop backend's native fullscreen state, separate from maximize.
    bool fullScreen = false;
    // iconified (Windows), miniaturized (macOS), _NET_WM_STATE_HIDDEN (X11);
    // never set in the browser
    bool minimized = false;
    // Window::client_inset and window_decorations(). WindowBorder writes the
    // stable inset while it renders; fixed UI overlays read it while their
    // own trees are built, which is before their enclosing Root is wrapped.
    // Negative means no component has supplied one yet.
    float clientInset = -1;
    Tiling tiling = {};
    // WindowBorder::resize_hit_size. Kept here because Linux starts native
    // resizing in its event adapter rather than from a retained element.
    float resizeHitSize = 4;
    // The input region last given to the platform. A window starts out taking
    // input everywhere, so one that never has a shadow is never given one.
    bool hasInputRegion = false;
    Bounds inputRegion = {};
    // is_window_active: whether this window has the focus. A client-decorated
    // frame dims its border when it does not.
    bool active = true;
    Modifiers (*readPointerModifiers)() = nullptr;
    bool running = true;
    WindowShouldCloseFn shouldClose = nullptr;
    void* shouldCloseData = nullptr;
    // WindowOnBoundsChanged / WindowOnActivationChanged.
    WindowBoundsFn onBounds = nullptr;
    void* onBoundsData = nullptr;
    WindowActivationFn onActivation = nullptr;
    void* onActivationData = nullptr;
    // The parent a shown Dialog keeps from taking input; null otherwise.
    Window* modalParent = nullptr;
    bool anim = false;
    // window.request_animation_frame(): one more frame after this one, asked
    // for while the frame is being built and cleared as the next one starts,
    // so something that has finished moving stops asking. `anim` is the other
    // thing — a window that draws back to back until it is turned off.
    bool animFrame = false;
    // window.on_next_frame(): callbacks the next frame runs, each once.
    Vec<Listener> nextFrame;
    // The platform calls WindowFrameTick on each frame of the display. Without
    // it the window's timer paces frames, and with it the timer is only there
    // for when those calls stop coming.
    bool displayPaced = false;
    // When frames were last asked for what they had to do.
    double lastFrameAt = 0;
    // The earliest step or capped frame requested by the last render.
    double animationDeadline = 0;
    double sceneAnimationDeadline = 0;
    bool sceneAnimationPending = false;
    // invalidate_character_coordinates callbacks waiting for the next frame.
    int imeCoordinateCallbacks = 0;
    bool inDrawFrame = false;
    // A frame was asked for while one was being drawn.
    bool redrawAfterFrame = false;
    // The instant this frame started. Every transition in it samples the same
    // `now`, which is what Rust gets from reading the executor's clock.
    double frameNow = 0;
    // Time the last frame was presented / drawn. Used for inactive window
    // throttling (GPUI's inactive_frame_interval).
    double lastDrawTime = 0;
    bool mouseDown = false;
    // cx.stop_propagation(): set by a handler, read by the chain it is in.
    bool stopPropagation = false;
    // window.prevent_default for the press being dispatched: a listener that
    // took it says the default -- a field placing its caret -- must not
    // happen. Cleared as each press starts.
    bool defaultPrevented = false;
    // A dialog host saw an unmodified Enter that nothing had claimed yet.
    // The keymap runs after key listeners, so the confirm waits until no
    // binding took the key. 0 means none. The value is the host's focus id.
    int unclaimedEnterHost = 0;
    // The press focused what it landed on, which GPUI's focusable element
    // answers by preventing the default too. Kept apart from a listener's
    // prevent_default: the field the press is on still places its caret.
    bool pressTookFocus = false;
    // OngoingScroll is keyed by (mask axis, scroll id) upstream. Only one
    // pointer gesture can be active per axis in a window, so two slots retain
    // the same state without a map.
    int scrollLockHorizontalId = 0;
    int scrollLockVerticalId = 0;
    OngoingScroll scrollLockHorizontal = {};
    OngoingScroll scrollLockVertical = {};
    // The multi-click run in progress: when the last press landed, where, and
    // with which button, so WindowClickCount can tell the next press apart
    // from a second click. GPUI keeps the same three in its platform layer.
    double lastDownAt = 0;
    float lastDownX = 0;
    float lastDownY = 0;
    MouseButton lastDownButton = MouseButton::Left;
    int clickRun = 0;
    // The element that took the press, until the button comes back up: what
    // GPUI's drag gives an element for free. 0 when nothing is held.
    int pressedId = 0;
    // What the press that is still down looked like: GPUI keeps the whole
    // MouseDownEvent as `pending_mouse_down` and hands it to the click it
    // makes on release, which is where the count and the modifiers come from.
    int pressedCount = 1;
    // pending_mouse_down being Some: a press is waiting to become a click.
    bool pressPending = false;
    // Where the press landed, and whether the pointer has since travelled far
    // enough to call it a drag. GPUI starts a drag from the move rather than
    // the press, and a drag takes the release the click would have had.
    float pressedX = 0;
    float pressedY = 0;
    bool pressedMoved = false;
    MouseButton pressedButton = MouseButton::Left;
    Modifiers pressedModifiers = {};
    // The drag in flight: what the press picked up, and which drop target the
    // pointer is over right now. GPUI keeps the same pair — `active_drag` and
    // the hitbox its drop handlers consult — on its Window.
    int auxiliaryPressedId = 0;
    MouseButton auxiliaryPressedButton = MouseButton::Left;
    DragPayload activeDrag = {};
    Arena* dragPathStorage = nullptr;
    int dragOverId = 0;
    // The OS file drag in flight, and the paths it entered with. Owned.
    // Cleared when the drag is dropped or leaves. `externalPaths` on the
    // DropEvent points here for the listener.
    bool fileDrop = false;
    Str fileDropPaths = {};
    // The ExternalText drag's text and URL, owned the same way.
    Str fileDropText = {};
    Str fileDropUrl = {};
    // AnyDrag::cursor_offset: where inside the dragged element the press
    // landed, so whatever is drawn under the pointer sits where the element
    // was rather than jumping its corner to the cursor.
    float dragOffX = 0;
    float dragOffY = 0;
    bool eatReturn = false;
    // The keystroke the keymap took also arrives as a character, and a
    // character the keymap took is not text. Set on the key, read and cleared
    // on the character that follows it.
    bool eatChar = false;
    // pending_keyboard_down: an Enter or Space is down on the focused
    // element, and the generation the focus was at when it went down.
    bool keyPressPending = false;
    int keyPressGen = 0;
    // TranslateMessage has already queued WM_SYSCHAR by the time WndProc
    // learns that GPUI handled its WM_SYSKEYDOWN. Suppress that paired
    // character so an Alt+letter binding does not also activate a menu/beep.
    bool eatSysChar = false;
    // The scrollbar being dragged, and how far into its thumb the press
    // landed. GPUI keeps the same pair in ScrollbarState::drag_pos.
    int scrollDragId = 0;
    float scrollDragGrab = 0;
    // Which of the box's two bars is being dragged.
    bool scrollDragHorizontal = false;
    // The field a thumb drag writes to, used when scrollId is 0 so the
    // next frame can still find the box. BindInput is enough; the id is
    // not.
    InputState* scrollDragInput = nullptr;
    bool touchScrollbarDrag = false;
    // A touch drag that began on a handle of the focused field's touch
    // selection: its moves and its end go to the field (touch.rs
    // update_edge_drag / end_edge_drag).
    bool touchInputHandle = false;
    // A platform offers a finger as TouchDrag before synthesizing its mouse
    // press. The next down can therefore distinguish a tap from a mouse.
    bool touchPressPending = false;
    bool touchPress = false;
    // window.request_virtual_keyboard calls. A platform without a soft
    // keyboard ignores the request; the count is what a test reads.
    int virtualKeyboardRequests = 0;
    // visual_viewport_bounds. Unset means the whole window, which is what
    // a desktop reports. A host writes the visible rectangle when a
    // keyboard or a zoom covers part of the layout area.
    bool hasVisualViewport = false;
    Bounds visualViewport = {};
    // WindowInsets::safe_area and ime. Zero until a host reports them.
    Edges safeAreaInsets = {};
    Edges imeInsets = {};
    // Drag offsets are stored immediately, while the view notification is
    // coalesced to the scrollbar's 120 Hz default. A release flushes the
    // newest point and clears any trailing deadline.
    bool scrollDragNotifyPending = false;
    double scrollDragLastNotify = 0;
    double scrollDragNotifyDue = 0;
    Listener scrollDragNotifyListener = {};
    ScrollEvent scrollDragNotifyEvent = {};
    // Offsets layout clamped because the box grew past its content
    // (`clamp_scroll_position`). Each is reported to the view that owns it
    // after the frame paints, so its state does not keep a value the box no
    // longer scrolls to.
    struct ScrollClampNote {
        const El* element = nullptr;
        Listener listener = {};
        ScrollEvent ev = {};
    };
    Vec<ScrollClampNote> scrollClampNotes;
    bool longPressSelection = false;
    // The field that claimed the long press in progress (touch.rs
    // on_long_press) and so takes its moves and its release. Only good while
    // it is still `input`, the field the press focused.
    InputState* longPressInput = nullptr;
    // WindowGestureBegin/End: the touch that platform gestures belong to.
    // Its pinches and gestures go to the elements where it began.
    bool gestureAnchored = false;
    Point gestureAnchor = {};
    // TouchEvent: the listener that took each live contact's Started.
    TouchCapture touchCaptures[kTouchCaptureMax] = {};
    // WindowTouch*: a host-owned iOS/Android view feeds raw touches here.
    TouchHostKind touchHost = TouchHostKind::None;
    // SliderState::touch_drag: the slider a live TouchDrag was claimed by,
    // the axis it maps along, and whether it moves a range's start thumb.
    // Checked against the painted sliders before each use, since the state
    // is the caller's.
    SliderState* touchSlider = nullptr;
    Axis touchSliderAxis = Axis::Horizontal;
    bool touchSliderStart = false;
    Point touchHostStart = {};
    Point touchHostLast = {};
    double touchHostStartAt = 0;
    InputState* input = nullptr;
    // This window's one TooltipOverlay. Created on first use, the way a
    // field's blink cursor is.
    EntityId tooltip = {};
    // The TooltipOverlay the window's root view owns, when it has one of its
    // own -- ShellRoot::tooltip_overlay. A trigger that root drew
    // (El::rootTooltip) shows there, with the root's look; every other one
    // shows in `tooltip`.
    EntityId rootTooltip = {};
    // Window::prompt: the fallback prompt drawn over everything, or none.
    EntityId prompt = {};
    // Native prompts (and the test platform's) not yet answered.
    Vec<PromptRequest*> nativePrompts;
    // WindowStartDragOut's drag, until the platform finishes it.
    DragOutRequest* dragOut = nullptr;
    Overlay overlay = {};
    InspectorState inspector = {};
    MenuState menu = {};
    Vec<FocusRect> focusEls;
    // The element of focusEls that had the focus when they were collected,
    // or 0: rendered_frame.focus_path(), for the focus-lost listener.
    int collectedFocus = 0;
    // The focus trap a container asked to hold focus this frame, settled
    // after the focusables are collected. 0 when nothing asked.
    int pendingTrap = 0;
    // Which trap was present in the preceding rendered frame. A trap takes
    // focus when it first appears, but an already-open one does not reclaim
    // focus that code deliberately moved elsewhere.
    int previousTrap = 0;
    // The trap container's own focus id, for a trap that holds no tab stop.
    int pendingTrapHost = 0;
    FocusTrapEntry pendingTrapEntry = FocusTrapEntry::Default;
    Vec<KeyedSlot> keyed;
    // The frame's key contexts and action handlers, in tree order.
    Vec<DispatchNode> dispatch;
    Vec<MotionSlotRec> motionSlots;
    WinOpts opts = {};
    // Window-level subscriptions bound to view entities.
    Listener onKey = {};
    Listener onClick = {};
    Listener onMouseDown = {};
    Listener onMouseUp = {};
    Listener onMouseMove = {};
    Listener onMouseExit = {};
    Listener onScrollWheel = {};
    // Armed timers, any number of them.
    Vec<TimerSub> timers;
    int nextTimerId = 1;
    // Set while WindowTimerTick walks `timers`: a cancel then marks the entry
    // (id 0) for the tick's sweep instead of shifting the array under it.
    bool timersTicking = false;
    // Set by WindowClosed, never cleared: the OS window is gone. The Window
    // stays in app->windows (platform code may still hold it), inert.
    bool closed = false;
    // WindowClosed has queued the release of this window's resources.
    bool closeReapPending = false;
    // Which InputState had focus last frame, so the runtime can start and stop
    // its caret without every app wiring that up.
    InputState* prevInput = nullptr;
    // Ring of the last kFrameTraceCap draw times; frameSeq counts every frame
    // ever drawn and is what a collector cursors on.
    FrameTiming frameTrace[kFrameTraceCap] = {};
    uint64_t frameSeq = 0;
    // The Scrolling bars' fade and slide state, keyed by scroll id; owned,
    // see WindowScrollFadeFree.
    Vec<ScrollFade>* scrollFades = nullptr;
    // AppInvalidate calls since the last recorded frame; the next frame takes
    // them as its `invalidations` and zeroes it.
    uint64_t invalidations = 0;
    // A repaint is owed: AppInvalidate sets it, a platform's redraw clears it.
    // The browser's frame loop paints only when it is set; Windows asks the
    // OS for a WM_PAINT instead (PlatInvalidate).
    bool dirty = true;

    Window() = default;
    // Drops the focus registration a field is still holding on this window.
    // The mirror of ~InputState, which drops the one this window is holding
    // on the field; see window_common.cpp.
    ~Window();
};

// ─── context ──────────────────────────────────────────────────────────────

// GPUI's Context<T>. `win` is null outside a window callback, `a` is the frame
// arena during render, `self` is the entity currently rendering or updating.
struct Ctx {
    App* app = nullptr;
    Window* win = nullptr;
    Arena* a = nullptr;
    EntityId self = {};
    // The ids of the widgets this one is being built inside, folded together
    // — window.element_id_stack, which GPUI has already pushed by the time a
    // child's render runs. The port builds its tree before IdsCollect folds
    // anything, so a widget that names itself pushes it here as well, and a
    // `use_keyed_state` asked for underneath is keyed by the whole stack.
    // See IdScope.
    uint32_t path = 0;
};

// The same fold IdsCollect uses on the element tree, over one more name.
uint32_t IdFoldName(uint32_t parent, Str name);

// with_element_id: the widget's name is on the stack while its parts are
// built, and off it again afterwards. A widget that owns a name pushes one of
// these at the top of the function that builds its children.
struct IdScope {
    Ctx* cx = nullptr;
    uint32_t prev = 0;

    IdScope(Ctx* c, Str name) : cx(c), prev(c ? c->path : 0) {
        if (cx) {
            cx->path = IdFoldName(prev, name);
        }
    }
    ~IdScope() {
        if (cx) {
            cx->path = prev;
        }
    }
    IdScope(const IdScope&) = delete;
    IdScope& operator=(const IdScope&) = delete;
};

EntityId EntityNewRaw(App* app, void* ptr, RenderFn render, DropFn drop);
void* EntityGet(App* app, EntityId id);
// The entity's destructor, used as its type when a downcast has no RTTI.
bool EntityHasDrop(App* app, EntityId id, DropFn drop);
void EntityDrop(App* app, EntityId id);
void EntityDropAll(App* app);

// A typed handle. Stale handles read back as null instead of dangling.
template <typename T>
struct Entity {
    EntityId id = {};

    bool IsValid() const { return id.IsValid(); }
    T* Get(App* app) const { return (T*)EntityGet(app, id); }
    T* Get(Ctx* cx) const { return (T*)EntityGet(cx->app, id); }
};

template <typename T>
void EntityDropT(void* p) {
    delete (T*)p;
}

// cx.new(|cx| T::default()). T must expose `static El* Render(T*, Ctx*)`.
template <typename T>
Entity<T> EntityNew(App* app) {
    Entity<T> e;
    e.id = EntityNewRaw(app, new T(), (RenderFn)&T::Render, &EntityDropT<T>);
    return e;
}

template <typename T>
Entity<T> EntityNew(Ctx* cx) {
    return EntityNew<T>(cx->app);
}

// State with no Render, e.g. a model the views read.
template <typename T>
Entity<T> EntityNewState(App* app) {
    Entity<T> e;
    e.id = EntityNewRaw(app, new T(), nullptr, &EntityDropT<T>);
    return e;
}

// cx.listener(|this, ev, window, cx| ...). The cast mirrors MkFunc0/MkFunc1.
// E is whichever event struct the handler takes: ClickEvent, KeyEvent, ...
template <typename T, typename E>
Listener Listen(Ctx* cx, void (*fn)(T*, Ctx*, const E*)) {
    Listener l;
    l.SetFn(fn);
    l.view = cx->self;
    return l;
}

// cx.listener(move |this, ...| ... ix ...): same, carrying a captured value.
template <typename T, typename E>
Listener Listen(Ctx* cx, void (*fn)(T*, Ctx*, const E*, int64_t), int64_t arg) {
    Listener l;
    l.SetFn(fn);
    l.view = cx->self;
    l.arg = arg;
    l.SetArgBound();
    return l;
}

// A handler that takes a value the component supplies: which day of the
// calendar, which combobox row. The component fills it with ListenerArg.
template <typename T, typename E>
Listener Listen(Ctx* cx, void (*fn)(T*, Ctx*, const E*, int64_t)) {
    Listener l;
    l.SetFn(fn);
    l.view = cx->self;
    l.SetHasArg();
    return l;
}

// Bind the value a component hands its caller. This is what a Rust closure
// gets as its event payload: `.on_click(cx.listener(|this, day, _, cx| ...))`.
inline Listener ListenerArg(Listener l, int64_t arg) {
    if (l.IsValid()) {
        l.arg = arg;
        l.SetArgBound();
    }
    return l;
}

// The same, for the value a widget produces rather than one its caller chose:
// which day of the calendar, the state a checkbox activation lands on. Rust
// passes that beside whatever the closure captured, so a caller that already
// bound its own — which of ten toggles this is — keeps it. A listener without
// a value parameter keeps its original calling convention.
inline Listener ListenerFill(Listener l, int64_t v) {
    if (l.IsValid() && l.HasArg() && !l.ArgBound()) {
        l.arg = v;
    }
    return l;
}

// Same, but bound to another entity instead of the one that is rendering.
template <typename T, typename E>
Listener ListenTo(Entity<T> e, void (*fn)(T*, Ctx*, const E*)) {
    Listener l;
    l.SetFn(fn);
    l.view = e.id;
    return l;
}

// The same fill-me-in handler as the third Listen above, bound to another
// entity: the component supplies the value — which menu row was taken —
// rather than the caller having captured one.
template <typename T, typename E>
Listener ListenTo(Entity<T> e, void (*fn)(T*, Ctx*, const E*, int64_t)) {
    Listener l;
    l.SetFn(fn);
    l.view = e.id;
    l.SetHasArg();
    return l;
}

template <typename T, typename E>
Listener ListenTo(Entity<T> e, void (*fn)(T*, Ctx*, const E*, int64_t),
                  int64_t arg) {
    Listener l;
    l.SetFn(fn);
    l.view = e.id;
    l.arg = arg;
    l.SetArgBound();
    return l;
}

// ─── EventEmitter (crates/gpui/src/app/entity_map.rs, subscriber lists) ───
//
// Rust marks what an entity emits with `impl EventEmitter<E> for T`, sends one
// with `cx.emit(e)`, and hears it with `cx.subscribe(&entity, ..)`. An empty
// specialization is the C++ declaration of the same pairing:
//
//     template <> struct EventEmitter<MyState, MyEvent> {};
//
// A state may have more than one specialization. Subscribe and EntityEmit are
// constrained by that declaration, and the erased runtime key keeps those
// event channels separate.
template <typename T, typename E>
struct EventEmitter;

template <typename T, typename E>
concept EmitsEvent = requires {
    sizeof(EventEmitter<T, E>);
};

// gpui's DismissEvent: what a popup-owning entity emits when it closes.
struct DismissEvent {};

template <typename E>
const void* EntityEventType() {
    static const uint8_t key = 0;
    return &key;
}
//
// A Subscription is a handle rather than a guard: nothing is destroyed on
// scope exit in a tree of POD state, so it is dropped by asking. It rarely
// has to be: a subscription whose subscriber has gone away is swept on the
// next emit, which is the lifetime that mattered.
struct Subscription {
    int id = 0;

    bool IsValid() const { return id != 0; }
};

Subscription EntitySubscribeRaw(App* app, EntityId emitter,
                                const void* eventType, Listener handler);
void EntityUnsubscribe(App* app, Subscription sub);

// ─── observers (crates/gpui/src/app.rs, `observers`) ─────────────────────
//
// `cx.observe(&entity, |this, observed, cx| ..)`: the untyped half of the
// pair above. An emitter sends an event and says what it is; an entity that
// notifies says only that it changed, and whoever is watching hears about it.
// The handler is called with the entity that notified, so one observer can
// watch several.
Subscription EntityObserveRaw(App* app, EntityId observed, Listener handler);
void EntityUnobserve(App* app, Subscription sub);
int EntityObserverCount(App* app, EntityId observed);

// `cx.notify()` for an entity that is not the one in hand, and the whole of
// what `Notify(cx)` does: run the observers, then invalidate the windows that
// rendered that entity last frame. A window that has never rendered it — a
// state entity that is not a view, a view whose first frame has not been
// built — falls back to `from`, and to every window when there is none, which
// is what this did for everything before there was anything to be precise
// with.
void NotifyEntity(App* app, EntityId id, Window* from);
// The erased runtime half used by the typed EntityEmit wrapper and by dynamic
// language bridges. `ev` does not outlive the call.
void EntityEmitRaw(App* app, Window* win, EntityId emitter,
                   const void* eventType, const void* ev);
// How many subscriptions the emitter has, stale ones swept first. For a
// caller that has to know whether anybody is listening at all.
int EntitySubscriberCount(App* app, EntityId emitter);

// cx.subscribe(&emitter, cx.listener(..)): the handler belongs to whatever is
// rendering, the way Listen's does, and runs whenever `emitter` emits an E.
template <typename T, typename S, typename E>
requires EmitsEvent<T, E> Subscription
Subscribe(Ctx* cx, Entity<T> emitter, void (*fn)(S*, Ctx*, const E*)) {
    Listener l;
    l.SetFn(fn);
    l.view = cx->self;
    return EntitySubscribeRaw(cx->app, emitter.id, EntityEventType<E>(), l);
}

// cx.observe(&entity, ..): `handler` runs on `cx->self` whenever `observed`
// notifies. The event pointer a listener takes is the notifying EntityId,
// since an observer that watches more than one has to tell them apart.
template <typename T, typename S>
Subscription Observe(Ctx* cx, Entity<T> observed,
                     void (*handler)(S*, Ctx*, const EntityId*)) {
    Listener l = Listen(cx, handler);
    return EntityObserveRaw(cx->app, observed.id, l);
}

// The same for a caller that has the observer's handle rather than a Ctx.
template <typename T, typename S>
Subscription ObserveTo(App* app, Entity<T> observed, Entity<S> observer,
                       void (*handler)(S*, Ctx*, const EntityId*)) {
    Listener l = ListenTo(observer, handler);
    return EntityObserveRaw(app, observed.id, l);
}

// The same, for a subscriber that is not the one rendering.
template <typename T, typename S, typename E>
requires EmitsEvent<T, E> Subscription SubscribeTo(App* app, Entity<T> emitter,
                                                   Entity<S> subscriber,
                                                   void (*fn)(S*, Ctx*,
                                                              const E*)) {
    Listener l;
    l.SetFn(fn);
    l.view = subscriber.id;
    return EntitySubscribeRaw(app, emitter.id, EntityEventType<E>(), l);
}

// The same, with the value a Rust closure would capture.
template <typename T, typename S, typename E>
requires EmitsEvent<T, E> Subscription
SubscribeTo(App* app, Entity<T> emitter, Entity<S> subscriber,
            void (*fn)(S*, Ctx*, const E*, int64_t), int64_t arg) {
    Listener l = ListenTo(subscriber, fn, arg);
    return EntitySubscribeRaw(app, emitter.id, EntityEventType<E>(), l);
}

// cx.emit(ev): every live subscriber to this event type hears it, oldest
// first. The event pointer does not outlive the call.
template <typename T, typename E>
requires EmitsEvent<T, E> void EntityEmit(App* app, Window* win,
                                          Entity<T> emitter, const E* ev) {
    EntityEmitRaw(app, win, emitter.id, EntityEventType<E>(), ev);
}

template <typename T, typename E>
requires EmitsEvent<T, E> void Emit(Ctx* cx, Entity<T> emitter, const E* ev) {
    EntityEmit(cx->app, cx->win, emitter, ev);
}

// cx.notify(): the frame tree is rebuilt from scratch, so this just schedules
// a repaint of every window. GPUI tracks which views observe the entity.
void Notify(Ctx* cx);
void NotifyApp(App* app);
void ListenerCall(App* app, Window* win, const Listener& l, const void* ev);

// Render an entity into `a`, building the Ctx for it.
El* EntityRender(App* app, Window* win, Arena* a, EntityId id);

// window.use_keyed_state(key, cx, init)
// Pointer-valued use_keyed_state. `fresh` is a fully constructed object;
// the first call adopts it, later calls delete the unused candidate and
// return the object already stored under the key. WindowKeyedFree runs every
// adopted object's drop function.
void* WindowKeyedState(Window* win, uint32_t key, void* fresh, DropFn drop);
void WindowKeyedFree(Window* win);
// The same slot with GPUI's element-state lifetime rather than the
// window's: every frame that builds the element asks for it, and the first
// frame that does not ask drops it (WindowKeyedSweep, run at the end of each
// frame the way WindowMotionSweep is). What an element owns -- a document's
// image loads -- goes with the element this way instead of with the window.
void* WindowFrameKeyedState(Window* win, uint32_t key, void* fresh,
                            DropFn drop);
void WindowKeyedSweep(Window* win);

// The transition state behind one id, created zeroed on first ask and marked
// as wanted by this frame. Everything about it is in base/motion.h; this is
// the store, which has to live with the window.
void* WindowMotionState(Window* win, uint32_t key, int size);
// Drop what this frame did not ask for, which is what GPUI does with the
// state of an element it no longer renders.
void WindowMotionSweep(Window* win);
// PlotAppearScope's half in the runtime: the scope's liveness token, a
// motion slot under the scope's key (zero when the slot is new, which is a
// scope that was not painted last frame), touched each frame the scope paints
// so it lives exactly as long as that; and the innermost scope painting now,
// or 0.
uint32_t* WindowPlotAppearScopeToken(Window* win, uint32_t key);
uint32_t WindowPlotAppearScope(const Window* win);
void WindowMotionFree(Window* win);

template <typename T>
T* KeyedState(Ctx* cx, uint32_t key) {
    void* p = WindowKeyedState(cx->win, key, new T(), &EntityDropT<T>);
    return (T*)p;
}

template <typename T>
T* FrameKeyedState(Ctx* cx, uint32_t key) {
    void* p = WindowFrameKeyedState(cx->win, key, new T(), &EntityDropT<T>);
    return (T*)p;
}

// The same window-keyed state, as an entity. `use_keyed_state` in Rust hands
// back an `Entity<T>`, which is what lets the state own timers and listeners
// of its own; KeyedState above is only a pointer, so nothing can be bound to
// it. A widget whose behavior outlives one frame — a hover card counting down
// to open — needs this one.
EntityId WindowKeyedEntity(Window* win, App* app, uint32_t key, void* fresh,
                           DropFn drop);

// A keyed slot is remembered by its key alone, so two different states under
// one name are one slot — and the second would read the first's memory as its
// own. `kind` is a constant per state type (the hash of its name is what the
// callers pass), which is what keeps, say, a popover's own state and the
// listeners its escape runs apart.
inline uint32_t KeyedKey(uint32_t name, uint32_t kind) {
    uint32_t h = name * 2654435761u;
    h ^= kind + 0x9e3779b9u + (h << 6) + (h >> 2);
    return h ? h : 1u;
}

// use_keyed_state's key: the name folded into the stack of ids above it, so
// the same local name under two different widgets is two states. A caller
// that has already qualified its name by hand gets the same answer it did
// before, since nothing above it has pushed a scope.
inline uint32_t KeyedName(Ctx* cx, Str name) {
    return IdFoldName(cx ? cx->path : 0, name);
}

template <typename T>
Entity<T> KeyedEntity(Ctx* cx, uint32_t key) {
    Entity<T> e;
    e.id = WindowKeyedEntity(cx->win, cx->app, key, new T(), &EntityDropT<T>);
    return e;
}

// window.with_element_state(global_id, ..): state that belongs to one element
// rather than to the view that built it. The key is the element's name folded
// into the stack of ids above it — which is what a GlobalElementId is — so
// the same local name under two widgets is two states. `kind` is the state's
// own name, since a key remembers a slot and not what was put in it.
template <typename T>
T* ElementState(Ctx* cx, Str name, Str kind) {
    return KeyedState<T>(cx, KeyedKey(KeyedName(cx, name), HashClickId(kind)));
}

// The same, as an entity — for state a listener has to be bound to, which is
// what an element that answers its own presses needs.
template <typename T>
Entity<T> ElementStateEntity(Ctx* cx, Str name, Str kind) {
    return KeyedEntity<T>(cx, KeyedKey(KeyedName(cx, name), HashClickId(kind)));
}

// The height an element was laid out at, for a widget that needs it as a
// number while it builds. Rust's uniform_list and list virtualize at
// prepaint from the bounds layout gave them; this tree builds its rows
// before layout, so the number is the one the element was laid out at last
// frame. The first frame has none and builds with `fallback`; a frame whose
// laid-out height differs from the one it was built with builds the box
// again at prepaint when the tracker has a rebuild, and otherwise asks for
// one more frame, built with the new one. The slot is GPUI's element state:
// keyed by the name under the current id scope, and dropped the first frame
// that does not ask for it.
struct LaidOutHeight {
    // What the element measured last frame, or -1 before it has been laid
    // out. `built` is what this frame's build used.
    float measured = -1;
    float built = -1;
    // Frames asked for in a row without the build catching up, which caps a
    // height that depends on itself at one extra frame per change.
    int chase = 0;
    // Taken off the element's laid-out height before it is recorded: what
    // surrounds the viewport inside the tracked box, in DIPs. With
    // `contentBox`, the box's own vertical padding and border come off too,
    // read after layout, so a script's p_4 is accounted for whatever it is.
    float inset = 0;
    bool contentBox = false;
    // What builds the virtualized part of the box again for a height, set
    // each frame by TrackLaidOutHeight. With one, a frame laid out at another
    // height than it was built with is built again at prepaint -- uniform_list
    // binding its rows from the bounds layout gave it -- rather than a frame
    // later.
    bool (*rebuild)(void* user, Ctx* cx, El* box, float height) = nullptr;
    void* rebuildUser = nullptr;
    Ctx cx = {};
};

// This frame's slot under `name`, with `built` set to the height to build
// with: last frame's measurement, or `fallback` before there is one.
LaidOutHeight* UseLaidOutHeight(Ctx* cx, Str name, float fallback);
// Record the box `e` is laid out at into `slot` when this frame paints it.
// `e` must not already carry a prepaint or a custom paint of its own, which
// is when this returns false and records nothing.
bool TrackLaidOutHeight(Ctx* cx, El* e, LaidOutHeight* slot);
// The same, with what builds `e` again for a height: called at prepaint when
// `e` is laid out at another height than the frame was built with. True when
// it replaced the box's children, which are then laid out again inside it;
// false when it only took the number in (a list whose rows a VirtualList
// binds at prepaint anyway).
bool TrackLaidOutHeight(Ctx* cx, El* e, LaidOutHeight* slot,
                        bool (*rebuild)(void* user, Ctx* cx, El* box,
                                        float height),
                        void* user);
// The prepaint half without a window: take a laid-out box height into the
// slot and answer whether one more frame should be built with it.
bool LaidOutHeightObserve(LaidOutHeight* slot, float boxHeight);

// Window-level subscriptions. GPUI spells these window.on_key_down and
// cx.spawn + Timer::after; here each one is a Listener bound to a view.
void WindowOnKey(Window* win, Listener l);
// cx.observe_keystrokes(handler): called after a keystroke, and after a
// lone Alt release. Observed, not intercepted, unless the handler stops it.
void AppObserveKeystrokes(App* app,
                          void (*fn)(Window* win, KeystrokeEvent* ev));
// cx.intercept_keystrokes(handler): runs before key bindings. The handler
// may clear `propagate` to keep the keystroke from the keymap.
void AppInterceptKeystrokes(App* app, Listener l);
void AppRemoveKeystrokeInterceptor(App* app, Listener l);
// Runs every interceptor. False when one of them stopped the keystroke.
bool WindowRunKeystrokeInterceptors(Window* win, KeystrokeEvent* ev);
// The innermost key context of the focused element, or 0.
uint32_t WindowInnermostKeyContext(Window* win);
// Fires for a click no element handled — the outside click that dismisses an
// overlay. Elements carry their own listener; this is not a dispatch table.
void WindowOnUnhandledClick(Window* win, Listener l);

// window.toggle_inspector, and the picking mode its magnifier button starts.
// Ctrl+Shift+I toggles it, as it does in Rust on everything but macOS.
void WindowToggleInspector(Window* win);
void WindowInspectorPick(Window* win, bool picking);
const InspectorState* WindowInspector(Ctx* cx);

// window.active_drag: what a press picked up, or an invalid payload when
// nothing is being dragged. A drop target reads it to decide whether to show
// itself at all, the way Rust's `drag_over::<T>` only exists for a drag of
// that type.
const DragPayload* WindowActiveDrag(Ctx* cx);
// window.is_window_active().
bool WindowIsActive(Ctx* cx);
// Whether the current/last synthesized mouse press began as a touch.
bool WindowIsTouchPress(Ctx* cx);
// What the platform calls when the window takes or loses the focus.
void WindowSetActive(Window* win, bool active);
// Which element the drag is over, of those that take its kind — 0 for none.
// `El::Click(id)` names an element, so this answers with that id.
int WindowDragOverId(Ctx* cx);
// cx.stop_propagation(): the rest of the chain does not hear the event the
// handler is in. Only an element's mouse handler has a chain to stop.
void WindowStopPropagation(Ctx* cx);
// window.prevent_default / default_prevented, for the press in flight.
void WindowPreventDefault(Ctx* cx);
bool WindowDefaultPrevented(const Window* win);
// The same cursor offset, for whoever draws the thing being dragged.
Point WindowDragOffset(Ctx* cx);
// One subscription per event type, which is what window.on_mouse_event::<T>
// asks for in Rust. Each handler takes the matching event:
// `void OnDown(T* self, Ctx* cx, const MouseDownEvent* ev)`.
void WindowOnMouseDown(Window* win, Listener l);
void WindowOnMouseUp(Window* win, Listener l);
void WindowOnMouseMove(Window* win, Listener l);
void WindowOnMouseExit(Window* win, Listener l);
void WindowOnScrollWheel(Window* win, Listener l);
// cx.spawn(async move |this, cx| ...) with nothing to await: run `l` against
// its entity on the main thread, once this pass of the event loop is over.
// Safe to call from a worker thread, which is the point — a background job
// finishes with one of these rather than touching an entity itself.
//
// `ev` is what the listener receives, and must outlive the post; it is
// usually the job struct the worker filled in, and freeing it is the last
// thing the listener does. The post is dropped if the window has closed or
// the entity has gone by the time it runs, which is what Rust's
// `this.update(cx, ..).ok()` swallows.
//
// See sys/executor.h for the half of this that has no window: ExecPost.
void WindowPost(Window* win, Listener l, const void* ev = nullptr);

// Repeating timer; GPUI's system_monitor does the same with a spawned task
// that sleeps and calls cx.notify(). Returns a handle, or 0. Any number may
// be armed at once.
int WindowSetInterval(Window* win, int ms, Listener l);
// Fires once, then forgets itself. GPUI's Timer::after.
int WindowSetTimeout(Window* win, int ms, Listener l);
void WindowCancelTimer(Window* win, int id);

// ─── caret ────────────────────────────────────────────────────────────────
//
// Port of crates/base/src/input/base/blink_cursor.rs. A blinking caret is
// state, not a function of the clock: a one-shot delay flips it, and every
// repaint in between shows what the last flip decided. Sampling the clock at
// paint time instead makes the caret invisible whenever nothing happens to
// repaint during the lit half.
//
// The phase length and the idle timeout come from CursorBlink on the theme.
// The default still blinks every 500 ms and never goes idle. A steady policy,
// or an idle timeout that has elapsed, leaves the caret visible with no timer.
//
// One per text field, the way Rust gives every InputState its own
// Entity<BlinkCursor>. `handle` is an EntityId the owner keeps; the first
// Start creates the entity behind it.

// Application-wide caret visibility policy. Private fields in Rust; the
// unset idle timeout is -1, and an interval of 0 is steady.
struct CursorBlink {
    int intervalMs = 500;
    int idleTimeoutMs = -1;

    static CursorBlink Steady() {
        CursorBlink policy;
        policy.intervalMs = 0;
        policy.idleTimeoutMs = -1;
        return policy;
    }
    static CursorBlink Blinking(int intervalMs) {
        CursorBlink policy;
        policy.intervalMs = intervalMs;
        policy.idleTimeoutMs = -1;
        return policy;
    }
    CursorBlink WithIdleTimeout(int timeoutMs) const {
        CursorBlink policy = *this;
        policy.idleTimeoutMs = timeoutMs;
        return policy;
    }
    bool IsSteady() const { return intervalMs <= 0; }
    bool Interval(int* out) const {
        if (IsSteady()) {
            return false;
        }
        if (out) {
            *out = intervalMs;
        }
        return true;
    }
    // None when steady, so a timeout attached to a steady policy is ignored.
    bool IdleTimeout(int* out) const {
        if (IsSteady() || idleTimeoutMs < 0) {
            return false;
        }
        if (out) {
            *out = idleTimeoutMs;
        }
        return true;
    }
    // Every steady spelling collapses to one value, so switching among them
    // is not a policy change.
    CursorBlink Normalized() const { return IsSteady() ? Steady() : *this; }
};

struct BlinkCursor {
    bool visible = false;
    bool paused = false; // solid, because the user is typing
    // The armed one-shot. 0 is "no timer": steady, idle, or stopped.
    int timer = 0;
    uint32_t epoch = 0;
    uint32_t armedEpoch = 0;
    // Milliseconds since the clock's epoch of the last focus, edit or cursor
    // movement. Negative when the caret is not running.
    int64_t lastActivityMs = -1;
    CursorBlink policy = {};
    App* app = nullptr;
    Window* win = nullptr;
    EntityId self = {};

    ~BlinkCursor();
    static void OnTick(BlinkCursor* self, Ctx* cx, const TickEvent* ev);
};

// Theme updates that change the normalized policy. Focused carets adopt it
// immediately; a caret that is not running only stores it.
void BlinkRetarget(App* app, const CursorBlink& policy);

// Every call restarts from a visible caret. Rust calls this from focus,
// from on_focus, and when the window becomes active.
void BlinkStart(App* app, Window* win, EntityId* handle);
void BlinkStop(App* app, Window* win, EntityId* handle);
// Keep it solid, then resume blinking shortly after — Rust's
// pause_blink_cursor, called from every edit and cursor movement.
void BlinkPause(App* app, Window* win, EntityId* handle);
// What a text widget asks before drawing its caret. Rust:
// blink_cursor.read(cx).visible().
bool BlinkVisible(App* app, EntityId handle);

// The same, when a Ctx is already in hand — which it is inside any Render.
inline void BlinkStart(Ctx* cx, EntityId* handle) {
    BlinkStart(cx->app, cx->win, handle);
}
inline void BlinkStop(Ctx* cx, EntityId* handle) {
    BlinkStop(cx->app, cx->win, handle);
}
inline void BlinkPause(Ctx* cx, EntityId* handle) {
    BlinkPause(cx->app, cx->win, handle);
}
inline bool BlinkVisible(Ctx* cx, EntityId handle) {
    return BlinkVisible(cx->app, handle);
}

// The input engine, when a Ctx is already in hand — which it is inside any
// Render and any listener.
inline void InputFocus(InputState* s, Ctx* cx) {
    InputFocus(s, cx->app, cx->win);
}
inline void InputBlur(InputState* s, Ctx* cx) {
    InputBlur(s, cx->app, cx->win);
}
inline void InputMoveTo(InputState* s, Ctx* cx, int offset) {
    InputMoveTo(s, cx->app, cx->win, offset);
}
inline void InputSelectAll(InputState* s, Ctx* cx) {
    InputSelectAll(s, cx->app, cx->win);
}
inline void InputClean(InputState* s, Ctx* cx) {
    InputClean(s, cx->app, cx->win);
}
inline void InputReplaceAll(InputState* s, Ctx* cx, Str value) {
    InputReplaceAll(s, cx->app, cx->win, value);
}
inline void InputInsert(InputState* s, Ctx* cx, Str value) {
    InputInsert(s, cx->app, cx->win, value);
}
inline bool InputPerform(InputState* s, Ctx* cx, InputAction action,
                         bool shift = false, bool secondary = false) {
    return InputPerform(s, cx->app, cx->win, action, shift, secondary);
}

// Open a window whose root is a view entity, the WindowOpen + cx.new pair.
Window* WindowOpenView(App* app, Str title, int dipW, int dipH, EntityId root,
                       WinOpts opts);
int AppRunView(Str title, int dipW, int dipH, EntityId root, App* app,
               WinOpts opts);

// The view a window renders, typed.
template <typename T>
T* WindowRoot(Window* win) {
    return win ? (T*)EntityGet(win->app, win->root) : nullptr;
}

// Client size in DIPs; what onRender used to receive as WinSize.
WinSize WindowSize(Window* win);
// window.fully_visible_bounds: the layout viewport inset by the safe area
// and the keyboard, then intersected with the visual viewport. Desktop
// answers the whole window.
Bounds WindowFullyVisibleBounds(const Window* win);
// The platform sample WindowFullyVisibleBounds reads. A null window is
// ignored. Clearing the viewport restores the whole window.
void WindowSetVisualViewport(Window* win, Bounds bounds);
void WindowClearVisualViewport(Window* win);
void WindowSetInsets(Window* win, Edges safeArea, Edges ime);

// FrameTimingCollector::collect_unseen: copy the frames drawn since *cursor
// into `out` and advance the cursor. Frames dropped from the ring while the
// caller was away are skipped. Returns how many were written.
int WindowCollectFrames(Window* win, uint64_t* cursor, FrameTiming* out,
                        int max);

// Monotonic seconds since the first call. GPUI's `Instant`, which the FPS
// readouts need at a finer resolution than GetTickCount64's ~16 ms.
double TimeNow();

// The test platform's halves of the clock and the clipboard
// (gpui/test_app.h). While a test app is installed, time is its simulated
// clock and the clipboard is an in-memory one, the way Rust's TestPlatform
// keeps both; each platform's TimeNow and Clipboard* ask these first, and
// with no test app installed they answer false and the OS is asked as
// before.
bool TestPlatformNow(double* out);
bool TestPlatformClipboardWrite(Str text);
bool TestPlatformClipboardWritePaths(Str paths, bool cut);
bool TestPlatformClipboardRead(Arena* a, ClipboardItem* out);

App* AppNew();
void AppFree(App* app);
// The first of the app's windows that has not been closed, or null. A closed
// window stays in app->windows; this is the one to fall back on.
Window* AppFirstOpenWindow(App* app);

// Put UTF-8 text on the system clipboard.
void ClipboardSetText(Window* win, Str text);
// Put a PNG image on the system clipboard, replacing what is there. False
// where the platform can't (Windows and the web for now) or the bytes are
// empty.
bool ClipboardSetImage(Window* win, const uint8_t* png, int pngLen);
// Read every clipboard representation this port exposes in one snapshot.
// The returned views belong to `a`.
ClipboardItem ClipboardGetItem(Arena* a, Window* win);
// Take it back off. The result is arena-allocated and empty when the
// clipboard holds no text.
Str ClipboardGetText(Arena* a, Window* win);
// Files for a file manager to paste (no Rust twin): newline-separated UTF-8
// paths of existing files. `cut` asks the paster to move them: Preferred
// DropEffect on Windows, x-special/gnome-copied-files on Linux, a private
// type on macOS that only gpui apps read (Finder sees a copy). False where the
// platform can't (the web) or there are no paths.
bool ClipboardSetPaths(Window* win, Str paths, bool cut);
// Whether the clipboard holds files, without reading them or anything else.
bool ClipboardHasPaths(Window* win);
// Whether a supported image format is advertised, without fetching its bytes.
bool ClipboardHasImage(Window* win);
// Empty the clipboard, as a paste of cut files does once they moved.
void ClipboardClear(Window* win);
// cx.read_from_clipboard_async(): the real read, for a platform whose
// ClipboardGetItem cannot see the system clipboard outside a paste event —
// the web, where the read is a permission-gated promise. Starts it and
// returns true; `done` runs later on the main thread with what was read,
// empty when the read failed or was refused. Returns false, and never calls
// `done`, where ClipboardGetItem is already the real read.
using ClipboardReadFn = void (*)(void* data, App* app, Window* win,
                                 const ClipboardItem& item);
bool ClipboardReadAsync(Window* win, ClipboardReadFn done, void* data);

// macOS NSTextContent autofill metadata. The other platforms intentionally
// accept and ignore it, matching gpui-kit's cfg-gated implementation.
// An empty value clears the metadata.
#if GPUI_OS_WINDOWS || GPUI_OS_LINUX || GPUI_OS_WASM
inline void WindowSetTextContentType(Window* win, Str value) {
    (void)win, (void)value;
}
#else
void WindowSetTextContentType(Window* win, Str value);
#endif

// cx.open_url: hand a link to whatever the desktop opens links with. Rust's
// takes an `&str` and answers nothing, and so does this — a browser that
// refuses to start is not something a caller can do anything about.
void OpenUrl(Str url);
// cx.open_path: hand a filesystem path to whatever the desktop opens that
// kind of file with. The caller has already checked the grant and that the
// path exists. A desktop that refuses to start is not something a caller
// can do anything about.
void OpenPath(Str path);
// Asked first by OpenUrl and OpenPath: true keeps the link or path from being
// handed to the desktop (an app's test mode, which mustn't open a browser in
// front of whoever uses the computer). One hook; null removes it.
using OpenExternalHookFn = bool (*)(Str urlOrPath, bool isPath);
void SetOpenExternalHook(OpenExternalHookFn fn);
// what each platform's OpenUrl / OpenPath start with
bool OpenExternalHooked(Str urlOrPath, bool isPath);

// One file type of an open or save prompt: the name it is listed under and
// its patterns, ';'-separated ("*.pdf;*.xps", "*.*" for any). No Rust twin.
struct PathFilter {
    Str name = {};
    Str patterns = {};
};

// The file types a prompt offers. No Rust twin: Rust's prompts have none.
// `index` is the one shown first; `chosen`, when set, gets the one the user
// left selected, or -1 where the platform does not say (only Windows does).
struct PathFilters {
    const PathFilter* items = nullptr;
    int32_t count = 0;
    int32_t index = 0;
    int32_t* chosen = nullptr;
};

// PathPromptOptions: what the desktop's own open dialog may be pointed at.
struct PathPrompt {
    // Whether a file, a directory, or either may be chosen. Both false is a
    // dialog that can choose nothing, so it is read as `files`.
    bool files = true;
    bool directories = false;
    // Rust's `multiple`: several paths may be chosen; they come back one a
    // line.
    bool multiple = false;
    // The dialog's title. Rust calls it `prompt`.
    Str title = {};
    // Not in Rust: file types, the folder it opens in and the name it shows.
    PathFilters filters = {};
    Str directory = {};
    Str fileName = {};
};

// prompt_for_new_path(directory, suggested_name), plus what an application's
// Save As needs and Rust's has not: a title, file types and an extension
// added to a name typed without one ("pdf" or ".pdf").
struct NewPathPrompt {
    Str directory = {};
    Str suggestedName = {};
    Str title = {};
    PathFilters filters = {};
    Str defaultExt = {};
};

// cx.prompt_for_paths, with no task: the chosen path is returned in the temp
// arena (with `multiple`, the chosen paths separated by '\n'), or empty when
// the user cancelled, when the platform has no dialog of its own (wasm), or
// when the desktop has none to offer (a Linux session with neither zenity nor
// kdialog). Rust answers a `Task<Result<Option<Vec<PathBuf>>>>`; every caller
// here wants the answer where it asked, which is what the platform dialogs do
// anyway — they run their own loop until the user is done.
TempStr PromptForPathTemp(Window* win, const PathPrompt& opts);

// cx.prompt_for_new_path, with no task, answered like PromptForPathTemp: the
// path to save to, or empty when cancelled or there is no dialog (wasm, a
// Linux session with neither zenity nor kdialog). Windows is IFileSaveDialog,
// macOS NSSavePanel, Linux zenity --save or kdialog --getsavefilename.
TempStr PromptForNewPathTemp(Window* win, const NewPathPrompt& opts);

// ─── prompts (crates/gpui/src/window/prompts.rs, platform.rs) ───────────────

// What kind of prompt styling to show.
enum class PromptLevel : uint8_t {
    Info,
    Warning,
    Critical
};

// One answer a prompt offers. A Cancel button is what Escape (and closing
// the dialog) picks; a prompt without one cannot be dismissed that way.
struct PromptButton {
    enum class Kind : uint8_t {
        Ok,
        Cancel,
        Other
    };
    Kind kind = Kind::Other;
    Str label = {};

    static PromptButton New(Str label) { return {Kind::Other, label}; }
    static PromptButton Ok(Str label) { return {Kind::Ok, label}; }
    static PromptButton Cancel(Str label) { return {Kind::Cancel, label}; }
    // From<&str>: "ok" and "cancel", in any case, are the OK and Cancel
    // buttons labeled "OK" and "Cancel"; anything else is an Other.
    static PromptButton From(Str value);
    bool IsCancel() const { return kind == Kind::Cancel; }
};

// The answer: the index of the button picked. -1 when the prompt went away
// without one (a newer prompt replaced it, its window closed, the native
// dialog failed), which Rust's receiver sees as Canceled.
struct PromptResponse {
    int ix = -1;
};

// Not in Rust: native-dialog details its prompt has no parameter for.
struct PromptOptions {
    // The dialog's title bar (Windows). Empty: the level's name, as Rust.
    Str title = {};
    // The answer Enter picks (Windows, macOS). Rust's is the first.
    int defaultIx = 0;
    // Right-to-left dialog layout (Windows).
    bool rtl = false;
};

// window.prompt(level, message, detail, answers): a TaskDialog on Windows, a
// sheet NSAlert on macOS, elsewhere (and where the native one is missing)
// the fallback renderer drawn over the window. Returns at once; `onAnswer`
// runs later on the main thread with a PromptResponse, once. An empty
// `detail` is None. The strings are copied.
void WindowPrompt(Window* win, PromptLevel level, Str message, Str detail,
                  const PromptButton* answers, int n, Listener onAnswer,
                  const PromptOptions* opts = nullptr);
// window.has_active_prompt(): a fallback prompt is drawn in this window.
// Native dialogs do not count.
bool WindowHasActivePrompt(const Window* win);
// cx.set_prompt_builder(fallback_prompt_renderer) / reset_prompt_builder():
// always draw the fallback, even where a native dialog exists.
void AppSetFallbackPrompts(App* app, bool always);

// ─── drag out of the window (no Rust twin) ──────────────────────────────────

// What an OS drag started from the window carries. Borrowed for the call;
// WindowStartDragOut copies it. Any mix of the three payloads may be set.
struct DragOutData {
    // UTF-8 text: CF_UNICODETEXT, NSPasteboardTypeString.
    Str text = {};
    // An encoded image (PNG). A file manager makes it a file named
    // `imageName` ("image.png" when empty): a virtual file on Windows
    // (CFSTR_FILEDESCRIPTOR / CFSTR_FILECONTENTS), a file promise on macOS.
    const uint8_t* imageBytes = nullptr;
    int imageBytesLen = 0;
    Str imageName = {};
    // Newline-separated UTF-8 paths of existing files: CF_HDROP, file URLs.
    Str paths = {};
    // The picture under the pointer: the image scaled so its longer edge is
    // at most this many dips, on white, with a 1px border. 0 (or no image):
    // the OS's own drag feedback.
    float previewMaxEdge = 0;
    // Where the pointer holds the preview, as fractions of its size.
    float previewHotX = 0.5f;
    float previewHotY = 0.5f;
    // Effects offered besides copy: a target that moves the files reports
    // Moved, and the files are then gone from where they were.
    bool allowMove = false;
    bool allowLink = false;
};

// How the drag ended: the drop effect the target chose, or none.
enum class DragOutResult : uint8_t {
    Copied,
    Moved,
    Linked,
    Canceled,
    // No drag out on this platform, or another drag was in flight.
    Unsupported
};

struct DragOutEndEvent {
    DragOutResult result = DragOutResult::Canceled;
};

// Starts an OS drag out of the window, offering copy and what DragOutData
// allows, from a handler of the press or move that began it (the left button
// is down). Returns at once: Windows runs DoDragDrop from the main-thread
// queue, as it has a modal loop of its own; macOS begins an
// NSDraggingSession. `onEnd` runs once, later, with a DragOutEndEvent, unless
// the window closed first. The release that ends the drag goes to the drop
// target, so the window then sends itself the mouse up of the press. False
// (and Unsupported) when nothing can be dragged: an empty payload, another
// drag in flight, Linux, wasm, iOS, Android.
bool WindowStartDragOut(Window* win, const DragOutData& data,
                        Listener onEnd = {});
// Whether WindowStartDragOut can start one here: Windows, macOS and the
// test platform. An app asks before it lets a press become a drag out.
bool AppCanDragOut(App* app);

int AppRun(App* app);
Window* WindowOpen(App* app, Str title, int dipW, int dipH, WinOpts opts);
void AppSetTitle(Window* win, Str title);
void AppRequestAnim(Window* win, bool on);
// One more frame, rather than every frame. Safe to call from inside a
// render.
void WindowRequestAnimationFrame(Window* win);
// window.on_next_frame(): call `l` once, with a null event, when the next frame
// starts and before it is drawn. It draws nothing by itself: a listener that
// changed what is on screen calls Notify, and one that is still moving
// something asks again.
void WindowOnNextFrame(Window* win, Listener l);
void WindowRequestAnimationFrameAt(Window* win, double deadline);
void WindowRequestSceneAnimationFrameAt(Window* win, double deadline);
// invalidate_character_coordinates: the caret moved, so the next frame
// tells the platform where the IME panel goes. WindowFlushImeCoordinates
// runs the ones still waiting and answers how many, which is
// simulate_next_frame's count when the caret is the only thing that asked.
void WindowInvalidateCharacterCoordinates(Window* win);
int WindowFlushImeCoordinates(Window* win);
// window.request_virtual_keyboard: a user gesture asks the platform to
// show the soft keyboard for the focused field. Platforms without one
// ignore it. It does not move focus or the layout viewport.
void WindowRequestVirtualKeyboard(Window* win);
// window.rem_size / set_rem_size. Setting a new one lays the window out
// again; it is safe to call while the window renders, before its layout.
float WindowRemSize(const Window* win);
void WindowSetRemSize(Window* win, float size);
// rems(r) for a native component: `r` rems, in DIPs at the rem size of the
// window it is building for -- GPUI's 16 with no window. What Rust writes
// as p_4 or rems(1.) is Rems(cx, 1); what it writes as px(..) stays DIPs.
inline float Rems(const Ctx* cx, float r) {
    return r * WindowRemSize(cx ? cx->win : nullptr);
}
// text_size(px(n)) for a native element. Font sizes here are written at a
// 16 px rem and layout scales them by the window's rem (text_sm is
// rems(0.875)), so a size Rust gives in pixels is held at what that scaling
// turns back into `px`.
inline float FontPx(const Ctx* cx, float px) {
    return px * 16.f / WindowRemSize(cx ? cx->win : nullptr);
}
// window.request_autoscroll / take_autoscroll: ask an enclosing scroller to
// bring `bounds` into view, and, from the scroller, take the request if one
// is waiting. A request is in last frame's window coordinates here, since
// what asks reads where it was last painted.
void WindowRequestAutoscroll(Window* win, Bounds bounds);
bool WindowTakeAutoscroll(Window* win, Bounds* out);
// Keep a native child only while its element paints. An owner is notified
// once when the next completed frame omits its surface.
void WindowTrackPaintedNativeSurface(Window* win, Listener onOmitted,
                                     Listener onMouseDown = {});
// window.last_input_was_keyboard(): whether the last input was a key press
// rather than the pointer. What focus_visible reads, so a control focused
// by a click does not show the focus a Tab to it would.
bool WindowLastInputWasKeyboard(const Window* win);

// The element that had the focus in the last frame lost it and nothing took
// it: a frame removed the element, or the window was blurred. Its closest
// surviving ancestor that tracks focus is available to the window's
// focus-lost listener, if any.
struct FocusLostEvent {
    FocusHandle lost = {};
    FocusHandle restoreTarget = {};
};

// Collect focusable click targets from last paint for Tab cycling.
void FocusCollect(Window* win, El* root, FocusLostEvent* lost = nullptr);
void IdsCollect(El* root);
// The same fold over children an element built after IdsCollect ran — at
// prepaint, from its laid-out box — under the path it already has.
void IdsCollectChildren(El* e);
void AccessibilityCollect(El* root, Vec<AccessibilityNode>* out,
                          bool includePaths = false);

// Keep a window available to driver queries and capture while refusing its
// synthetic pointer, key and text input.
void DriverDenyInput(Window* win);
// Let adjacent controls retain their own focus border and share an outer
// ring painted above all the children of the group.
void PaintChildFocusRingsAbove(El* group);
// Whether controls should compute their accessibility-only labels this frame.
bool WindowAccessibilityActive(Window* win);
// Subscribe to live-region announcements, for hosts that deliver native
// accessibility events. The text is borrowed for the listener call. A new
// listener receives the current nonempty regions on the next frame.
void WindowOnAccessibilityAnnouncement(Window* win, Listener listener);
#if GPUI_OS_IOS
// A UIKit host can call this from its announcement listener on the UI thread.
void IosPostAccessibilityAnnouncement(const AccessibilityAnnouncement& event);
#endif
#if GPUI_OS_ANDROID
// Use this value when populating the provider's AccessibilityNodeInfo.
jint AndroidAccessibilityLiveRegion(AccessibilityLive priority);
// Send a change from the host View's virtual node on the UI thread.
// The host's AccessibilityNodeProvider must expose the supplied virtual ID
// with the new text and live region mode. The return value reports whether
// the ViewParent accepted the event. A Java exception remains pending.
bool AndroidPostAccessibilityAnnouncement(
    JNIEnv* env, jobject hostView, jint virtualId,
    const AccessibilityAnnouncement& event);
#endif
const AccessibilityNode* WindowAccessibilityNode(const Window* win,
                                                 uint32_t nodeId);
// Where node `nodeId` sits in `win->accessibility`; -1 when it is not
// there.
int WindowAccessibilityNodeIndex(const Window* win, uint32_t nodeId);
// The semantic focus reported to assistive technology. A widget may
// delegate it to an active descendant while keeping keyboard focus.
int WindowAccessibilityFocusIndex(const Window* win);
// A null string means the input does not expose its text. An exposed empty
// field still has a caret and supports text queries.
Str WindowAccessibilityTextValue(const AccessibilityNode& node);
// Whether the node has text, without asking a document source for it.
bool WindowAccessibilityHasText(const AccessibilityNode& node);
// A document source's parts; 0 when it has none.
int WindowAccessibilityPartCount(const AccessibilityNode& node);
Str WindowAccessibilityPartName(const AccessibilityNode& node, int part);
Str WindowAccessibilityPartText(const AccessibilityNode& node, int part);
bool WindowAccessibilityPartBounds(const AccessibilityNode& node, int part,
                                   Bounds* out);
bool WindowAccessibilityPartRange(const AccessibilityNode& node, int part,
                                  Selection* out);
bool WindowAccessibilityTextSelection(const AccessibilityNode& node,
                                      Selection* out);
bool WindowAccessibilitySetTextSelection(Window* win,
                                         const AccessibilityNode& node,
                                         Selection range,
                                         bool reversed = false);
int WindowAccessibilityTextCaret(const AccessibilityNode& node);
// Logical lines retain their newline, including CRLF. A final newline
// leaves an empty last line for a caret at the end of the document.
Selection AccessibilityTextLineAt(Str text, int offset);
bool AccessibilityTextLineRange(Str text, int row, Selection* out);
bool WindowAccessibilityTextRangeBounds(Window* win,
                                        const AccessibilityNode& node,
                                        Selection range, Bounds* out);
bool WindowAccessibilityPerform(Window* win, uint32_t nodeId,
                                AccessibilityAction action, Str value = {});
// RangeValue::SetValue needs an absolute numeric setter rather than a run
// of Increment actions. Only a live, enabled slider node accepts it.
bool WindowAccessibilitySetNumericValue(Window* win, uint32_t nodeId,
                                        float value, float* applied = nullptr);
int FocusNext(Window* win, int trapId, bool backward);
// The tab stop FocusNext would move to from `fromId`, without moving the
// focus or running anyone's blur; `fromId` when there is none.
int FocusNextFrom(const Window* win, int fromId, int trapId, bool backward);
// Move the focus. Everything that focuses goes through here, so the
// generation a keystroke is stamped with counts every move.
// FocusHandle — crates/gpui. In GPUI a focus handle is a refcounted key
// into the window's slotmap, made with `cx.focus_handle()`, owned by
// whatever holds the state, and attached to a box with
// `div().track_focus(&handle)`. It has nothing to do with the element's
// name: a state that wants focus asks for a handle and keeps it, and the
// element tree picks it up again each frame.
//
// The port used to derive a focus id from an element's name — sometimes
// with an arithmetic twist to keep it clear of that name's *click* id,
// which is what `HashClickId(id) * 31 + 1` in the popover was. A handle is
// that done properly. Handles are allocated below -1000 and hashed element
// ids are positive, so the two spaces cannot meet by construction; the
// window chrome keeps -1..-4.
//
// There is no refcount and nothing is given back: an int is cheap, and the
// state that owns the handle is what keeps it meaningful.

// cx.focus_handle().
FocusHandle FocusHandleNew(App* app);
FocusHandle FocusHandleNew(Ctx* cx);
// handle.is_focused(window) / handle.focus(window) / window.focused(cx).
bool FocusHandleIsFocused(const Window* win, FocusHandle h);
// handle.contains(&other, window): `inner` is `outer`, or an element
// tracking `inner` sat inside one tracking `outer` in the last collected
// frame (or in the trap it hosts).
bool FocusHandleContains(const Window* win, FocusHandle outer,
                         FocusHandle inner);
// contains_focused: the handle, or anything inside the box tracking it.
bool FocusHandleContainsFocused(const Window* win, FocusHandle h);
void FocusHandleFocus(Window* win, FocusHandle h);
FocusHandle WindowFocused(const Window* win);
// The restore half of `previous_focus_handle.take()`: focus it again if the
// frame still has somewhere to put it.
bool FocusHandleRestore(Window* win, FocusHandle h);
// FocusHandle::is_rendered: whether an element of the last collected frame
// tracks the handle.
bool FocusHandleIsRendered(const Window* win, FocusHandle h);
// cx.on_blur(&handle, window, listener): `handler` runs when `h` was the
// focused handle and the focus moves anywhere else, nowhere included. GPUI
// tests the last entry of the previous and current focus paths, which is
// the handle itself rather than anything inside it. The event is the handle
// that lost the focus. It runs inside WindowSetFocusId, after the move, so
// it sees where the focus went; GPUI runs it from the effect cycle after
// the move, which reads the same. A listener whose view has gone is swept.
Subscription WindowOnBlur(Window* win, FocusHandle h, Listener handler);
void WindowUnsubscribeBlur(Window* win, Subscription sub);

void WindowSetFocusId(Window* win, int id);
// window.focused(cx): which element has focus, or 0. What a widget stashes
// before it takes focus for itself.
int WindowFocusedId(const Window* win);
// FocusHandle::contains by id: see FocusHandleContains.
bool WindowFocusContains(const Window* win, int outer, int inner);
// FocusHandle::contains_focused: focus is on this element, inside its
// subtree, or inside the trap it hosts — which is also how a container that
// is not itself focusable asks whether what it opened still holds the
// focus.
bool WindowFocusWithin(const Window* win, int id);
// `previous.focus(window, cx)` on a handle a widget stashed. An element
// that is no longer on screen is a handle whose view has gone, which Rust
// treats as nothing to do; answers whether focus moved.
bool WindowRestoreFocus(Window* win, int id);
// Resolve the highest-precedence binding for `action` against the key
// contexts over an arbitrary focus handle in the previously collected
// frame. The handle need not be focused or a tab stop. Popup triggers use
// this to paint context-scoped shortcut hints on the first frame their menu
// opens. The answer is KeymapBindingForAction's.
int WindowBindingForActionAtFocus(Window* win, uint32_t action,
                                  FocusHandle focus, KeyChord* out,
                                  int cap = 1);
// The action a keystroke resolves to for whatever has focus, and the
// handlers it is then offered to. Answers true when one of them kept it —
// Rust's `dispatch_action` plus the `cx.propagate()` that decides how far
// it goes.
bool WindowDispatchKeyAction(Window* win, int vk, bool shift, bool ctrl,
                             bool alt, bool platform = false,
                             bool function = false);
// The action half on its own: the chord resolved against the contexts over
// the focused element, with no handler run. The matcher is stateful — a
// sequence half-finished is held on it — so a keystroke may only be
// resolved once, which is why the window does it here and hands the answer
// on rather than asking twice. `pending` comes back true when the chord
// began a sequence and belongs to nobody else.
uint32_t WindowResolveKeyAction(Window* win, int vk, bool shift, bool ctrl,
                                bool alt, bool platform, bool function,
                                int64_t* arg, bool* pending);
// Every binding the chord completes, innermost context first. `actions` and
// `args` receive up to `max` of them. The same action with the same payload
// is not repeated. `pending` comes back true when the chord only began a
// sequence, and the count is then 0.
int WindowResolveKeyActions(Window* win, int vk, bool shift, bool ctrl,
                            bool alt, bool platform, bool function,
                            uint32_t* actions, int64_t* args, int max,
                            bool* pending);
// Whether the shortcut modifier is down — `secondary-` in a binding spec:
// Command on macOS, Control everywhere else. The two are separate modifiers
// now, so the code that means "the copy chord" has to say which.
inline bool KeySecondary(bool ctrl, bool platform) {
    return PlatSecondaryIsCommand() ? platform : ctrl;
}
// The same, for an action already in hand rather than one a keystroke
// resolved to. `arg` is what the action carries.
bool WindowDispatchAction(Window* win, uint32_t action, int64_t arg = 0);
// Dispatch from an arbitrary rendered focus node rather than whichever node
// currently owns focus. Falls back to ordinary focused dispatch when the
// handle is absent from the last frame.
bool WindowDispatchActionAtFocus(Window* win, FocusHandle focus,
                                 uint32_t action, int64_t arg = 0);
// Test the focused dispatch path and the global action listeners.
bool WindowIsActionAvailable(Window* win, uint32_t action);
// An explicit focus handle must have been rendered in the last frame.
bool WindowIsActionAvailableIn(Window* win, uint32_t action, FocusHandle focus);
// The `El::OnKeyDown` handlers over the focused element, innermost first.
// Answers true when one of them stopped propagating.
bool WindowDispatchKeyEvent(Window* win, KeyEvent* ev);
// The `El::OnKeyUp` half of the same chain, run when the key comes back up.
bool WindowDispatchKeyUpEvent(Window* win, KeyEvent* ev);
// The `El::OnModifiersChanged` handlers over the focused element, innermost
// first. None of them can stop the others, as in GPUI.
void WindowDispatchModifiersChanged(Window* win,
                                    const ModifiersChangedEvent* ev);
// The `El::CaptureKeyDown` handlers over the focused element, outermost
// first, before the focused field or the keymap hears the key. Answers true
// when one of them stopped propagating.
bool WindowDispatchKeyCaptureEvent(Window* win, KeyEvent* ev);
// cx.on_action: a handler that belongs to the application rather than to
// any element. Tried after the focused element's chain has passed on the
// action, which is where Rust's App-level handlers sit too. A plain
// function pointer, since these are the framework's own and have no view to
// update.
using ActionFn = void (*)(Window* win, ActionEvent* ev);
void AppOnAction(uint32_t action, ActionFn fn);
void AppQuit(Window* win);
// cx.quit(): the application ends, not just this window. AppQuit closes the
// window it names and the loop ends when the last one has gone, which is
// the same thing while there is only one — a Quit row with two windows open
// is where the two part company.
void AppQuitAll(App* app);
void AppInvalidate(Window* win);
// cx.refresh_windows(): every window this app owns repaints. What a change
// with no one view behind it — the theme, the font size — asks for.
void AppRefreshWindows(App* app);
// The embedding host asks for an appearance change on the UI thread. Apps
// choose how to apply it; the browser platform has no theme dependency.
void AppSetHostThemeHandler(App* app, void (*handler)(App*, bool dark));
void AppHostSetTheme(App* app, bool dark);
// cx.on_open_urls: the platform asks the application to open URLs, a file
// as a file:// URL. On macOS that is Finder's Open With, `open -a` and a
// drop on the Dock icon. `urls` is borrowed for the call. Only macOS calls
// it.
using OpenUrlsFn = void (*)(App* app, const Str* urls, int n);
void AppOnOpenUrls(App* app, OpenUrlsFn fn);
// cx.window_appearance(). macOS and Windows answer; Linux and the web
// answer Light for now.
WindowAppearance AppWindowAppearance(App* app);
// cx.observe_window_appearance, for the whole app: called on the UI thread
// when the system switches between light and dark. One observer. Only macOS
// and Windows call it.
using WindowAppearanceFn = void (*)(App* app, WindowAppearance appearance);
void AppOnWindowAppearanceChanged(App* app, WindowAppearanceFn fn);
void AppOpenUrls(App* app, const Str* urls, int n);
// A teardown belonging to a layer above this one, run by AppFree once the
// windows are gone. The theme registry's arena is what asked for it: it
// lives in src/ui, which gpui cannot name, and a process-wide table has to
// be given back somewhere or every ASan run reports it. Registering the
// same function twice registers it once.
void AppOnShutdown(void (*fn)());
// window.window_decorations(): whether the frame around this window is ours
// to draw. Windows and the browser answer what the window was opened with;
// macOS keeps its own controls either way. X11 only *asks* for client-side
// decorations, and a window manager that keeps its own frame anyway is what
// makes this a question — a title bar that drew its own controls under one
// would stack a second close button on top of the manager's.
bool WindowClientDecorated(Window* win);

enum class WindowButton : uint8_t {
    Unset,
    Minimize,
    Maximize,
    Close
};
inline constexpr int kWindowButtonsPerSide = 3;

struct WindowButtonLayout {
    bool physicalSides = false;
    WindowButton left[kWindowButtonsPerSide] = {};
    WindowButton right[kWindowButtonsPerSide] = {
        WindowButton::Minimize, WindowButton::Maximize, WindowButton::Close};
};

struct WindowButtonSupport {
    bool minimize = true;
    bool maximize = true;
    bool Has(WindowButton button) const;
};

bool WindowButtonLayoutParse(Str specification, WindowButtonLayout* out);
#if GPUI_OS_LINUX
// Not in Rust, which reads the scale from the X server. Call before the first
// window opens; the defaults are 1, false, false.
// - `scale`: device pixels per DIP, 1 to 3.
// - `serverPixmap`: draw frames into an X server pixmap, not a client image.
// - `partialRedraw`: draw and present only what changed, and move the pixels
//   of a large opaque image that only scrolled.
#define GPUI_HAS_X11_OPTIONS 1
void SetX11Options(float scale, bool serverPixmap, bool partialRedraw);
// Restore a maximized window on X11. Repeated requests never toggle it off.
void WindowRequestMaximize(Window* win);
WindowButtonLayout WindowGetButtonLayout();
WindowButtonSupport WindowGetButtonSupport(Window* win);
#else
inline WindowButtonLayout WindowGetButtonLayout() {
    return {};
}
inline WindowButtonSupport WindowGetButtonSupport(Window*) {
    return {};
}
#endif

// ─── the application menu bar ────────────────────────────────────────────
//
// cx.set_menus(app_menus()). The menus of the application itself, as
// opposed to the ones an element opens: on macOS they are the bar at the
// top of the screen, which belongs to the front application and not to any
// of its windows. A row carries an action, the way Rust's
// `MenuItem::action` does, so choosing it runs the same handler the chord
// bound to it reaches. The shortcut beside the label is the binding of that
// action and argument, unless the row names a stroke of its own.
//
// Nothing else has a menu bar of its own to install into. The call is not
// conditional for that: an application says what its menus are once, and
// the platforms without one ignore it, which is where component::AppMenuBar
// comes in — the same menus drawn into the window.

// A row the OS menu bar provides and runs itself, with the OS's own shortcut
// (macOS: Hide ⌘H, Minimize ⌘M). Menus drawn into a window leave it out. An
// empty label takes the OS's.
enum class MenuRole : uint8_t {
    None,
    Services,
    Hide,
    HideOthers,
    ShowAll,
    Minimize,
    Zoom,
    BringAllToFront,
};

// gpui::MenuItem. A row with no label is a separator, and a row with rows
// under it opens onto them rather than doing anything itself.
struct MenuRow {
    Str label = {};
    // The action dispatched when the row is chosen, and what it carries.
    // Zero is a row that does nothing, which is what a separator, a submenu
    // and a placeholder row all are.
    uint32_t action = 0;
    int64_t arg = 0;
    bool separator = false;
    bool disabled = false;
    bool checked = false;
    const MenuRow* submenu = nullptr;
    int submenuN = 0;
    // A stroke ("cmd-q") shown beside the row. Null asks the keymap for the
    // chord bound to this action and argument.
    const char* stroke = nullptr;
    MenuRole role = MenuRole::None;
};

// gpui::Menu: one menu of the bar, which is a name and its rows.
struct MenuDef {
    Str name = {};
    const MenuRow* items = nullptr;
    int n = 0;
    // Menu::disabled: the whole menu greyed out in the OS menu bar.
    bool disabled = false;
};

// Whether the menus set below reach an OS menu bar. An application asks so
// it can decide whether to draw its own as well — which is what the story
// does, and what Rust decides with `cfg!(target_os = "macos")`.
bool AppHasMenuBar();
// Install these menus as the application's. Called again whenever a row's
// label or checked state changes, which is how the checked appearance and
// theme rows keep up; the platform replaces the bar wholesale.
void AppSetMenus(App* app, const MenuDef* menus, int n);
// Whether macOS adds its own Enter Full Screen row to a menu named View. An
// application with a full screen of its own turns it off. Call before
// AppSetMenus; ignored elsewhere.
void AppSetOsFullScreenMenuItem(bool shown);
// Show or hide the OS menu bar. macOS only; ignored everywhere else. Hiding
// it leaves the menus installed, so a shortcut still reaches its row.
void AppSetMenuBarVisible(bool visible);
// False: the application never brings itself to the front (macOS): its
// windows come on screen without taking the keyboard from the application
// in front, as for one a test drives while someone works. Call before
// AppNew. True by default; ignored elsewhere.
void AppSetActivates(bool activates);
bool AppActivates();
// What row `id` names, `id` being what a platform menu answers with. The
// numbering is the contract between the two halves — the selectable rows in
// preorder, from 1 — so it is worth being able to ask.
bool AppMenuRowForId(int id, uint32_t* action, int64_t* arg);
bool AppMenuRowForId(const App* app, int id, uint32_t* action, int64_t* arg);
// Drops the menu model owned by this App. AppFree calls it before globals
// are destroyed so the platform callback cannot retain a stale App pointer.
void AppMenuClear(App* app);

// window.activate_window() / cx.activate(true): bring this window forward
// and the application with it, restoring it if it was minimized. What a
// click on a system notification asks for.
void AppActivate(Window* win);

// ─── window frame and placement
// ─────────────────────────────────────────── Native windows on Windows,
// macOS and X11; elsewhere (one browser canvas, a host-owned mobile view)
// the getters answer empty and the rest do nothing.

// Window::bounds(): the outer frame, in screen units. Empty before the
// platform has made the window.
ScreenBounds WindowFrameBounds(Window* win);
// The client area, in the same coordinates.
ScreenBounds WindowContentBounds(Window* win);
// Moves and sizes the outer frame. Rust has only resize() for the content.
void WindowSetFrameBounds(Window* win, ScreenBounds outer);
// The outer frame a window opened with `opts` has around a client area of
// `content` (screen units), with the client at `content`'s place; frame
// metrics are those of the display `nearby` is on (the primary one for
// null).
ScreenBounds WindowFrameForContent(Window* nearby, const WinOpts& opts,
                                   ScreenBounds content);
// PlatformDisplay::bounds() and ::visible_bounds() (the work area, clear of
// the taskbar, dock and panels) of the display `win` is on; the primary
// display for null.
ScreenBounds WindowDisplayBounds(Window* win);
ScreenBounds WindowDisplayVisibleBounds(Window* win);
// Not in Rust: the window of `win`'s app on top at `pt`, a point of `win` in
// DIPs as mouse events give it (outside `win` too), and in `*out` that point
// in the found window's DIPs (on its frame, it is outside the client area).
// Null when what is there is not the app's: the desktop or another
// application's window. Where a drag released outside its window lands.
Window* WindowAtPoint(Window* win, Point pt, Point* out);
// Shows or hides the window without closing it. `activate` (WinOpts::focus)
// makes it the active window as it is shown. A Dialog takes its parent's
// input while shown and gives it back while hidden.
void WindowSetVisible(Window* win, bool visible, bool activate);
bool WindowIsVisible(Window* win);
// Makes `win` the active window when this application already has the
// active one, and does nothing otherwise: unlike AppActivate it never takes
// the focus from another application.
void WindowActivateInApp(Window* win);
// is_window_active, asked of the platform now rather than as last notified.
bool WindowIsActive(Window* win);
// WinOpts::parent after the window was opened. Floating and Dialog only.
void WindowSetParent(Window* win, Window* parent);
// WinOpts::minSize / maxSize after the window was opened.
void WindowSetMinSize(Window* win, Size content);
void WindowSetMaxSize(Window* win, Size content);
// False while a Dialog keeps the window from taking input.
bool WindowIsEnabled(Window* win);
// Draws the native caption light or dark whatever the system's setting
// (DWMWA_USE_IMMERSIVE_DARK_MODE, NSWindow.appearance, _GTK_THEME_VARIANT).
void WindowSetFrameAppearance(Window* win, FrameAppearance appearance);
// observe_window_bounds: called on every move or resize and when the user
// lets go of one. One observer per window; null removes it.
void WindowOnBoundsChanged(Window* win, WindowBoundsFn fn, void* data);
// observe_window_activation: called each time the platform says the window
// became or stopped being the active one.
void WindowOnActivationChanged(Window* win, WindowActivationFn fn, void* data);
// cx.on_window_closed: called as any window of the app goes, however it was
// closed (the close box, AppQuit, its owner being destroyed). One observer.
void AppOnWindowClosed(App* app, void (*fn)(void* data, Window* win),
                       void* data);
#if GPUI_OS_MAC
// Test support: sends a key down and up through AppKit's event path
// (NSApp sendEvent), as a real keystroke arrives. `macKeyCode` is a virtual
// key code; 0 types the letter a.
void WindowSendNativeKey(Window* win, int macKeyCode);
#endif
// window.scale_factor(): device pixels per DIP. The backing scale on macOS,
// devicePixelRatio in a browser, DPI / 96 on Windows; SetX11Options' scale on
// X11, 1 unless set.
float WindowScaleFactor(Window* win);
// Not in Rust: writes a PNG of `win` as the app drew it, read back from the
// app's own windows, so it needs no screen-recording permission. With
// `allWindows` the app's other visible windows are composed in where they
// are on screen. Answers "OK w=.. h=.. scale=.. windows=.. webviews=..
// pending=.." or "ERR <reason>"; pending=1 means webview snapshots are still
// coming and the file appears once they are drawn in (macOS).
#if GPUI_OS_WASM
inline TempStr WindowCapturePngTemp(Window* win, Str path, bool allWindows) {
    (void)win, (void)path, (void)allWindows;
    return StrL("ERR unsupported");
}
#else
TempStr WindowCapturePngTemp(Window* win, Str path, bool allWindows);
#endif
void AppMinimize(Window* win);
void AppToggleMaximize(Window* win);
// Enter or leave native fullscreen mode without changing application
// chrome.
void WindowSetFullScreen(Window* win, bool fullScreen);
// How solid the whole window is, frame and content alike: 100 is opaque,
// and anything under 20 is taken as 20 so a window cannot be made to
// vanish. Windows makes the window layered, macOS sets its alpha, X11 sets
// _NET_WM_WINDOW_OPACITY, which only a compositing window manager applies.
// A browser tab has no such thing.
void AppWindowSetOpacity(Window* win, int percent);
// The mouse acts on whatever is under the window, which still draws.
// Nothing in the window can be clicked while it is on, so the way back is a
// global hotkey or a timer, not a control in the window. Windows and macOS;
// X11 would need the shape extension and does nothing, nor does a browser
// tab.
void AppWindowSetClickThrough(Window* win, bool on);
// Whether the window was opened with WinOpts::transparent and the platform
// could honor it.
bool WindowIsTransparent(const Window* win);
// Hide or restore the pointer without changing the element-selected shape.
void WindowSetCursorVisible(Window* win, bool visible);
// Called for a window-manager close request. Returning false keeps the
// window open; AppQuit remains the unconditional programmatic close.
void WindowOnShouldClose(Window* win, WindowShouldCloseFn fn, void* data);
void AppClose(Window* win);
void AppDrag(Window* win);
bool AppIsMaximized(Window* win);
bool AppIsMinimized(Window* win);
} // namespace gpui

// The entry point every example implements. The platform half of the runtime
// provides wWinMain / main and calls this, so no example spells out either.
// Global scope, so an example that says `using namespace gpui;` can define it
// without qualifying the name.
int GpuiMain(int argc, char** argv);
#endif // GPUI_GPUI_GPUI_H_
