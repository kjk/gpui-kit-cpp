#include "ui/highlighter.h"
#include <math.h>
#include "ui/i18n.h"
#include "base/input.h"
#include "base/input_bracket_match.h"
#include "base/input_keys.h"
#include "base/input_rename.h"
#include "base/json.h"
#include "base/list.h"
#include "gpui/paint.h"
#include "gpui/platform.h"
#include "ui/button.h"
#include "ui/input.h"
#include "ui/live_region.h"
#include "ui/theme.h"
#include "ui/popover.h"
#include "ui/styled.h"
#include "ui/scroll.h"
#include "ui/text.h"
#include "ui/window_border.h"
#include "base/positioner.h"
#include "base/text_boundary.h"
#include "sys/clock.h"
#include "sys/executor.h"

namespace gpui {

namespace component {

// CompletionMenu and CodeActionMenu are retained entities in Rust. Their
// durable data already lives on InputState here; this small keyed entity is
// the listener owner that gives the frame rows the same pointer behavior.
struct InputMenuViewState {
    InputState* input = nullptr;
    Selection popoverRange = {-1, -1};
    float popoverScroll = 0;
    El* popoverScrollArea = nullptr;

    static void PopoverScroll(InputMenuViewState* self, Ctx* cx,
                              const ScrollEvent* event) {
        self->popoverScroll = event->offsetY;
        Notify(cx);
    }

    static void PopoverWheel(InputMenuViewState* self, Ctx* cx,
                             const ScrollWheelEvent* event) {
        // The runtime offers wheels to the input under the pointer before
        // normal scrollers. Consume the gesture here, including at the ends.
        const_cast<ScrollWheelEvent*>(event)->propagate = false;
        El* area = self->popoverScrollArea;
        if (!area) return;
        float end = std::max(0.f, area->contentH - area->h);
        self->popoverScroll = ClampF(
            self->popoverScroll - WheelPixels(*event, area->w, area->h).y, 0.f,
            end);
        Notify(cx);
    }

    static void RenameKey(InputMenuViewState* self, Ctx*,
                          const KeyEvent* event) {
        if (!event->down) return;
        if (event->vk == KeyEscape) {
            InputCloseRename(self->input);
        } else if (event->vk != KeyReturn) {
            return;
        }
        const_cast<KeyEvent*>(event)->propagate = false;
    }

    // The popover's buttons act on the editor without taking focus from the
    // call being typed.
    static void KeepEditorFocus(InputMenuViewState*, Ctx* cx,
                                const MouseDownEvent*) {
        WindowPreventDefault(cx);
    }

    // dispatch_signature_help_action: the buttons share the keyboard actions.
    static void SwitchSignature(InputMenuViewState* self, Ctx* cx,
                                const ClickEvent*, int64_t action) {
        if (!self->input || !cx->win) return;
        WindowDispatchActionAtFocus(cx->win, self->input->focus,
                                    (uint32_t)action);
    }

    static void CompletionClick(InputMenuViewState* self, Ctx* cx,
                                const ClickEvent*, int64_t ix) {
        if (!self || !self->input || ix < 0 ||
            ix >= len(self->input->completion.items)) {
            return;
        }
        self->input->completion.selected = (int)ix;
        InputAcceptCompletion(self->input, cx->app, cx->win);
        Notify(cx);
    }

    static void CompletionHover(InputMenuViewState* self, Ctx* cx,
                                const HoverEvent* event, int64_t ix) {
        if (!self || !self->input || !event || !event->hovered || ix < 0 ||
            ix >= len(self->input->completion.items) ||
            self->input->completion.selected == ix) {
            return;
        }
        self->input->completion.selected = (int)ix;
        Notify(cx);
    }

    static void CompletionOutside(InputMenuViewState* self, Ctx* cx,
                                  const MouseDownEvent*) {
        if (!self || !self->input) return;
        InputDismissCompletion(self->input);
        Notify(cx);
    }

    static void CodeActionClick(InputMenuViewState* self, Ctx* cx,
                                const ClickEvent*, int64_t ix) {
        if (!self || !self->input || ix < 0 ||
            ix >= len(self->input->codeActions.items) ||
            self->input->codeActions.items[(int)ix].disabled) {
            return;
        }
        self->input->codeActions.selected = (int)ix;
        InputPerformCodeAction(self->input, cx->app, cx->win);
        Notify(cx);
    }

    static void CodeActionHover(InputMenuViewState* self, Ctx* cx,
                                const HoverEvent* event, int64_t ix) {
        if (!self || !self->input || !event || !event->hovered || ix < 0 ||
            ix >= len(self->input->codeActions.items) ||
            self->input->codeActions.items[(int)ix].disabled ||
            self->input->codeActions.selected == ix) {
            return;
        }
        self->input->codeActions.selected = (int)ix;
        Notify(cx);
    }

    static void CodeActionOutside(InputMenuViewState* self, Ctx* cx,
                                  const MouseDownEvent*) {
        if (!self || !self->input) return;
        InputDismissCodeActions(self->input);
        Notify(cx);
    }

    static void PopoverOutside(InputMenuViewState* self, Ctx* cx,
                               const MouseDownEvent* event) {
        if (!self || !self->input) return;
        // The overlay sees the press before the editor. Keep the armed
        // definition available for the same secondary click.
        Modifiers modifiers =
            event ? WindowPointerModifiers(cx->win, event->modifiers)
                  : Modifiers{};
        if (!modifiers.Secondary() || modifiers.alt) {
            InputClearHoverDefinition(self->input);
        }
        InputDismissHover(self->input);
        self->input->hoverDiagnostic = -1;
        self->input->popoverBounds = {};
        Notify(cx);
    }
};

static Entity<InputMenuViewState> InputMenuView(Ctx* cx, InputState* input,
                                                const char* kind) {
    Entity<InputMenuViewState> entity = ElementStateEntity<InputMenuViewState>(
        cx, fmt("%s-%p", Str(kind), (void*)input),
        StrL("gpui::component::InputMenuViewState"));
    if (InputMenuViewState* state = entity.Get(cx)) state->input = input;
    return entity;
}

Highlighter* Highlighter::New(Ctx* cx, InputState* state) {
    return New(cx, StrL("editor"), state);
}
Highlighter* Highlighter::New(Ctx* cx, Str id, InputState* state) {
    Arena* a = cx->a;
    Highlighter* h = ArenaNew<Highlighter>(a);
    h->a = a;
    h->cx = cx;
    h->id = id;
    h->state = state;
    return h;
}
Highlighter* Highlighter::H(float v) {
    h = v;
    return this;
}
Highlighter* Highlighter::Font(float px) {
    fontSize = px;
    return this;
}
Highlighter* Highlighter::FontFamily(Str family) {
    fontFamily = family;
    return this;
}
Highlighter* Highlighter::Language(Str name) {
    lang = SyntaxLangFor(name);
    return this;
}
Highlighter* Highlighter::Decorations(const TextSpan* runs, int n) {
    decorations = runs;
    nDecorations = n;
    return this;
}
Highlighter* Highlighter::ActiveLine(bool v) {
    activeLine = v;
    return this;
}
Highlighter* Highlighter::IndentGuides(bool v) {
    indentGuides = v;
    return this;
}

CompletionMenu* CompletionMenu::New(Ctx* cx, InputState* editor) {
    CompletionMenu* menu = ArenaNew<CompletionMenu>(cx->a);
    menu->a = cx->a;
    menu->cx = cx;
    menu->editor = editor;
    return menu;
}

CompletionMenu* CompletionMenu::UpdateQuery(int startOffset, Str value) {
    query = value;
    // A provider can replace the menu without an intervening closed frame.
    // The new query supplies its own replacement range.
    if (editor) {
        editor->completion.triggerStart = startOffset;
    }
    return this;
}

CompletionMenu* CompletionMenu::Show(int offset, const CompletionItem* items,
                                     int n) {
    if (editor) {
        int start = editor->completion.triggerStart >= 0
                        ? editor->completion.triggerStart
                        : offset;
        InputPresentCompletionItems(editor, start, query, items, n);
        editor->completion.offset = offset;
        if (cx->win) AppInvalidate(cx->win);
    }
    return this;
}

void CompletionMenu::Hide() {
    InputDismissCompletion(editor);
    if (cx && cx->win) AppInvalidate(cx->win);
}

bool CompletionMenu::HandleAction(InputAction action) {
    return editor && InputCompletionAction(editor, cx->app, cx->win, action);
}

// caret_popup_anchor. caretWinX/Y are window coordinates, and caretWinY is
// already the bottom of the glyph (PublishCaretGeometry). Rust's cursor
// origin is the top in scroll space, so it adds scroll_offset.y and the
// line height; adding them again here would lift the menu by a screen.
static constexpr float kCaretMenuGap = 4.f;

static float CaretPopupX(const InputState* s) {
    if (!s) return 0;
    return s->caretWinX > 0 ? s->caretWinX - kCaretMenuGap : s->inputBounds.x;
}

static float CaretPopupLineHeight(const InputState* s) {
    return s->lastLineH > 0 ? s->lastLineH : 20.f;
}

static float CaretPopupY(const InputState* s) {
    if (!s) return 0;
    float bottom = s->caretWinY > 0
                       ? s->caretWinY
                       : s->inputBounds.y + CaretPopupLineHeight(s);
    return bottom + kCaretMenuGap;
}

// fit_popup_origin. Width rules still narrow toward the space right of the
// caret, down to 120; this only covers the leftover past the right edge.
static float FitCaretPopupX(float anchorX, float popupW, Bounds room) {
    if (room.w <= 0 || popupW <= 0) return anchorX;
    float x = anchorX;
    float limit = room.Right() - popupW;
    if (x > limit) x = limit;
    if (x < room.x) x = room.x;
    return x;
}

static float FitCaretPopupY(const InputState* s, float below, float popupH,
                            Bounds room) {
    if (room.h <= 0) return below;
    float bottomAbove = below - CaretPopupLineHeight(s) - 2.f * kCaretMenuGap;
    float spaceBelow = room.Bottom() - below;
    float spaceAbove = bottomAbove - room.y;
    if (popupH <= spaceBelow || spaceAbove <= spaceBelow) return below;
    return std::max(bottomAbove - popupH, room.y);
}

// The part of the window an editor popup may be placed in: the visible frame,
// without the shadow around it.
static Bounds PopupRoom(Ctx* cx, PaintCtx* ctx) {
    if (cx && cx->win) return WindowVisibleFrame(cx->win);
    return ctx ? Bounds{0, 0, ctx->viewW, ctx->viewH} : Bounds{};
}

// fit_popup_origin_above: the sides swapped. The popup goes above the caret's
// line, and below it only when it does not fit above and there is more room
// below.
static float FitCaretPopupAboveY(const InputState* s, float below, float popupH,
                                 Bounds room) {
    float bottomAbove = below - CaretPopupLineHeight(s) - 2.f * kCaretMenuGap;
    float spaceBelow = room.Bottom() - below;
    float spaceAbove = bottomAbove - room.y;
    if (popupH <= spaceAbove || spaceBelow <= spaceAbove) {
        return std::max(bottomAbove - popupH, room.y);
    }
    return below;
}

static float PopupWindowW(Ctx* cx, PaintCtx* ctx) {
    if (ctx && ctx->viewW > 0) return ctx->viewW;
    if (cx && cx->win) return WindowSize(cx->win).dipW;
    return 0;
}

struct MenuWidth {
    float maxW = 0;
    bool vertical = false;
};

// completion_menu max_width / vertical_layout, from the anchor's window x.
static MenuWidth CompletionWidth(float x, float configuredMax, float windowW) {
    MenuWidth w;
    w.maxW = configuredMax;
    if (windowW > 0 && windowW - x < w.maxW) w.maxW = windowW - x;
    if (w.maxW < 120.f) w.maxW = 120.f;
    const float gap = 4.f;
    w.vertical =
        windowW > 0 && x + configuredMax + gap + configuredMax + gap > windowW;
    return w;
}

static float CodeActionWidth(float x, float right) {
    float maxW = right > x ? right - x : 120.f;
    if (maxW > 320.f) maxW = 320.f;
    if (maxW < 120.f) maxW = 120.f;
    return maxW;
}

// What the menu was built against. prepaint re-reads the caret write-back
// published and either slides this tree or rebuilds it when the width
// decision changed. CaretAnchoredPopup in caret_anchored.rs.
// app/win/path are copied while the render Ctx is alive. prepaint runs from
// write-back, after EntityRender has returned, so the Ctx* the menu stored
// is a dead stack slot.
struct CaretMenuAnchor {
    CompletionMenu* completion = nullptr;
    CodeActionMenu* codeAction = nullptr;
    App* app = nullptr;
    Window* win = nullptr;
    uint32_t path = 0;
    float maxW = 0;
    bool vertical = false;
};

static void AnchorFromCtx(CaretMenuAnchor* anchor, Ctx* cx) {
    if (!anchor || !cx) return;
    anchor->app = cx->app;
    anchor->win = cx->win;
    anchor->path = cx->path;
}

static void ShiftMenu(El* e, float dx, float dy) {
    if (!e || (dx == 0.f && dy == 0.f)) return;
    e->x += dx;
    e->y += dy;
    for (El* c = e->first; c; c = c->next) {
        ShiftMenu(c, dx, dy);
    }
}

static El* CompletionMenuContent(CompletionMenu* self, Ctx* cx, float maxW,
                                 bool vertical);
static El* CodeActionMenuContent(CodeActionMenu* self, Ctx* cx, float maxW);

// Signature help goes above the caret's line, so it leaves the room below to
// a completion menu opened beside it. Its width does not follow the caret.
static void PlaceSignatureHelp(PaintCtx* ctx, El* e, void* user) {
    auto* state = (InputState*)user;
    if (!ctx || !e || !state) return;
    Ctx frame = {};
    frame.win = ctx->window;
    Bounds room = PopupRoom(&frame, ctx);
    ShiftMenu(
        e, FitCaretPopupX(CaretPopupX(state), e->w, room) - e->x,
        FitCaretPopupAboveY(state, CaretPopupY(state), e->h, room) - e->y);
}

static void PlaceCaretMenu(PaintCtx* ctx, El* e, void* user) {
    auto* anchor = (CaretMenuAnchor*)user;
    if (!anchor || !e) return;
    InputState* state = anchor->completion   ? anchor->completion->editor
                        : anchor->codeAction ? anchor->codeAction->state
                                             : nullptr;
    if (!state) return;
    float x = CaretPopupX(state);
    float y = CaretPopupY(state);
    // The render Ctx is gone. This one lives for the rebuild below.
    Ctx frame = {};
    frame.app = anchor->app ? anchor->app : (ctx ? ctx->app : nullptr);
    frame.win = anchor->win ? anchor->win : (ctx ? ctx->window : nullptr);
    frame.a = e->arena;
    frame.path = anchor->path;
    Ctx* cx = &frame;
    float windowW = PopupWindowW(cx, ctx);
    Bounds room = PopupRoom(cx, ctx);
    bool rebuild = false;
    float maxW = anchor->maxW;
    bool vertical = anchor->vertical;
    if (anchor->completion) {
        MenuWidth now = CompletionWidth(x, state->completionMenuMaxW, windowW);
        rebuild = now.maxW != anchor->maxW || now.vertical != anchor->vertical;
        maxW = now.maxW;
        vertical = now.vertical;
    } else {
        float now = CodeActionWidth(x, room.Right());
        rebuild = now != anchor->maxW;
        maxW = now;
    }
    if (!rebuild) {
        float popupW = e->w > 0 ? e->w : (e->first ? e->first->w : 0);
        ShiftMenu(e, FitCaretPopupX(x, popupW, room) - e->x,
                  FitCaretPopupY(state, y, e->h, room) - e->y);
        return;
    }
    // The width the list was given no longer matches this caret. Build the
    // content the way the deferred prepaint does and lay that child out;
    // laying the wrapper out from its own prepaint would re-enter it.
    e->first = nullptr;
    e->last = nullptr;
    El* content =
        anchor->completion
            ? CompletionMenuContent(anchor->completion, cx, maxW, vertical)
            : CodeActionMenuContent(anchor->codeAction, cx, maxW);
    if (!content) return;
    LayoutEl(ctx, content, x, y, 0, 0, e->laidFont, e->style.color);
    e->Child(content);
    e->x = x;
    e->y = y;
    e->w = content->w;
    e->h = content->h;
    ShiftMenu(e, FitCaretPopupX(x, e->w, room) - e->x,
              FitCaretPopupY(state, y, e->h, room) - e->y);
    IdsCollectChildren(e);
}

El* CompletionMenu::IntoEl() {
    if (!editor || !editor->completion.open ||
        len(editor->completion.items) <= 0) {
        return nullptr;
    }
    float x = CaretPopupX(editor);
    float y = CaretPopupY(editor);
    float windowW = PopupWindowW(cx, nullptr);
    MenuWidth width = CompletionWidth(x, editor->completionMenuMaxW, windowW);
    Entity<InputMenuViewState> view =
        InputMenuView(cx, editor, "completion-menu");
    El* content = CompletionMenuContent(this, cx, width.maxW, width.vertical);
    auto* anchor = ArenaNew<CaretMenuAnchor>(a);
    anchor->completion = this;
    anchor->maxW = width.maxW;
    anchor->vertical = width.vertical;
    AnchorFromCtx(anchor, cx);
    El* root = Div(a)
                   ->Fixed()
                   ->Left(x)
                   ->Top(y)
                   ->PathClick(StrL("completion-menu"))
                   ->OnMouseDownOut(
                       ListenTo(view, &InputMenuViewState::CompletionOutside))
                   ->Child(content);
    root->customUser = anchor;
    root->prePaint = &PlaceCaretMenu;
    return root;
}

static El* CompletionMenuContent(CompletionMenu* self, Ctx* cx, float maxW,
                                 bool vertical) {
    if (!self || !self->editor || !cx) return nullptr;
    Arena* a = self->a;
    InputState* editor = self->editor;
    const Theme& theme = ThemeNow(cx->app);
    float configuredMax = editor->completionMenuMaxW;
    const float gap = 4.f;
    Entity<InputMenuViewState> view =
        InputMenuView(cx, editor, "completion-menu");

    El* list =
        PopoverSurface(cx,
                       // editor_popover is p_1 and text_xs. The completion menu
                       // overrides that to text_sm, and pb_0p5 because each row
                       // already carries the inter-item gap (mb_0p5).
                       Div(a)
                           ->FlexCol()
                           ->MinW(120)
                           ->MaxW(maxW)
                           ->MaxH(240)
                           ->ClipY()
                           ->Font(14)
                           ->PadT(Rems(cx, 0.25f))
                           ->PadL(Rems(cx, 0.25f))
                           ->PadR(Rems(cx, 0.25f))
                           ->PadB(Rems(cx, 0.125f)));
    CompletionHighlightFn highlight = editor->completionHighlight.fn
                                          ? editor->completionHighlight.fn
                                          : HighlightPrefix;
    void* highlightData = editor->completionHighlight.data;
    for (int i = 0; i < len(editor->completion.items); i++) {
        const CompletionItem& item = editor->completion.items[i];
        bool selected = i == editor->completion.selected;
        // MenuItemElement: text_sm, py_0, px_2, h(rems(26/16)), mb_0p5,
        // rounded(theme.radius). Hover and the selected row share the
        // accent fill. The label's match is theme.blue.
        El* row = Div(a)
                      ->FlexRow()
                      ->W(kFill)
                      ->H(Rems(cx, 26.f / 16.f))
                      ->PadX(Rems(cx, 0.5f))
                      ->PadY(0)
                      ->MarginB(Rems(cx, 0.125f))
                      ->ItemsCenter()
                      ->Radius(component::ConcentricRadius(theme.radius,
                                                           Rems(cx, 0.25f)))
                      ->Font(14)
                      ->AriaLabel(item.label)
                      ->HoverBg(theme.tokens.accent)
                      ->HoverFg(theme.accentFg)
                      ->OnClick(ListenTo(
                          view, &InputMenuViewState::CompletionClick, i))
                      ->OnHover(ListenTo(
                          view, &InputMenuViewState::CompletionHover, i));
        if (selected) {
            row->Bg(theme.tokens.accent)->Fg(theme.accentFg);
        }
        El* inner = Div(a)
                        ->FlexRow()
                        ->W(kFill)
                        ->Gap(Rems(cx, 0.75f))
                        ->ItemsCenter()
                        ->JustifyBetween();
        El* label = TextEl(a, item.label)->LineHeight(1.f);
        int nRaw = highlight(highlightData, editor->completion.query, &item,
                             nullptr, 0);
        if (nRaw > 0) {
            ByteRange* raw =
                (ByteRange*)Alloc(a, nRaw * (int)sizeof(ByteRange));
            if (raw) {
                highlight(highlightData, editor->completion.query, &item, raw,
                          nRaw);
                int nKept =
                    RetainHighlightRanges(item.label, raw, nRaw, nullptr, 0);
                if (nKept > 0) {
                    ByteRange* kept =
                        (ByteRange*)Alloc(a, nKept * (int)sizeof(ByteRange));
                    TextSpan* spans =
                        (TextSpan*)Alloc(a, nKept * (int)sizeof(TextSpan));
                    if (kept && spans) {
                        RetainHighlightRanges(item.label, raw, nRaw, kept,
                                              nKept);
                        for (int s = 0; s < nKept; s++) {
                            spans[s].lo = kept[s].start;
                            spans[s].hi = kept[s].end;
                            spans[s].color = theme.blue;
                            spans[s].bg = Rgba{0, 0, 0, 0};
                            spans[s].underline = false;
                            spans[s].wavy = false;
                        }
                        label->Spans(spans, nKept);
                    }
                }
            }
        }
        if (item.deprecated) {
            label->Strikethrough();
        }
        inner->Child(label);
        if (len(item.detail) > 0) {
            El* detail = TextEl(a, item.detail)
                             ->LineHeight(1.f)
                             ->Italic()
                             ->Fg(selected ? theme.accentFg : theme.mutedFg);
            if (item.deprecated) {
                detail->Strikethrough();
            }
            inner->Child(detail);
        }
        row->Child(inner);
        list->Child(row);
    }
    El* menu = Div(a)->Gap(gap)->ItemsStart()->Child(list);
    vertical ? menu->FlexCol() : menu->FlexRow();

    Str documentation = InputCompletionDocumentation(editor);
    if (len(documentation) > 0) {
        if (vertical) {
            for (int i = 0; i < len(documentation); i++) {
                if (documentation.s[i] == '\n') {
                    documentation = Str(documentation.s, i);
                    break;
                }
            }
        }
        TextViewStyle textStyle = TextViewStyle::Default();
        textStyle.WithParagraphGap(Rems(cx, 0.5f)); // rems(0.5)
        menu->Child(PopoverSurface(cx,
                                   // editor_popover's p_1 under px_2.
                                   Div(a)
                                       ->W(configuredMax)
                                       ->MaxH(240)
                                       ->ClipY()
                                       ->PadX(Rems(cx, 0.5f))
                                       ->PadY(Rems(cx, 0.25f)))
                        ->Child(TextView::New(cx, documentation)
                                    ->Font(14)
                                    ->Style(textStyle)
                                    ->Selectable()
                                    ->IntoEl()));
    }
    return menu;
}

CodeActionMenu* CodeActionMenu::New(Ctx* cx, InputState* state) {
    CodeActionMenu* menu = ArenaNew<CodeActionMenu>(cx->a);
    menu->a = cx->a;
    menu->cx = cx;
    menu->state = state;
    return menu;
}

CodeActionMenu* CodeActionMenu::Show(int offset, const CodeActionItem* items,
                                     int n) {
    (void)offset;
    InputPresentCodeActions(state, items, n);
    if (cx->win) AppInvalidate(cx->win);
    return this;
}

void CodeActionMenu::Hide() {
    InputDismissCodeActions(state);
    if (cx && cx->win) AppInvalidate(cx->win);
}

bool CodeActionMenu::HandleAction(InputAction action) {
    return state && InputCodeActionAction(state, cx->app, cx->win, action);
}

El* CodeActionMenu::IntoEl() {
    if (!state || !state->codeActions.open ||
        len(state->codeActions.items) <= 0)
        return nullptr;
    float x = CaretPopupX(state);
    float y = CaretPopupY(state);
    float right = PopupRoom(cx, nullptr).Right();
    if (right <= 0) right = 320.f;
    float maxW = CodeActionWidth(x, right);
    Entity<InputMenuViewState> view =
        InputMenuView(cx, state, "code-action-menu");
    El* content = CodeActionMenuContent(this, cx, maxW);
    auto* anchor = ArenaNew<CaretMenuAnchor>(a);
    anchor->codeAction = this;
    anchor->maxW = maxW;
    AnchorFromCtx(anchor, cx);
    El* root = Div(a)
                   ->Fixed()
                   ->Left(x)
                   ->Top(y)
                   ->PathClick(StrL("code-action-menu"))
                   ->OnMouseDownOut(
                       ListenTo(view, &InputMenuViewState::CodeActionOutside))
                   ->Child(content);
    root->customUser = anchor;
    root->prePaint = &PlaceCaretMenu;
    return root;
}

static El* CodeActionMenuContent(CodeActionMenu* self, Ctx* cx, float maxW) {
    if (!self || !self->state || !cx) return nullptr;
    Arena* a = self->a;
    InputState* state = self->state;
    const Theme& theme = ThemeNow(cx->app);
    El* list = PopoverSurface(
        cx,
        // editor_popover: p_1.
        Div(a)->FlexCol()->MinW(120)->MaxW(maxW)->MaxH(480)->ClipY()->Pad(
            Rems(cx, 0.25f)));
    Entity<InputMenuViewState> view =
        InputMenuView(cx, state, "code-action-menu");
    for (int i = 0; i < len(state->codeActions.items); i++) {
        const CodeActionItem& item = state->codeActions.items[i];
        bool selected = i == state->codeActions.selected && !item.disabled;
        El* row = Div(a)
                      ->FlexRow()
                      ->W(kFill)
                      // gap_2 / p_1
                      ->Gap(Rems(cx, 0.5f))
                      ->Pad(Rems(cx, 0.25f))
                      ->ItemsCenter()
                      ->Radius(theme.radius * 0.5f)
                      ->Font(12)
                      ->AriaDisabled(item.disabled)
                      ->OnClick(ListenTo(
                          view, &InputMenuViewState::CodeActionClick, i))
                      ->OnHover(ListenTo(
                          view, &InputMenuViewState::CodeActionHover, i));
        if (item.disabled) {
            row->Fg(theme.mutedFg);
        } else {
            row->HoverBg(BackgroundOpacity(theme.tokens.accent, 0.8f));
        }
        if (selected) row->Bg(theme.tokens.accent)->Fg(theme.accentFg);
        row->Child(TextEl(a, item.title)->LineHeight(1.f));
        // LSP keeps an action that cannot be performed now in the list, with
        // the reason, so the user sees why it is not available.
        if (item.disabled) {
            row->Child(
                TextEl(a, item.disabledReason)->LineHeight(1.f)->Italic());
        }
        list->Child(row);
    }
    return list;
}

DiagnosticPopover* DiagnosticPopover::New(Ctx* cx, InputState* state,
                                          int diagnostic) {
    DiagnosticPopover* popover = ArenaNew<DiagnosticPopover>(cx->a);
    popover->a = cx->a;
    popover->cx = cx;
    popover->state = state;
    popover->diagnostic = diagnostic;
    return popover;
}

// render_markdown's style.
static TextViewStyle PopoverMarkdownStyle(Ctx* cx) {
    TextViewStyle style = TextViewStyle::Default();
    style.WithParagraphGap(Rems(cx, 0.5f));
    Style code;
    code.hasBg = true;
    code.bg = ThemeNow(cx->app).transparent;
    code.fontSize = 12;
    style.WithCodeBlock(code, StyleFieldBg | StyleFieldPad | StyleFieldBorder |
                                  StyleFieldRadius | StyleFieldFontSize);
    return style;
}

// The markdown body both the popover and its width measurement show.
static El* HoverPopoverDocument(Ctx* cx, Str markdown, TextViewStyle style) {
    return TextView::New(cx, markdown)
        ->Font(14)
        ->Style(style)
        ->CodeBlockActions([](Ctx*, void*, Str, Str) -> El* { return nullptr; })
        ->Link([](TextViewLink* link, const App*, void*) {
            return StrFind(link->url, StrL("https://")) == 0 ||
                   StrFind(link->url, StrL("http://")) == 0;
        })
        ->Selectable()
        ->IntoEl();
}

// An editor popover over its trigger: dismissed by a press outside it, and
// placed above the trigger's bounds — or above the hovered point when the
// trigger was not laid out — start-aligned, 8 px off.
static El* PlaceEditorPopover(Ctx* cx, InputState* input, El* surface,
                              const char* kind, Selection range, Str markdown,
                              float hoverX, float hoverY) {
    Entity<InputMenuViewState> view = InputMenuView(cx, input, kind);
    InputMenuViewState* state = view.Get(cx);
    if (!state) return nullptr;
    if (state->popoverRange.start != range.start || state->popoverRange
                                                            .end != range.end) {
        state->popoverRange = range;
        state->popoverScroll = 0;
    }
    Bounds trigger = input->popoverTriggerBounds;
    if (trigger.w <= 0 || trigger.h <= 0) {
        trigger = {hoverX, hoverY, 1, 1};
    }
    float inset = Rems(cx, 0.5f);
    Bounds room =
        cx->win ? WindowVisibleFrame(cx->win) : Bounds{0, 0, 512, 320};
    float maxWidth = std::min(Rems(cx, 32), std::max(0.f, room.w - 2 * inset));
    float top = std::max(0.f, trigger.y - room.y - inset);
    float bottom = std::max(0.f, room.Bottom() - trigger.Bottom() - inset);
    float height = std::min(Rems(cx, 20), std::max(top, bottom));
    const Theme& theme = ThemeNow(cx->app);
    TextViewStyle style = PopoverMarkdownStyle(cx);
    // A short hover shrinks to its text. Long markdown still wraps at the
    // readable width. The probe is the padded body at max-content, measured
    // once; the popover then lays out at that width.
    El* probe = Div(cx->a)
                    ->Pad(inset)
                    ->FontFamily(theme.fontFamily)
                    ->Font(14)
                    ->Child(HoverPopoverDocument(cx, markdown, style));
    LayoutEl(cx->win ? &cx->win->paint : nullptr, probe, 0, 0, 0, 0, 14, {});
    float natural = probe->w;
    float whole = (float)(int)natural;
    if (natural > whole) natural = whole + 1.f;
    float floorW = std::min(Rems(cx, 4.f), maxWidth);
    if (natural < floorW) natural = floorW;
    if (natural > maxWidth) natural = maxWidth;
    El* document = HoverPopoverDocument(cx, markdown, style);
    El* body = Div(cx->a)
                   ->Id(StrL("hover-popover-body"))
                   ->FlexCol()
                   ->W(kFill)
                   ->Pad(Rems(cx, 0.5f))
                   ->Child(document);
    El* area = Div(cx->a)->FlexCol()->W(kFill)->MaxH(height)->Child(body);
    state->popoverScrollArea = ScrollableElement::VerticalScrollbar(
        cx, area, Str(kind), state->popoverScroll,
        ListenTo(view, &InputMenuViewState::PopoverScroll));
    surface->Id(StrL("hover-popover-content"))
        ->W(natural)
        ->MaxH(height)
        ->FontFamily(theme.fontFamily)
        ->Child(state->popoverScrollArea)
        ->BoundsOut(&input->popoverBounds)
        ->OnScrollWheel(ListenTo(view, &InputMenuViewState::PopoverWheel))
        ->OnMouseDownOut(ListenTo(view, &InputMenuViewState::PopoverOutside));
    return Positioner::Side(cx, trigger)
        ->Placement(gpui::Placement::Top)
        ->Align(gpui::Align::Start)
        ->Margin(inset)
        ->Occlude()
        ->Child(surface)
        ->IntoEl()
        ->Deferred(true);
}

El* DiagnosticPopover::IntoEl() {
    if (!state || diagnostic < 0 || diagnostic >= len(state->diagnostics))
        return nullptr;
    const Theme& theme = ThemeNow(cx->app);
    const Diagnostic& item = state->diagnostics[diagnostic];
    Rgba foreground = theme.blue;
    if (item.severity == DiagnosticSeverity::Error)
        foreground = theme.red;
    else if (item.severity == DiagnosticSeverity::Warning)
        foreground = theme.yellow;
    else if (item.severity == DiagnosticSeverity::Hint)
        foreground = theme.cyan;
    Rgba background = RgbaMix(theme.background, foreground, 0.8f);
    El* surface = Div(a)
                      ->FlexCol()
                      ->Radius(theme.radius)
                      ->Bg(background)
                      ->Fg(foreground)
                      ->Border(1, foreground);
    return PlaceEditorPopover(cx, state, surface, "diagnostic-popover",
                              item.range, item.message, state->hoverDiagnosticX,
                              state->hoverDiagnosticY);
}

HoverPopover* HoverPopover::New(Ctx* cx, InputState* editor,
                                Selection symbolRange, Str hover) {
    HoverPopover* popover = ArenaNew<HoverPopover>(cx->a);
    popover->a = cx->a;
    popover->cx = cx;
    popover->editor = editor;
    popover->symbolRange = symbolRange;
    popover->hover = hover;
    return popover;
}

El* HoverPopover::IntoEl() {
    if (!editor || len(hover) <= 0) return nullptr;
    const Theme& theme = ThemeNow(cx->app);
    El* surface = PopoverSurface(cx, Div(a)->FlexCol())->Fg(theme.foreground);
    return PlaceEditorPopover(cx, editor, surface, "hover-popover", symbolRange,
                              hover, editor->hoverX, editor->hoverY);
}

// ─── popovers/signature_help_popover.rs ──────────────────────────────────

const SignatureInformation* ActiveSignature(const SignatureHelp& help) {
    if (!help.signatures || help.nSignatures <= 0) return nullptr;
    int ix = help.activeSignature;
    if (ix < 0 || ix >= help.nSignatures) ix = 0;
    return &help.signatures[ix];
}

int ActiveParameter(const SignatureHelp& help,
                    const SignatureInformation& signature) {
    int ix = signature.activeParameter >= 0 ? signature.activeParameter
                                            : help.activeParameter;
    if (ix < 0) ix = 0;
    int count = signature.parameters ? signature.nParameters : 0;
    return ix < count ? ix : -1;
}

// The first occurrence of `word` in `text` at or after the byte `from` that
// is not part of a longer identifier.
static bool FindLabelWord(Str text, Str word, int from, ByteRange* out) {
    if (len(word) <= 0) return false;
    uint32_t ch = 0;
    Utf8At(word, 0, &ch);
    bool startsWord = TextIsIdentifierWord(ch);
    Utf8At(word, Utf8Prev(word, len(word)), &ch);
    bool endsWord = TextIsIdentifierWord(ch);
    // match_indices: matches do not overlap.
    for (int at = from; at + len(word) <= len(text);) {
        int found = StrFind(Str(text.s + at, len(text) - at), word);
        if (found < 0) return false;
        int start = at + found;
        int end = start + len(word);
        bool before = false;
        bool after = false;
        if (startsWord && start > 0) {
            Utf8At(text, Utf8Prev(text, start), &ch);
            before = TextIsIdentifierWord(ch);
        }
        if (endsWord && end < len(text)) {
            Utf8At(text, end, &ch);
            after = TextIsIdentifierWord(ch);
        }
        if (!before && !after) {
            *out = {start, end};
            return true;
        }
        at = end;
    }
    return false;
}

// The byte offset of the UTF-16 `offset` in `text`, when it falls on a
// character boundary inside the text, and -1 otherwise.
static int LabelUtf16ToByte(Str text, int offset) {
    int at = RopeOffsetUtf16ToOffset(text, offset);
    return RopeOffsetToOffsetUtf16(text, at) == offset ? at : -1;
}

bool ParameterLabelRange(const SignatureInformation& signature, int ix,
                         ByteRange* out) {
    if (!signature.parameters || ix < 0 || ix >= signature.nParameters) {
        return false;
    }
    Str label = signature.label;
    // find('(') answers -1 without one, which starts at the first byte too.
    int from = StrFind(label, StrL("(")) + 1;
    ByteRange found = {};
    for (int i = 0; i <= ix; i++) {
        const ParameterInformation& parameter = signature.parameters[i];
        if (parameter.labelEnd >= 0) {
            found.start = LabelUtf16ToByte(label, parameter.labelStart);
            found.end = LabelUtf16ToByte(label, parameter.labelEnd);
            if (found.start < 0 || found.end < 0) return false;
        } else if (!FindLabelWord(label, parameter.label, from, &found)) {
            return false;
        }
        from = std::max(found.end, from);
    }
    if (found.start >= found.end) return false;
    *out = found;
    return true;
}

SignatureHelpPopover* SignatureHelpPopover::New(Ctx* cx, InputState* editor) {
    SignatureHelpPopover* popover = ArenaNew<SignatureHelpPopover>(cx->a);
    popover->a = cx->a;
    popover->cx = cx;
    popover->editor = editor;
    return popover;
}

static El* SignatureLabel(Ctx* cx, const SignatureInformation& signature,
                          int parameter) {
    const Theme& theme = ThemeNow(cx->app);
    El* label = TextEl(cx->a, signature.label)
                    ->Wrap()
                    ->Font(14)
                    ->FontFamily(theme.monoFontFamily);
    ByteRange range;
    if (ParameterLabelRange(signature, parameter, &range)) {
        auto* span = ArenaNew<TextSpan>(cx->a);
        span->lo = range.start;
        span->hi = range.end;
        span->color = theme.blue;
        span->fontWeight = FontWeight::Semibold;
        label->Spans(span, 1);
    }
    return label;
}

// "1/2" between a button for the signature before and one for the next.
static El* SignatureNavigation(Ctx* cx, Entity<InputMenuViewState> view,
                               const SignatureHelp& help) {
    Arena* a = cx->a;
    auto button = [&](Str id, IconName icon, Str label, uint32_t action) {
        return Button::New(cx, id)
            ->Ghost()
            ->WithSize(UiSize::XSmall)
            ->TabStop(false)
            ->Icon(icon)
            ->AccessibilityLabel(label)
            ->OnClick(ListenTo(view, &InputMenuViewState::SwitchSignature,
                               (int64_t)action))
            ->IntoEl();
    };
    int index = (int)(ActiveSignature(help) - help.signatures);
    return Div(a)
        ->Id(StrL("signature-help-navigation"))
        ->FlexRow()
        ->ItemsCenter()
        ->MarginT(Rems(cx, 0.25f))
        ->Gap(Rems(cx, 0.25f))
        ->OnMouseDown(ListenTo(view, &InputMenuViewState::KeepEditorFocus),
                      DispatchPhase::Capture)
        ->Child(button(StrL("signature-help-previous"), IconName::ChevronUp,
                       Tr("SignatureHelp.Previous"),
                       input::SignatureHelpPrevious()))
        ->Child(TextEl(a, StrDup(a, fmt("%d/%d", index + 1, help.nSignatures)))
                    ->Font(Rems(cx, 0.75f))
                    ->Fg(ThemeNow(cx->app).mutedFg))
        ->Child(button(StrL("signature-help-next"), IconName::ChevronDown,
                       Tr("SignatureHelp.Next"), input::SignatureHelpNext()));
}

El* SignatureHelpPopover::IntoEl() {
    const SignatureHelp* help = InputSignatureHelp(editor);
    const SignatureInformation* signature =
        help ? ActiveSignature(*help) : nullptr;
    if (!signature) return nullptr;
    int parameter = ActiveParameter(*help, *signature);
    // The parameter being typed is described first, then the call.
    Str documentation[2];
    int nDocumentation = 0;
    if (parameter >= 0) {
        documentation[nDocumentation++] = signature->parameters[parameter]
                                              .documentation;
    }
    documentation[nDocumentation++] = signature->documentation;
    Entity<InputMenuViewState> view =
        InputMenuView(cx, editor, "signature-help-popover");
    InputMenuViewState* state = view.Get(cx);
    if (!state) return nullptr;
    TextViewStyle style = PopoverMarkdownStyle(cx);
    auto content = [&](El* box) {
        box->FlexCol()
            ->Font(14)
            ->PadX(Rems(cx, 0.5f))
            ->PadY(Rems(cx, 0.25f))
            ->Child(SignatureLabel(cx, *signature, parameter));
        if (help->nSignatures > 1) {
            box->Child(SignatureNavigation(cx, view, *help));
        }
        El* docs = nullptr;
        for (int i = 0; i < nDocumentation; i++) {
            if (len(StrTrim(documentation[i])) <= 0) continue;
            if (!docs) docs = Div(a)->FlexCol();
            docs->Child(HoverPopoverDocument(cx, documentation[i], style));
        }
        return docs;
    };
    // A flex root measures to its contents, up to the readable width. A
    // TextView fills what it is given, so the width is measured first.
    El* probe = Div(a);
    if (El* docs = content(probe)) probe->Child(docs);
    LayoutEl(cx->win ? &cx->win->paint : nullptr, probe, 0, 0, 0, 0, 14, {});
    float width = std::min(ceilf(probe->w), Rems(cx, 32));
    float windowW = PopupWindowW(cx, nullptr);
    if (windowW > 0) width = std::min(width, windowW);

    El* surface = PopoverSurface(cx, Div(a))->W(width);
    if (El* docs = content(surface)) {
        El* area = Div(a)->FlexCol()->W(kFill)->MaxH(Rems(cx, 12))->Child(docs);
        state->popoverScrollArea = ScrollableElement::VerticalScrollbar(
            cx, area, StrL("signature-help-documentation"),
            state->popoverScroll,
            ListenTo(view, &InputMenuViewState::PopoverScroll));
        surface
            ->Child(Div(a)
                        ->FlexCol()
                        ->W(kFill)
                        ->MarginT(Rems(cx, 0.25f))
                        ->Child(state->popoverScrollArea))
            ->OnScrollWheel(ListenTo(view, &InputMenuViewState::PopoverWheel));
    }
    El* root = Div(a)
                   ->Fixed()
                   ->Left(CaretPopupX(editor))
                   ->Top(CaretPopupY(editor))
                   ->PathClick(StrL("signature-help-popover"))
                   ->Child(surface);
    root->customUser = editor;
    root->prePaint = &PlaceSignatureHelp;
    return root;
}

RenamePopover* RenamePopover::New(Ctx* cx, InputState* editor) {
    RenamePopover* popover = ArenaNew<RenamePopover>(cx->a);
    popover->a = cx->a;
    popover->cx = cx;
    popover->editor = editor;
    return popover;
}

// The caret's row and whether it is in view are only known once this frame has
// laid the editor out. A caret out of view closes the field on the next one.
static void PlaceRename(PaintCtx* ctx, El* e, void* user) {
    auto* state = (InputState*)user;
    if (!ctx || !e || !state || !ctx->window || !state->rename.open) return;
    Window* win = ctx->window;
    RenameSession& session = state->rename;
    float lineH = CaretPopupLineHeight(state);
    float x = CaretPopupX(state);
    Point caret;
    bool laidOut =
        InputPrepaintCaretPoint(state, win, InputCursor(state), &caret);
    float middle = caret.y + lineH / 2;
    if (!laidOut ||
        !InputPrepaintTextVisible(
            state, {caret.x + base::PlatCaretWidth() / 2, middle})) {
        // The frame that opens the field may be the one that finds out how far
        // the text scrolls to the caret.
        if (session.placed) session.closing = true;
        AppInvalidate(win);
    }
    session.placed = true;
    // align_to: the start of the symbol, when it is visible on the caret's row.
    // A long symbol may start on a wrapped row above that, or be scrolled
    // under what is beside the editor.
    Point start;
    if (laidOut &&
        InputPrepaintCaretPoint(state, win, session.symbolRange.start,
                                &start) &&
        start.y <= middle && middle < start.y + lineH &&
        InputPrepaintTextVisible(state, {start.x + kCaretMenuGap, middle})) {
        x = start.x - kCaretMenuGap;
    }
    Ctx frame = {};
    frame.win = win;
    Bounds room = PopupRoom(&frame, ctx);
    ShiftMenu(e, FitCaretPopupX(x, e->w, room) - e->x,
              FitCaretPopupY(state, CaretPopupY(state), e->h, room) - e->y);
}

El* RenamePopover::IntoEl() {
    const RenameSession* session = InputRenameSession(editor);
    if (!session || (session->window && session->window != cx->win)) {
        return nullptr;
    }
    Entity<InputMenuViewState> view =
        InputMenuView(cx, editor, "rename-popover");
    if (!view.Get(cx)) return nullptr;
    const Theme& theme = ThemeNow(cx->app);
    El* column = Div(a)->FlexCol()->Gap(Rems(cx, 0.25f));
    if (session->input) {
        // The field reports both keys and then lets them through, to a dialog
        // around the editor for one.
        column->W(Rems(cx, 16))
            ->OnKeyDown(ListenTo(view, &InputMenuViewState::RenameKey))
            ->Child(Input::New(cx, StrL("rename-input"), session->input)
                        ->WithSize(UiSize::Small)
                        ->FontFamily(theme.monoFontFamily)
                        ->AriaLabel(Tr("Rename.New name"))
                        ->IntoEl());
    }
    Str error = {};
    switch (session->error) {
        case RenameError::None:
            break;
        case RenameError::Refused:
            error = Tr("Rename.Refused");
            break;
        case RenameError::Unchanged:
            error = Tr("Rename.Unchanged");
            break;
        case RenameError::Provider:
            error = session->message;
            break;
    }
    if (session->error != RenameError::None) {
        El* message = Div(a)->MaxW(Rems(cx, 16))->PadX(Rems(cx, 0.25f));
        if (session->input) message->Fg(theme.danger);
        column->Child(
            message->Child(LiveRegion::New(cx, StrL("rename-error"), error)
                               ->Assertive()
                               ->IntoEl()));
    }
    // editor_popover: p_1 and text_xs.
    El* surface =
        PopoverSurface(
            cx, Div(a)->FlexCol()->Pad(Rems(cx, 0.25f))->Font(Rems(cx, 0.75f)))
            ->Child(column);
    El* root = Div(a)
                   ->Fixed()
                   ->Left(CaretPopupX(editor))
                   ->Top(CaretPopupY(editor))
                   ->PathClick(StrL("rename-popover"))
                   ->Child(surface);
    root->customUser = editor;
    root->prePaint = &PlaceRename;
    return root;
}

// HighlightTheme::style — what registry.rs resolves a capture name with.
// Rust's theme holds every tree-sitter capture name; this tree's palette is
// the handful of kinds `syntax.cpp` scans for, so a name is mapped onto one
// of those. A dotted name falls back to its head — `keyword.modifier` is a
// keyword — which is the rule registry.rs applies, and a name nothing
// recognises has no style and is skipped. Shared by the resolver the facade
// projects into the highlighter and by the semantic-token colours.
static bool HighlightNameColor(Str name, ThemeMode mode, Rgba fallback,
                               Rgba* out) {
    static const struct {
        const char* name;
        SyntaxTok tok;
    } kMap[] = {
        {"keyword", SyntaxTok::Keyword},
        {"type", SyntaxTok::Type},
        {"class", SyntaxTok::Type},
        {"struct", SyntaxTok::Type},
        {"enum", SyntaxTok::Type},
        {"interface", SyntaxTok::Type},
        {"function", SyntaxTok::Function},
        {"method", SyntaxTok::Function},
        {"macro", SyntaxTok::Function},
        {"property", SyntaxTok::Property},
        {"variable", SyntaxTok::Property},
        {"parameter", SyntaxTok::Property},
        {"string", SyntaxTok::String},
        {"number", SyntaxTok::Number},
        {"boolean", SyntaxTok::Boolean},
        {"comment", SyntaxTok::Comment},
        {"tag", SyntaxTok::Tag},
        {"attribute", SyntaxTok::Attribute},
        {"title", SyntaxTok::Title},
        {"text.literal", SyntaxTok::Literal},
        {"text.code.span", SyntaxTok::Literal},
    };
    Str head = name;
    for (int pass = 0; pass < 2; pass++) {
        for (const auto& row : kMap) {
            if (base::StrEqI(head, row.name)) {
                *out = SyntaxTokColor(row.tok, mode, fallback);
                return true;
            }
        }
        // Try the head of a dotted name once, and then give up.
        int dot = -1;
        for (int i = 0; i < len(head); i++) {
            if (head.s[i] == '.') {
                dot = i;
                break;
            }
        }
        if (dot < 0) {
            break;
        }
        head = Str(head.s, dot);
    }
    return false;
}

/* The lexer-backed InputHighlighter — this tree's
   crates/ui/src/highlighter/input_adapter.rs, without tree-sitter. Upstream
   wraps a tree-sitter parser behind the parser-independent seam
   crates/base defines (and even there tree-sitter is an optional cargo
   feature — base depends on no parser, and the wasm build highlights
   nothing); this wraps the scanner in syntax.cpp behind the same seam. A
   tree-sitter port would be a second implementation beside it.

   What is cached: the document's token runs and the brace-pair fold
   candidates, both produced by one lex per document version. Runs keep the
   token *kind*; styles() resolves kinds to colours from the palette the
   facade projects each render, so a theme flip restyles without a re-lex —
   the resolver half of Rust's `styles(range, resolver)`, folded into the
   implementation. */

struct HlRun {
    int lo;
    int hi;
    SyntaxTok tok;
};

struct SynHlJob;

struct SyntaxInputHighlighter {
    InputState* owner = nullptr;
    SyntaxLang lang = SyntaxLangNone;
    uint64_t version = 0;
    bool valid = false;
    bool parsed = false;
    // The runs are of an older text that the edits don't tell the way from.
    bool runsAreLost = false;
    // Ordered, non-overlapping, Text runs omitted — a gap is unstyled.
    Vec<HlRun> runs;
    Vec<FoldRange> folds;
    // A timed scan can stop early. Keep its temporary result separate
    // until it completes so the last good colors and folds remain visible.
    Vec<HlRun> pendingRuns;
    Vec<FoldRange> pendingFolds;
    // The palette styles() resolves with, projected by the facade every
    // render the way crates/ui projects the whole editor style.
    ThemeMode mode = ThemeMode::Light;
    Rgba foreground = {};
    // The background lex in flight for a document past the sync budget, and
    // the debounce in front of it — input_adapter.rs's parse_task and
    // PARSE_DEBOUNCE, over ExecSpawn instead of the background executor.
    SynHlJob* flight = nullptr;
    TaskId flightTask = 0;
    double lexDueAt = 0;
    uint64_t lexDueVersion = ~(uint64_t)0;
    // The deadline the armed debounce timer fires at, so a render inside the
    // debounce arms one timer rather than asking for every frame.
    double lexTimerDue = 0;
};

// input_adapter.rs: budget more time for the first frame, and start its
// background pass immediately when a synchronous pass cannot finish.
static const int kSyncLexMaxBytes = 256 * 1024;
static const double kFirstLexBudget = 0.016;
static const double kEditLexBudget = 0.002;
static const double kLexDebounce = 0.150;

// The debounce timer's listener: a render of the view that owns the input,
// which then finds the debounce run out (or arms the next timer if the
// document moved again meanwhile).
static void SynHlDebounceElapsed(void*, Ctx* cx, const void*) {
    Notify(cx);
}

// The snapshot a pool thread lexes. The worker touches only the text and
// the two result Vecs; `hl` is read and written on the main thread alone,
// and SynHlDrop clears it when the implementation dies first — the job then
// lands orphaned and frees itself.
struct SynHlJob {
    SyntaxInputHighlighter* hl = nullptr;
    App* app = nullptr;
    EntityId view = {};
    uint64_t version = 0;
    SyntaxLang lang = SyntaxLangNone;
    char* text = nullptr; // owned
    int len = 0;
    Vec<HlRun> runs;
    Vec<FoldRange> folds;
    Mutex lifetime;
    // The highlighter and the executor each own one reference.
    int refs = 2;
    bool discarded = false;

    ~SynHlJob() { Free(nullptr, text); }
};

/* Fold candidates — upstream's extract_fold_ranges walks the tree-sitter
   tree and offers every named node spanning two rows or more; with no tree,
   this counts bracket pairs outside strings and comments, the way the
   showcase's own highlighter does (`brace_fold_ranges` in
   examples/showcase/syntect_highlighter.rs), sharing the one lex that also
   produces the token runs. SQL SELECT statements and Python suites also
   have language-specific folds. */
static int SkipFoldWhitespace(Str text, int at, bool separators = false) {
    while (at < len(text) && text.s[at] != '\n') {
        uint32_t c = 0;
        int step = Utf8At(text, at, &c);
        if (step <= 0 || (!IsUnicodeWhitespace(c) &&
                          !(separators && (c == ';' || c == ',')))) {
            break;
        }
        at += step;
    }
    return at;
}

static bool FoldLineEnd(Str text, int at) {
    return at == len(text) || text.s[at] == '\n';
}

static bool HasCodeAfterFold(Str text, int at) {
    at = SkipFoldWhitespace(text, at, true);
    if (FoldLineEnd(text, at)) {
        return false;
    }
    Str rest(text.s + at, len(text) - at);
    return !StrStartsWith(rest, StrL("--")) &&
           !StrStartsWith(rest, StrL("//")) && !StrStartsWith(rest, StrL("#"));
}

static void AppendSqlSelectFolds(Vec<FoldRange>* folds, int start, int from,
                                 int lastLine, bool trailingCode) {
    if (start < 0 || lastLine <= start) {
        return;
    }
    int end = trailingCode ? lastLine : lastLine + 1;
    if (end > start + 1) {
        VecAppend(*folds, FoldRange{start, end});
    }
    if (from > start && end > from + 1) {
        VecAppend(*folds, FoldRange{from, end});
    }
}

enum class PythonFoldKind : uint8_t {
    None,
    Async,
    Decorator,
    Definition,
    Suite,
    If,
    Loop,
    Try,
    Match,
    Elif,
    Else,
    Except,
    Finally,
};

static PythonFoldKind PythonHeader(Str word) {
    if (StrEq(word, StrL("@"))) return PythonFoldKind::Decorator;
    if (StrEq(word, StrL("async"))) return PythonFoldKind::Async;
    if (StrEq(word, StrL("def")) || StrEq(word, StrL("class")))
        return PythonFoldKind::Definition;
    if (StrEq(word, StrL("while")) || StrEq(word, StrL("for")))
        return PythonFoldKind::Loop;
    if (StrEq(word, StrL("with")) || StrEq(word, StrL("case")))
        return PythonFoldKind::Suite;
    if (StrEq(word, StrL("if"))) return PythonFoldKind::If;
    if (StrEq(word, StrL("try"))) return PythonFoldKind::Try;
    if (StrEq(word, StrL("match"))) return PythonFoldKind::Match;
    if (StrEq(word, StrL("elif"))) return PythonFoldKind::Elif;
    if (StrEq(word, StrL("else"))) return PythonFoldKind::Else;
    if (StrEq(word, StrL("except"))) return PythonFoldKind::Except;
    if (StrEq(word, StrL("finally"))) return PythonFoldKind::Finally;
    return PythonFoldKind::None;
}

struct PythonFoldRow {
    int row = -1;
    int start = 0;
    int end = 0;
};

struct PythonFoldExpression {
    PythonFoldRow open;
    PythonFoldRow first;
    PythonFoldRow last;
    char closer = 0;
    int operatorBase = 0;
    bool string = false;
    bool forTarget = false;
    bool comprehension = false;
};

struct PythonFoldOperator {
    PythonFoldRow first;
    int precedence;
    bool needsElse = false;
};

// tree-sitter-python's expression precedence. Each reduction only needs
// the source extent of its operand, so no syntax tree has to be retained.
static int PythonFoldPrecedence(Str op) {
    if (StrEq(op, StrL("or"))) return 10;
    if (StrEq(op, StrL("and"))) return 11;
    if (StrEq(op, StrL("not"))) return 12;
    if (StrEq(op, StrL("in")) || StrEq(op, StrL("is")) ||
        StrEq(op, StrL("==")) || StrEq(op, StrL("!=")) ||
        StrEq(op, StrL("<>")) || StrEq(op, StrL("<=")) ||
        StrEq(op, StrL(">=")) || StrEq(op, StrL("<")) || StrEq(op, StrL(">")))
        return 13;
    if (StrEq(op, StrL("|"))) return 14;
    if (StrEq(op, StrL("^"))) return 15;
    if (StrEq(op, StrL("&"))) return 16;
    if (StrEq(op, StrL("<<")) || StrEq(op, StrL(">>"))) return 17;
    if (StrEq(op, StrL("+")) || StrEq(op, StrL("-"))) return 18;
    if (StrEq(op, StrL("*")) || StrEq(op, StrL("/")) || StrEq(op, StrL("//")) ||
        StrEq(op, StrL("%")) || StrEq(op, StrL("@")))
        return 19;
    if (StrEq(op, StrL("~"))) return 20;
    if (StrEq(op, StrL("**"))) return 21;
    return 0;
}

static bool PythonExpressionBoundary(Str token) {
    if (len(token) == 1)
        return token.s[0] == ',' || token.s[0] == ':' || token.s[0] == '=' ||
               token.s[0] == ';';
    return StrEq(token, StrL("return")) || StrEq(token, StrL("assert")) ||
           StrEq(token, StrL("raise")) || StrEq(token, StrL("yield")) ||
           StrEq(token, StrL("from")) || StrEq(token, StrL("if")) ||
           StrEq(token, StrL("elif")) || StrEq(token, StrL("else")) ||
           StrEq(token, StrL("while")) || StrEq(token, StrL("with")) ||
           StrEq(token, StrL("as")) || StrEq(token, StrL("match")) ||
           StrEq(token, StrL("case")) || StrEq(token, StrL("lambda"));
}

static bool PythonFoldIdentifierByte(uint8_t c) {
    return c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

struct PythonFoldSuite {
    PythonFoldKind kind;
    PythonFoldKind clauseKind;
    int indent;
    int bodyIndent = -1;
    PythonFoldRow header;
    PythonFoldRow decorator;
    PythonFoldRow clause;
    PythonFoldRow body;
    PythonFoldRow last;
};

static bool PythonContinues(const PythonFoldSuite& suite, PythonFoldKind next) {
    using Kind = PythonFoldKind;
    switch (next) {
        case Kind::Elif:
            return suite.kind == Kind::If && suite.clauseKind != Kind::Else;
        case Kind::Except:
            return suite.kind == Kind::Try &&
                   (suite.clauseKind == Kind::Try ||
                    suite.clauseKind == Kind::Except);
        case Kind::Else:
            return (suite.kind == Kind::If || suite.kind == Kind::Loop ||
                    suite.kind == Kind::Try) &&
                   suite.clauseKind != Kind::Else &&
                   suite.clauseKind != Kind::Finally;
        case Kind::Finally:
            return suite.kind == Kind::Try && suite.clauseKind != Kind::Finally;
        default:
            return false;
    }
}

struct PythonFoldScanner {
    Str text;
    Vec<FoldRange>* folds;
    Vec<PythonFoldSuite> stack;
    Vec<PythonFoldExpression> expressions;
    Vec<PythonFoldOperator> operators;
    int operatorEnd = 0;
    PythonFoldRow first, last, decorator;
    PythonFoldRow statement;
    int indent = 0;
    int decoratorIndent = 0;
    int row = 0;
    int rowStart = 0;
    int brackets = 0;
    PythonFoldKind kind = PythonFoldKind::None;
    bool asyncHead = false;
    bool colon = false;
    bool inlineBody = false;

    int IndentAt(int end) const {
        int width = 0;
        for (int at = rowStart; at < end; at++) {
            switch (text.s[at]) {
                case ' ':
                    width++;
                    break;
                case '\t':
                    width = (width + 8) & ~7;
                    break;
                case '\f':
                    width = 0;
                    break;
                default:
                    return width;
            }
        }
        return width;
    }

    void Add(PythonFoldRow start, PythonFoldRow end) const {
        if (start.row < 0 || end.row <= start.row) return;
        int tail = start.end;
        while (!FoldLineEnd(text, tail)) tail++;
        while (tail > start.start) {
            int prev = Utf8Prev(text, tail);
            uint32_t cp = 0;
            if (Utf8At(text, prev, &cp) <= 0 || !IsUnicodeWhitespace(cp)) break;
            tail = prev;
        }
        char open = tail > start.start ? text.s[tail - 1] : 0;
        char close = open == '('   ? ')'
                     : open == '[' ? ']'
                     : open == '{' ? '}'
                                   : 0;
        int firstOnEnd = SkipFoldWhitespace(text, end.start);
        bool keepLast =
            (close && firstOnEnd < len(text) && text.s[firstOnEnd] == close) ||
            HasCodeAfterFold(text, end.end);
        int after = end.row + (keepLast ? 0 : 1);
        if (after > start.row + 1) VecAppend(*folds, {start.row, after});
    }

    void Reduce(PythonFoldExpression& expression, int precedence) {
        while (len(operators) > expression.operatorBase &&
               operators[len(operators) - 1].precedence >= precedence) {
            auto op = VecPop(operators);
            if (expression.last.row < 0 || op.needsElse) continue;
            Add(op.first, expression.last);
            expression.first = op.first;
            expression.string = false;
        }
    }

    void FinishExpression(PythonFoldExpression& expression) {
        Reduce(expression, 0);
        expression.first = {};
        expression.last = {};
        expression.string = false;
        expression.forTarget = false;
    }

    void Operand(PythonFoldExpression& expression, PythonFoldRow begin,
                 PythonFoldRow end, bool string = false) {
        if (expression.first.row < 0) expression.first = begin;
        if (expression.string && string) Add(expression.first, end);
        expression.last = end;
        expression.string = string;
    }

    // The coloring lexer emits punctuation byte by byte. Join just the
    // operator spellings that matter to expression precedence.
    Str ExpressionOperator(Str token, int start) {
        if (len(token) != 1 || start + 1 >= len(text)) return token;
        char ch = token.s[0];
        char next = text.s[start + 1];
        bool doubled =
            next == ch && (ch == '*' || ch == '/' || ch == '<' || ch == '>');
        if (doubled) {
            int size =
                start + 2 < len(text) && text.s[start + 2] == '=' ? 3 : 2;
            operatorEnd = start + size;
            return Str(token.s, size);
        }
        if ((next == '=' && strchr("=<>!:+-*/%@&^|", ch)) ||
            (ch == '<' && next == '>')) {
            operatorEnd = start + 2;
            return Str(token.s, 2);
        }
        return token;
    }

    void ExpressionToken(const SyntaxLexer& lexer, PythonFoldRow begin,
                         PythonFoldRow end) {
        int at = begin.end;
        if (at < operatorEnd) return;
        if (!len(expressions) && !VecAppend(expressions, {})) return;
        auto& expression = expressions[len(expressions) - 1];
        if (lexer.tok == SyntaxTok::String) {
            Operand(expression, begin, end, true);
            return;
        }
        char ch = lexer.text.s[0];
        if (len(lexer.text) == 1) {
            char closer = ch == '('   ? ')'
                          : ch == '[' ? ']'
                          : ch == '{' ? '}'
                                      : 0;
            if (closer) {
                PythonFoldExpression nested;
                nested.open = begin;
                nested.closer = closer;
                nested.operatorBase = len(operators);
                VecAppend(expressions, nested);
                return;
            }
            if (ch == expression.closer && len(expressions) > 1) {
                auto opening = expression.open;
                FinishExpression(expression);
                VecPop(expressions);
                Operand(expressions[len(expressions) - 1], opening, end);
                return;
            }
            if (ch == '\\') return;
        }
        Str token = ExpressionOperator(lexer.text, at);
        bool targetStart = StrEq(token, StrL("for"));
        constexpr int kConditional = 1;
        if (StrEq(token, StrL("if")) && expression.last.row >= 0 &&
            !expression.comprehension) {
            Reduce(expression, kConditional + 1);
            VecAppend(operators, {expression.first, kConditional, true});
            expression.first = expression.last = {};
            expression.string = false;
            return;
        }
        if (StrEq(token, StrL("else")) && !expression.comprehension) {
            Reduce(expression, kConditional + 1);
            if (len(operators) > expression.operatorBase &&
                operators[len(operators) - 1].needsElse) {
                operators[len(operators) - 1].needsElse = false;
                expression.first = expression.last = {};
                expression.string = false;
                return;
            }
        }
        if (targetStart || (expression.forTarget && StrEq(token, StrL("in"))) ||
            PythonExpressionBoundary(token) ||
            (len(token) > 1 && token.s[len(token) - 1] == '=' &&
             !PythonFoldPrecedence(token))) {
            FinishExpression(expression);
            expression.forTarget = targetStart;
            expression.comprehension |= targetStart;
            return;
        }
        int precedence = PythonFoldPrecedence(token);
        bool notWord = StrEq(token, StrL("not"));
        if (precedence && expression.last.row >= 0) {
            // "not in" and "is not" share comparison precedence.
            if (notWord || StrEq(token, StrL("is"))) {
                int next = SkipFoldWhitespace(text, end.end);
                Str expected = notWord ? StrL("in") : StrL("not");
                if (len(expected) <= len(text) - next &&
                    StrEq(Str(text.s + next, len(expected)), expected)) {
                    int after = next + len(expected);
                    if (after == len(text) ||
                        !PythonFoldIdentifierByte((uint8_t)text.s[after])) {
                        operatorEnd = after;
                        precedence = 13;
                    }
                }
            }
            // Exponentiation is right-associative.
            Reduce(expression, precedence == 21 ? precedence + 1 : precedence);
            VecAppend(operators, {expression.first, precedence});
            expression.first = expression.last = {};
            expression.string = false;
        } else if (precedence) {
            if (notWord || ch == '+' || ch == '-' || ch == '~')
                VecAppend(operators, {begin, notWord ? 12 : 20});
        } else if (end.end < len(text) &&
                   (text.s[end.end] == '\'' || text.s[end.end] == '"') &&
                   len(token) <= 2) {
            // Python's string prefixes are separate tokens in the coloring
            // lexer. Leave the pending string's adjacency intact.
            if (expression.first.row < 0) expression.first = begin;
        } else {
            Operand(expression, begin, end);
        }
    }

    void FinishClause(const PythonFoldSuite& suite) const {
        if (suite.clause.row != suite.header.row) Add(suite.clause, suite.last);
        // The match block starts on its header row in the Python grammar.
        if (suite.clauseKind != PythonFoldKind::Match)
            Add(suite.body, suite.last);
    }

    void Include(PythonFoldSuite& suite, PythonFoldRow begin, PythonFoldRow end,
                 int childIndent) {
        if (suite.body.row < 0) {
            suite.body = begin;
            suite.bodyIndent = childIndent;
        }
        if (end.row >= suite.last.row) suite.last = end;
    }

    void PopSuite() {
        PythonFoldSuite suite = VecPop(stack);
        FinishClause(suite);
        Add(suite.header, suite.last);
        Add(suite.decorator, suite.last);
        // The parent sees the entire compound statement, including any
        // comments that belonged to its last suite.
        if (len(stack) && stack[len(stack) - 1].last.row < suite.last.row)
            stack[len(stack) - 1].last = suite.last;
    }

    void FinishLine() {
        if (first.row < 0) return;
        if (len(expressions) == 1) {
            FinishExpression(expressions[0]);
            expressions[0].comprehension = false;
        }
        auto headerKind = colon ? kind : PythonFoldKind::None;
        if (asyncHead && kind != PythonFoldKind::Definition &&
            kind != PythonFoldKind::Loop && kind != PythonFoldKind::Suite)
            headerKind = PythonFoldKind::None;
        if (headerKind == PythonFoldKind::None) Add(statement, last);
        bool continued = false;
        while (len(stack) && stack[len(stack) - 1].indent >= indent) {
            auto& suite = stack[len(stack) - 1];
            if (suite.indent == indent && PythonContinues(suite, headerKind)) {
                FinishClause(suite);
                suite.clause = first;
                suite.clauseKind = headerKind;
                suite.body = {};
                suite.bodyIndent = -1;
                suite.last = last;
                continued = true;
                break;
            }
            PopSuite();
        }
        if (!continued) {
            if (len(stack)) Include(stack[len(stack) - 1], first, last, indent);
            PythonFoldRow decorated;
            if (decoratorIndent == indent) decorated = decorator;
            if (kind == PythonFoldKind::Decorator) {
                decorator = decorated.row >= 0 ? decorated : first;
                decoratorIndent = indent;
            } else {
                decorator = {};
            }
            if (headerKind == PythonFoldKind::Definition &&
                decorated.row >= 0 && inlineBody)
                Add(decorated, last);
            bool acceptsClause = headerKind == PythonFoldKind::If ||
                                 headerKind == PythonFoldKind::Loop ||
                                 headerKind == PythonFoldKind::Try;
            if (headerKind != PythonFoldKind::None &&
                (!inlineBody || acceptsClause)) {
                VecAppend(stack, {headerKind,
                                  headerKind,
                                  indent,
                                  -1,
                                  first,
                                  headerKind == PythonFoldKind::Definition
                                      ? decorated
                                      : PythonFoldRow{},
                                  first,
                                  {},
                                  last});
            }
        }
        first = {};
        statement = {};
        asyncHead = colon = inlineBody = false;
    }

    void Token(const SyntaxLexer& lexer) {
        int start = (int)(lexer.text.s - text.s);
        if (lexer.tok == SyntaxTok::Comment) {
            if (first.row < 0) {
                int commentIndent = IndentAt(start);
                for (int i = len(stack) - 1; i >= 0; i--) {
                    auto& suite = stack[i];
                    if (suite.bodyIndent >= 0 &&
                        commentIndent >= suite.bodyIndent) {
                        suite.last = {row, rowStart, start + len(lexer.text)};
                        break;
                    }
                }
            }
            return;
        }
        char ch = text.s[start];
        if ((uint8_t)ch <= ' ' && lexer.tok == SyntaxTok::Text) {
            for (int i = 0; i < len(lexer.text); i++) {
                if (lexer.text.s[i] != '\n') continue;
                int end = start + i;
                if (end > rowStart && text.s[end - 1] == '\r') end--;
                if (brackets == 0 &&
                    (end == rowStart || text.s[end - 1] != '\\'))
                    FinishLine();
                row++;
                rowStart = start + i + 1;
            }
            return;
        }
        if (first.row < 0) {
            first = {row, rowStart, start};
            indent = IndentAt(start);
            kind = PythonHeader(lexer.text);
            asyncHead = kind == PythonFoldKind::Async;
        } else if (kind == PythonFoldKind::Async) {
            kind = PythonHeader(lexer.text);
        }
        PythonFoldRow opening = {row, rowStart, start};
        if (ch == ';' && brackets == 0) {
            if (!colon) Add(statement, last);
            statement = {};
        } else if (statement.row < 0) {
            statement = opening;
        }
        if (lexer.tok == SyntaxTok::String) {
            for (int i = 0; i < len(lexer.text); i++) {
                if (lexer.text.s[i] != '\n') continue;
                row++;
                rowStart = start + i + 1;
            }
            last = {row, rowStart, start + len(lexer.text)};
            Add(opening, last);
        } else {
            if (ch == '(' || ch == '[' || ch == '{') brackets++;
            if ((ch == ')' || ch == ']' || ch == '}') && brackets > 0)
                brackets--;
            last = {row, rowStart, start + len(lexer.text)};
        }
        ExpressionToken(lexer, opening, last);
        if (ch == ':' && brackets == 0 && kind != PythonFoldKind::None &&
            kind != PythonFoldKind::Decorator) {
            colon = true;
            inlineBody = false;
        } else if (colon) {
            inlineBody = true;
        }
    }
};

static bool SynHlLexInto(SyntaxLang lang, Str text, Vec<HlRun>* runs,
                         Vec<FoldRange>* folds, double deadline = 0) {
    VecClear(*runs);
    VecClear(*folds);
    if (lang == SyntaxLangNone || len(text) == 0) {
        return true;
    }
    // Bracket nesting beyond this capacity does not add fold candidates.
    struct Bracket {
        int offset;
        int line;
        int lineStart;
        char closer;
    };
    Bracket starts[64];
    const int capacity = (int)(sizeof(starts) / sizeof(starts[0]));
    int nOpen = 0;
    int line = 0;
    int lineStart = 0;
    int at = 0;
    bool sql = StrEq(SyntaxLangName(lang), StrL("sql"));
    bool python = StrEq(SyntaxLangName(lang), StrL("python"));
    bool markdown = StrEq(SyntaxLangName(lang), StrL("markdown"));
    int headingStarts[6] = {-1, -1, -1, -1, -1, -1};
    auto closeHeadings = [&](int depth, int end) {
        for (int i = depth; i < dimofi(headingStarts); i++) {
            int start = headingStarts[i];
            if (start >= 0 && end - start >= 2) {
                VecAppend(*folds, FoldRange{start, end});
            }
            headingStarts[i] = -1;
        }
    };
    PythonFoldScanner pythonScanner;
    pythonScanner.text = text;
    pythonScanner.folds = folds;
    int sqlStart = -1;
    int sqlFrom = -1;
    int lastSqlLine = -1;
    SyntaxLexer lx;
    SyntaxLexStart(&lx, lang, text);
    int tokens = 0;
    while (SyntaxLexNext(&lx)) {
        // Check at token boundaries and amortize the clock read.
        if (deadline && (++tokens & 127) == 0 &&
            ClockMonotonicSecondsSinceStart() >= deadline) {
            return false;
        }
        if (python) pythonScanner.Token(lx);
        int tokStart = (int)(lx.text.s - text.s);
        for (; at < tokStart && at < len(text); at++) {
            if (text.s[at] == '\n') {
                line++;
                lineStart = at + 1;
            }
        }
        if (markdown && lx.tok == SyntaxTok::Title) {
            int heading = SyntaxMarkdownHeadingLevel(lx.text) - 1;
            if (heading >= 0) {
                // This heading begins at the exclusive end of any section
                // at its level or deeper, so folding leaves it visible.
                closeHeadings(heading, line);
                headingStarts[heading] = line;
            }
        }
        bool literal =
            lx.tok == SyntaxTok::String || lx.tok == SyntaxTok::Comment;
        if (sql && nOpen == 0 && lx.tok == SyntaxTok::Keyword) {
            if (sqlStart < 0 && StrEqI(lx.text, StrL("select"))) {
                sqlStart = line;
            } else if (sqlStart >= 0 && sqlFrom < 0 &&
                       StrEqI(lx.text, StrL("from"))) {
                sqlFrom = line;
            }
        }
        // A multiline string or comment can keep folding in one token long
        // after the token-boundary check. Count that work against the budget.
        int nextByteCheck = deadline ? 4096 : INT_MAX;
        for (int i = 0; i < len(lx.text); i++) {
            if (i == nextByteCheck) {
                if (ClockMonotonicSecondsSinceStart() >= deadline) return false;
                nextByteCheck += 4096;
            }
            char c = lx.text.s[i];
            int offset = tokStart + i;
            if (sqlStart >= 0 && lx.tok != SyntaxTok::Comment &&
                (uint8_t)c > ' ') {
                lastSqlLine = line;
                if (!literal && c == ';' && nOpen == 0) {
                    AppendSqlSelectFolds(folds, sqlStart, sqlFrom, line,
                                         HasCodeAfterFold(text, offset + 1));
                    sqlStart = sqlFrom = -1;
                }
            }
            if (c == '\n') {
                line++;
                lineStart = tokStart + i + 1;
                continue;
            }
            if (literal) {
                continue;
            }
            char closer = c == '{' ? '}' : c == '(' ? ')' : c == '[' ? ']' : 0;
            if (closer) {
                if (nOpen < capacity) {
                    starts[nOpen] = {offset, line, lineStart, closer};
                }
                nOpen++;
            } else if ((c == '}' || c == ')' || c == ']') && nOpen > 0) {
                if (nOpen <= capacity) {
                    int match = nOpen - 1;
                    while (match >= 0 && starts[match].closer != c) match--;
                    if (match < 0) continue;
                    nOpen = match + 1;
                }
                nOpen--;
                if (nOpen >= capacity) {
                    continue;
                }
                const Bracket& open = starts[nOpen];
                if (open.line == line) {
                    continue;
                }
                if (python) {
                    pythonScanner.Add({open.line, open.lineStart, open.offset},
                                      {line, lineStart, offset + 1});
                    continue;
                }
                bool standaloneCloser =
                    FoldLineEnd(text,
                                SkipFoldWhitespace(text, open.offset + 1)) &&
                    SkipFoldWhitespace(text, lineStart) == offset;
                int end =
                    (standaloneCloser || HasCodeAfterFold(text, offset + 1))
                        ? line
                        : line + 1;
                if (end > open.line + 1) {
                    VecAppend(*folds, FoldRange{open.line, end});
                }
            }
        }
        at = tokStart + len(lx.text);
        if (lx.tok == SyntaxTok::Text) {
            continue;
        }
        // Adjacent runs of one kind are one run, which keeps a document of a
        // few hundred lines to a few hundred of them.
        int hi = tokStart + len(lx.text);
        if (len(runs) > 0 && (*runs)[len(runs) - 1].hi == tokStart &&
            (*runs)[len(runs) - 1].tok == lx.tok) {
            (*runs)[len(runs) - 1].hi = hi;
            continue;
        }
        HlRun run;
        run.lo = tokStart;
        run.hi = hi;
        run.tok = lx.tok;
        VecAppend(*runs, run);
    }
    if (deadline && ClockMonotonicSecondsSinceStart() >= deadline) return false;
    AppendSqlSelectFolds(folds, sqlStart, sqlFrom, lastSqlLine, false);
    if (python) {
        pythonScanner.FinishLine();
        while (len(pythonScanner.stack)) pythonScanner.PopSuite();
    }
    if (markdown) {
        closeHeadings(0, line + (text.s[len(text) - 1] != '\n'));
    }
    // Rust traverses parents first, so an enclosing section or suite
    // precedes a bracket or statement starting on the same row.
    if ((python || markdown) && len(*folds) > 1) {
        qsort(folds->els, (size_t)len(*folds), sizeof(FoldRange),
              [](const void* a, const void* b) {
                  auto& x = *static_cast<const FoldRange*>(a);
                  auto& y = *static_cast<const FoldRange*>(b);
                  if (x.startLine != y.startLine)
                      return x.startLine < y.startLine ? -1 : 1;
                  return x.endLine == y.endLine  ? 0
                         : x.endLine > y.endLine ? -1
                                                 : 1;
              });
    }
    return !deadline || ClockMonotonicSecondsSinceStart() < deadline;
}

static Str SynHlLanguage(void* data) {
    return SyntaxLangName(((SyntaxInputHighlighter*)data)->lang);
}

static void SynHlReleaseJob(SynHlJob* job) {
    job->lifetime.Lock();
    bool last = --job->refs == 0;
    job->lifetime.Unlock();
    if (last) delete job;
}

static void SynHlCancelFlight(SyntaxInputHighlighter* hl) {
    SynHlJob* job = hl->flight;
    if (!job) return;
    job->hl = nullptr;
    hl->flight = nullptr;
    ExecCancel(hl->flightTask);
    hl->flightTask = 0;
    SynHlReleaseJob(job);
}

static void SynHlCommit(SyntaxInputHighlighter* hl, uint64_t version,
                        Vec<HlRun>* runs, Vec<FoldRange>* folds) {
    std::swap(*VecNT(hl->runs), *VecNT(*runs));
    std::swap(*VecNT(hl->folds), *VecNT(*folds));
    hl->valid = true;
    hl->parsed = true;
    hl->runsAreLost = false;
    hl->version = version;
}

// edit_tree: moves the runs of the last scan along with an edit, for while the
// next one is under way.
static void SynHlMoveRuns(SyntaxInputHighlighter* hl, const InputEdit& edit) {
    int start = edit.startByte;
    int oldEnd = edit.oldEndByte;
    if (oldEnd < 0) {
        hl->runsAreLost = true;
        return;
    }
    int delta = edit.newEndByte - oldEnd;
    int kept = 0;
    for (HlRun run : hl->runs) {
        if (run.lo >= oldEnd) {
            run.lo += delta;
        } else if (run.lo > start) {
            run.lo = edit.newEndByte;
        }
        if (run.hi >= oldEnd && run.hi > start) {
            run.hi += delta;
        } else {
            run.hi = std::min(run.hi, start);
        }
        if (run.lo < run.hi) hl->runs[kept++] = run;
    }
    VecRemoveAtN(hl->runs, kept, len(hl->runs) - kept);
}

// A batch of more edits than this is one replacement, such as Replace All, and
// not a burst of keystrokes to wait for the end of.
static const int kLargeEditBatch = 32;

static void SynHlRescan(SyntaxInputHighlighter* hl,
                        const InputEditWithText* edits, int n, Str text) {
    // A tree-sitter implementation would hand `edit` to its tree and reparse
    // incrementally; the lexer keeps no incremental state and re-lexes the
    // document whole at each change boundary. Recording its version keeps
    // the facade from repeating that scan at render; folds ride along in
    // the same pass whether or not the gutter shows them.
    SynHlCancelFlight(hl);
    uint64_t version = hl->owner->docVersion;
    double budget = hl->parsed ? kEditLexBudget : kFirstLexBudget;
    if (len(text) <= kSyncLexMaxBytes &&
        SynHlLexInto(hl->lang, text, &hl->pendingRuns, &hl->pendingFolds,
                     ClockMonotonicSecondsSinceStart() + budget)) {
        SynHlCommit(hl, version, &hl->pendingRuns, &hl->pendingFolds);
        return;
    }
    if (n == 0) hl->runsAreLost = true;
    for (int i = 0; i < n; i++) SynHlMoveRuns(hl, edits[i].edit);
    hl->valid = false;
    hl->lexDueVersion = version;
    bool waits = hl->parsed && n <= kLargeEditBatch;
    hl->lexDueAt = TimeNow() + (waits ? kLexDebounce : 0);
}

static void SynHlUpdate(void* data, const InputEdit* edit, Str text, bool) {
    InputEditWithText one = {};
    if (edit) one.edit = *edit;
    SynHlRescan((SyntaxInputHighlighter*)data, &one, edit ? 1 : 0, text);
}

// update_batch, overridden as highlighting.rs suggests: the lexer re-scans
// the document whole, so a batch is one scan of the text after its last
// edit rather than one per edit.
static void SynHlUpdateBatch(void* data, const InputEditWithText* edits, int n,
                             bool) {
    if (n <= 0) return;
    SynHlRescan((SyntaxInputHighlighter*)data, edits, n, edits[n - 1].text);
}

// The pool half and the landing half of the background lex. The worker
// touches only the snapshot it was handed; the landing runs on the main
// thread, swaps the answer in unless the implementation died first, and
// notifies the view the way FpsResourceDone does — a stale entity makes
// that a no-op rather than a crash.
static void SynHlLexWork(SynHlJob* job) {
    SynHlLexInto(job->lang, Str(job->text, job->len), &job->runs, &job->folds);
}

static void SynHlDiscardJob(SynHlJob* job) {
    job->lifetime.Lock();
    job->discarded = true;
    job->lifetime.Unlock();
    SynHlReleaseJob(job);
}

static void SynHlLexDone(SynHlJob* job) {
    SyntaxInputHighlighter* hl = job->hl;
    if (hl) {
        hl->flight = nullptr;
        hl->flightTask = 0;
        if (hl->owner->docVersion == job->version) {
            SynHlCommit(hl, job->version, &job->runs, &job->folds);
            InputRefreshBracketMatches(hl->owner);
        }
        SynHlReleaseJob(job);
        NotifyEntity(job->app, job->view, nullptr);
    }
    SynHlReleaseJob(job);
}

static void SynHlSchedule(SyntaxInputHighlighter* hl, Str text, Ctx* cx) {
    if (SynHlJob* job = hl->flight) {
        job->lifetime.Lock();
        bool discarded = job->discarded;
        job->lifetime.Unlock();
        if (!discarded) return;
        SynHlCancelFlight(hl);
    }
    double now = TimeNow();
    if (now < hl->lexDueAt) {
        // One timer for the next deadline, with a replacement if an edit
        // moved it past the one already armed.
        bool armed = hl->lexTimerDue > now && hl->lexTimerDue >= hl->lexDueAt;
        if (!armed && cx->win) {
            Listener l;
            l.view = cx->self;
            l.SetFn((ListenerFn)&SynHlDebounceElapsed);
            int ms = (int)((hl->lexDueAt - now) * 1000.0) + 1;
            WindowSetTimeout(cx->win, ms, l);
            hl->lexTimerDue = hl->lexDueAt;
        }
        return;
    }

    auto* job = new SynHlJob();
    job->hl = hl;
    job->app = cx->app;
    job->view = cx->self;
    job->version = hl->owner->docVersion;
    job->lang = hl->lang;
    job->text = (char*)Alloc(nullptr, len(text) + 1);
    if (job->text) {
        memcpy(job->text, text.s, (size_t)len(text));
        job->text[len(text)] = 0;
        job->len = len(text);
        hl->flightTask =
            ExecSpawn(MkFunc0(SynHlLexWork, job), MkFunc0(SynHlLexDone, job),
                      MkFunc0(SynHlDiscardJob, job));
    }
    if (hl->flightTask) {
        hl->flight = job;
    } else {
        delete job;
    }
}

// The canonical capture name each token kind carries, which is what the
// resolver is asked about — upstream's queries capture `@keyword`,
// `@string` and the rest, and registry.rs resolves those names.
static Str SynHlTokName(SyntaxTok tok) {
    switch (tok) {
        case SyntaxTok::Keyword:
            return StrL("keyword");
        case SyntaxTok::Type:
            return StrL("type");
        case SyntaxTok::Function:
            return StrL("function");
        case SyntaxTok::Property:
            return StrL("property");
        case SyntaxTok::String:
            return StrL("string");
        case SyntaxTok::Number:
            return StrL("number");
        case SyntaxTok::Boolean:
            return StrL("boolean");
        case SyntaxTok::Comment:
            return StrL("comment");
        case SyntaxTok::Tag:
            return StrL("tag");
        case SyntaxTok::Attribute:
            return StrL("attribute");
        case SyntaxTok::Title:
            return StrL("title");
        case SyntaxTok::Literal:
            return StrL("text.literal");
        default:
            return Str{};
    }
}

// The first run that ends after `offset`.
static int SynHlFirstRun(const SyntaxInputHighlighter* hl, int offset) {
    int lo = 0;
    int hi = len(hl->runs);
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (hl->runs[mid].hi <= offset) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

static int SynHlStyles(void* data, Selection range,
                       const HighlightStyleResolver* resolver, Arena* a,
                       TextSpan** out) {
    auto* hl = (SyntaxInputHighlighter*)data;
    *out = nullptr;
    if (len(hl->runs) == 0 || range.end <= range.start) {
        return 0;
    }
    // The first run that ends after the range starts, then every run that
    // begins before it ends.
    int first = SynHlFirstRun(hl, range.start);
    int count = 0;
    while (first + count < len(hl->runs) && hl->runs[first + count]
                                                    .lo < range.end) {
        count++;
    }
    if (count == 0) {
        return 0;
    }
    auto* spans = (TextSpan*)Alloc(a, (int)sizeof(TextSpan) * count);
    if (!spans) {
        return 0;
    }
    // The byte ranges are already retained as ordered lexer runs. Resolve
    // each capture kind once for this call so a theme change recolors the
    // same viewport with no new scan or per-token theme lookup.
    constexpr int kCaptureCount = (int)SyntaxTok::Literal + 1;
    Rgba colors[kCaptureCount];
    bool resolvedColors[kCaptureCount] = {};
    int n = 0;
    for (int i = 0; i < count; i++) {
        const HlRun& r = hl->runs[first + i];
        int spanLo = r.lo < range.start ? range.start : r.lo;
        int spanHi = r.hi > range.end ? range.end : r.hi;
        if (spanHi <= spanLo) {
            continue;
        }
        // The resolver first — upstream looks the capture name up in the
        // HighlightTheme — and the scanner's own palette where it has no
        // answer or there is none.
        int capture = (int)r.tok;
        if (!resolvedColors[capture]) {
            TextSpan style = {};
            colors[capture] =
                resolver && resolver->Style(SynHlTokName(r.tok), &style)
                    ? style.color
                    : SyntaxTokColor(r.tok, hl->mode, hl->foreground);
            resolvedColors[capture] = true;
        }
        Rgba c = colors[capture];
        // Two kinds the palette gives one colour still merge.
        if (n > 0 && spans[n - 1].hi == spanLo &&
            RgbaEq(spans[n - 1].color, c)) {
            spans[n - 1].hi = spanHi;
            continue;
        }
        TextSpan sp = {};
        sp.lo = spanLo;
        sp.hi = spanHi;
        sp.color = c;
        sp.bg = Rgba8(0, 0, 0, 0);
        spans[n++] = sp;
    }
    *out = spans;
    return n;
}

static int SynHlFoldRanges(void* data, Str, Selection, Arena* a,
                           FoldRange** out) {
    // fold_ranges_for_edit's changedRange refinement is unused: the whole
    // list is cached, so answering all of it is a copy either way.
    auto* hl = (SyntaxInputHighlighter*)data;
    *out = nullptr;
    if (len(hl->folds) == 0) {
        return 0;
    }
    auto* folds = (FoldRange*)Alloc(a, (int)sizeof(FoldRange) * len(hl->folds));
    if (!folds) {
        return 0;
    }
    memcpy(folds, hl->folds.els, (size_t)len(hl->folds) * sizeof(FoldRange));
    *out = folds;
    return len(hl->folds);
}

// syntax_contexts: the strings and comments among the runs. While a scan is
// under way, the answer is from the last one, moved along with the edits.
//
// The scanner has no tree, so the code in a string counts as the string, and a
// regular expression as code.
static int SynHlSyntaxContexts(void* data, Selection range, Arena* a,
                               SyntaxContextRange** out) {
    auto* hl = (SyntaxInputHighlighter*)data;
    *out = nullptr;
    if (!hl->parsed || hl->runsAreLost) return -1;
    int first = SynHlFirstRun(hl, range.start);
    int end = first;
    while (end < len(hl->runs) && hl->runs[end].lo < range.end) end++;
    if (end == first) return 0;
    auto* contexts = (SyntaxContextRange*)Alloc(
        a, (int)sizeof(SyntaxContextRange) * (end - first));
    Str text = InputValue(hl->owner);
    int n = 0;
    for (int i = first; i < end; i++) {
        const HlRun& run = hl->runs[i];
        SyntaxContext context = SyntaxContext::String;
        if (run.tok == SyntaxTok::Comment) {
            context = SyntaxContext::Comment;
        } else if (run.tok == SyntaxTok::Property) {
            // The key of a JSON object is a string too.
            char quote = run.lo < len(text) ? text.s[run.lo] : 0;
            if (quote != '"' && quote != '\'') continue;
        } else if (run.tok != SyntaxTok::String) {
            continue;
        }
        contexts[n].range = {std::max(run.lo, range.start),
                             std::min(run.hi, range.end)};
        contexts[n].context = context;
        n++;
    }
    *out = contexts;
    return n;
}

static void SynHlDrop(void* data) {
    auto* hl = (SyntaxInputHighlighter*)data;
    SynHlCancelFlight(hl);
    delete hl;
}

// input_highlighter_factory: what the factory answers for a language this
// tree can scan. Installed onto the state the first time the facade renders
// with a language, retargeted when the language changes, dropped when there
// is none — upstream returns None from the factory then, and an editor with
// no highlighter neither styles nor folds.
static SyntaxInputHighlighter* SynHlEnsure(InputState* s, SyntaxLang lang) {
    if (lang == SyntaxLangNone) {
        if (s->highlighter.drop) {
            s->highlighter.drop(s->highlighter.data);
        }
        s->highlighter = InputHighlighter{};
        return nullptr;
    }
    if (s->highlighter.data && s->highlighter.update == &SynHlUpdate) {
        auto* hl = (SyntaxInputHighlighter*)s->highlighter.data;
        if (hl->lang == lang) return hl;
    }
    if (s->highlighter.drop) {
        s->highlighter.drop(s->highlighter.data);
    }
    auto* hl = new SyntaxInputHighlighter();
    hl->lang = lang;
    hl->owner = s;
    s->highlighter.data = hl;
    s->highlighter.language = &SynHlLanguage;
    s->highlighter.update = &SynHlUpdate;
    s->highlighter.updateBatch = &SynHlUpdateBatch;
    s->highlighter.styles = &SynHlStyles;
    s->highlighter.foldRanges = &SynHlFoldRanges;
    s->highlighter.syntaxContexts = &SynHlSyntaxContexts;
    s->highlighter.drop = &SynHlDrop;
    return hl;
}

// The resolver the facade projects into styles(): capture names looked up
// in the scanner's palette, the same table SemanticTokColor answers from —
// what registry.rs's HighlightTheme is here.
struct SynHlResolver {
    ThemeMode mode = ThemeMode::Light;
    Rgba foreground = {};
};

static bool SynHlResolveStyle(void* data, Str name, TextSpan* out) {
    auto* r = (SynHlResolver*)data;
    Rgba c;
    if (!HighlightNameColor(name, r->mode, r->foreground, &c)) {
        return false;
    }
    *out = TextSpan{};
    out->color = c;
    return true;
}

// "#rrggbb" / "#rrggbbaa".
static bool ParseHighlightHex(Str s, Rgba* out) {
    if (!out || !s.s || s.s[0] != '#') {
        return false;
    }
    int n = len(s);
    if (n != 7 && n != 9) {
        return false;
    }
    return RgbaParseHexDigits(Str(s.s + 1, n - 1), out);
}

// StatusColors reads the active theme's highlight object. A missing key, or
// one this tree cannot parse, uses the palette fallback.
static Rgba HighlightStatus(const App* app, const char* key, Rgba fallback) {
    if (!app) {
        return fallback;
    }
    const ThemeConfig* cfg =
        ThemeRegistryFind(app, ThemeRegistryActive(app, ThemeGet(app)));
    const JsonValue* value =
        cfg && cfg->highlight ? JsonGet(cfg->highlight, key) : nullptr;
    Rgba parsed;
    if (value && ParseHighlightHex(JsonString(value), &parsed)) {
        return parsed;
    }
    return fallback;
}

Rgba HighlightStatusCreated(const App* app) {
    return HighlightStatus(app, "created", ThemeNow(app).success);
}

Rgba HighlightStatusModified(const App* app) {
    return HighlightStatus(app, "modified", ThemeNow(app).warning);
}

Rgba HighlightStatusDeleted(const App* app) {
    return HighlightStatus(app, "deleted", ThemeNow(app).danger);
}

// The names a semantic token carries, resolved with the same table.
static bool SemanticTokColor(Ctx* cx, Str name, Rgba* out) {
    const Theme& th = ThemeNow(cx->app);
    return HighlightNameColor(name, ThemeGet(cx->app), th.foreground, out);
}

// The semantic tokens a provider published, over the document, as runs the
// rows slice out of — the same shape the language's own captures come in.
static int SemanticSpans(Ctx* cx, InputState* state, Str text, TextSpan* out,
                         int cap) {
    if (!state || len(state->semanticTokens) == 0 || !text.s) {
        return 0;
    }
    const int kWindow = std::min(1024, len(state->semanticTokens));
    auto* window =
        (SemanticRange*)Alloc(cx->a, (int)sizeof(SemanticRange) * kWindow);
    if (!window) {
        return 0;
    }
    // Rust windows to what is on screen; the rows here are built from spans
    // over the whole document, so the whole document is the window.
    int n = SemanticTokensForRange(state->semanticTokens.els,
                                   len(state->semanticTokens), text,
                                   Selection{0, len(text)}, window, kWindow);
    int m = 0;
    for (int i = 0; i < n && m < cap; i++) {
        Rgba c;
        if (!SemanticTokColor(cx, window[i].name, &c)) {
            continue;
        }
        out[m].lo = window[i].range.start;
        out[m].hi = window[i].range.end;
        out[m].color = c;
        out[m].bg = Rgba8(0, 0, 0, 0);
        out[m].underline = false;
        out[m].wavy = false;
        m++;
    }
    return m;
}

Highlighter* Highlighter::Diagnostics(const Diagnostic* items, int n) {
    diagnostics = items;
    nDiagnostics = n;
    return this;
}

Highlighter* Highlighter::Folding(bool v) {
    folding = v;
    return this;
}

Highlighter* Highlighter::Searchable(bool v) {
    searchable = v;
    return this;
}

static EditorLineNumberLayout MeasureEditorGutterStyle(
    Ctx* cx, const void* data, int digits, float bodyFont, uint16_t bodyWord,
    float lineH) {
    const auto* style = (const GutterStyle*)data;
    EditorLineNumberLayout layout;
    layout.gap = style && style->hasGap
                     ? std::max(0.f, style->gapInRems ? Rems(cx, style->gap)
                                                      : style->gap)
                     : 6.f;
    if (digits == 0) return layout;
    layout.font = bodyFont;
    layout.fontWord = bodyWord;
    if (style && style->hasFontFamily) {
        uint8_t family = FontFamilyIntern(style->fontFamily);
        layout.fontWord =
            (uint16_t)((bodyWord & ~kFontFamilyMask) | FontFamilyBits(family));
    }
    if (style && style->hasFontSize && style->fontSize > 0) {
        layout.font = style->fontSizeInRems
                          ? FontPx(cx, Rems(cx, style->fontSize))
                          : FontPx(cx, style->fontSize);
    }
    layout.width =
        InputMeasureLineNumberLane(cx, digits, layout.font, layout.fontWord);
    if (layout.font != bodyFont || layout.fontWord != bodyWord) {
        layout.baselineOffset =
            InputLineNumberBaseline(cx, bodyFont, bodyWord, lineH) -
            InputLineNumberBaseline(cx, layout.font, layout.fontWord, lineH);
    }
    return layout;
}

static El* RenderEditorGutterNumber(Ctx* cx, const void* data, int number,
                                    bool active,
                                    const EditorLineNumberLayout& layout,
                                    float lineH) {
    const auto* style = (const GutterStyle*)data;
    const Theme& theme = ThemeNow(cx->app);
    Rgba color = active ? theme.foreground : theme.mutedFg;
    if (style && active && style->hasActiveLineNumberColor) {
        color = style->activeLineNumberColor;
    } else if (style && !active && style->hasLineNumberColor) {
        color = style->lineNumberColor;
    }
    return InputRenderLineNumber(cx, number, color, layout, lineH);
}

El* Highlighter::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    if (state) {
        state->searchable = searchable;
        state->drawsOverlays = true;
    }
    InputEditorStyle style;
    style.foreground = th.foreground;
    style.mutedForeground = th.mutedFg;
    style.lineNumbers = {gutterStyle, MeasureEditorGutterStyle,
                         RenderEditorGutterNumber};
    style.foldLabel = Tr("Input.Fold");
    style.unfoldLabel = Tr("Input.Unfold");
    style.caret = th.caret;
    style.selection = RgbaOpacity(th.selection, 0.4f);
    // theme.mono_font_size, which is 13 rather than the 12 this drew at: a
    // narrower row is a row that does not soft-wrap where Rust's does. A
    // caller that set a size of its own refines over it, and the rows follow
    // that size — Rust's `line_height(relative(1.5))` on the editor.
    style.fontSize = fontSize > 0 ? fontSize : 13;
    // .font_family(theme.mono_font_family).text_size(theme.mono_font_size),
    // and a caller's own family refining over it. The mono flag keeps the
    // platform's monospace face for a family that is not installed.
    style.mono = true;
    style.fontFamily =
        FontFamilyIntern(len(fontFamily) > 0 ? fontFamily : th.monoFontFamily);
    const ThemeConfig* highlightCfg =
        ThemeHighlightConfig(cx->app, ThemeGet(cx->app));
    Rgba highlight = {};
    // wasm_stub.rs: these keys were dropped until they carried the same
    // serde names as registry.rs. A theme that omits one keeps the
    // fallback this editor already used.
    if (activeLine) {
        style.activeLine =
            ThemeHighlightColor(highlightCfg, "editor.active_line.background",
                                &highlight)
                ? highlight
                : RgbaOpacity(th.accent, 0.4f);
    }
    if (ThemeHighlightColor(highlightCfg, "editor.invisible", &highlight)) {
        style.hasWhitespace = true;
        style.whitespace = highlight;
    }
    if (indentGuides) {
        style.indentGuide = RgbaOpacity(th.border, 0.85f);
        style.activeIndentGuide = RgbaOpacity(th.mutedFg, 0.6f);
        if (state) style.indentWidth = InputIndentTabSize(state).tabSize;
    }
    // EditorStyle::diagnostics — theme.danger, warning, info and the muted
    // foreground a hint is drawn in.
    // highlighter/registry.rs's own defaults for the status colours a
    // diagnostic is drawn in.
    // hover_definition_style: Rust takes `link_text` out of the highlight
    // theme, which this tree's scanner palette has no entry for — the UI
    // theme's link colour is the same blue a Link is drawn in.
    style.linkText = th.blue;
    // What a ghost line covers the row under it with. editor.background
    // wins when the theme names it; otherwise the UI background.
    style.background =
        ThemeHighlightColor(highlightCfg, "editor.background", &highlight)
            ? highlight
            : th.background;
    style.diagnostics.error = th.red;
    style.diagnostics.warning = th.yellow;
    style.diagnostics.info = th.blue;
    style.diagnostics.hint = th.cyan;
    if (state) {
        // The set the caller published, kept on the state so the row builder
        // and a hover both read the same one.
        VecClear(state->diagnostics);
        for (int i = 0; i < nDiagnostics; i++) {
            InputPushDiagnostic(state, diagnostics[i]);
        }
    }
    if (state) {
        // This façade is Rust's code editor — the highlighter is bound to
        // an EditorState, whose LayoutMode is CodeEditor — so it is what
        // says so, rather than every caller having to.
        state->mode.kind = LayoutModeKind::CodeEditor;
        InputSetFolding(state, nullptr, nullptr, folding);
    }
    Str text = state ? InputValue(state) : Str{};
    if (state) {
        // drive_highlighter: install the implementation for the language,
        // project the palette onto it, and hand over the edit envelope the
        // text funnels recorded. The call is gated on docVersion — the
        // flat-buffer spelling of upstream update()'s text-equality
        // early-out — so driving it every render costs nothing.
        SyntaxInputHighlighter* hl = SynHlEnsure(state, lang);
        if (hl) {
            hl->mode = ThemeGet(cx->app);
            hl->foreground = th.foreground;
            if (!hl->valid || hl->version != state->docVersion) {
                if (hl->lexDueVersion != state->docVersion) {
                    InputDriveHighlighter(state, folding);
                }
                if (!hl->valid) SynHlSchedule(hl, text, cx);
            }
            if (state->hasPendingEdit) {
                // A re-scan in flight answers for these edits.
                InputSkipHighlighterEdits(state);
            }
            if (folding) {
                FoldRange* ranges = nullptr;
                int nRanges = state->highlighter.FoldRanges(
                    text, Selection{0, len(text)}, a, &ranges);
                InputSetFoldCandidates(state, ranges, nRanges);
            }
            // highlight_styles: how the element resolves what the
            // highlighter answers, projected fresh each render the way
            // crates/ui projects the whole editor style.
            auto* resolver = ArenaNew<SynHlResolver>(a);
            resolver->mode = hl->mode;
            resolver->foreground = th.foreground;
            style.highlightStyles.data = resolver;
            style.highlightStyles.style = &SynHlResolveStyle;
        }
    }
    // The decoration collection the element lays over what the highlighter
    // answers: the semantic tokens first, the caller's runs over them.
    // element.rs combine_highlights keeps the active layers in input order
    // and a later layer wins, which is the order InputComposeSpans applies.
    // What the server said wins, which is what the protocol means by layering
    // semantic tokens over a lexer. The syntax runs no longer pass through
    // this list — the element queries the highlighter for the visible range
    // (Textarea::New) — so the cap bounds only the decorations, which are
    // tens of runs, never a document's worth.
    const int kMaxSpans = 4096;
    int semanticCap = state ? std::min(1024, len(state->semanticTokens)) : 0;
    int cap = nDecorations > 0
                  ? std::min(kMaxSpans, 2 * (semanticCap +
                                             std::min(kMaxSpans, nDecorations)))
                  : semanticCap;
    auto* spans =
        cap > 0 ? (TextSpan*)Alloc(a, (int)sizeof(TextSpan) * cap) : nullptr;
    int n = spans ? SemanticSpans(cx, state, text, spans, semanticCap) : 0;
    if (nDecorations > 0 && spans) {
        auto* tmp = (TextSpan*)Alloc(a, (int)sizeof(TextSpan) * cap);
        if (tmp) {
            n = InputComposeSpans(spans, n, decorations, nDecorations, cap,
                                  tmp);
        }
    }
    style.spans = n > 0 ? spans : nullptr;
    style.nSpans = n;
    // layout_search_matches: the matches are painted while the session is
    // active, whether the built-in panel is showing or a custom UI set the
    // query without it.
    if (state && SearchSessionIsActive(&state->search)) {
        const SearchMatcher* m = &state->search.matcher;
        style.matches = m->ranges.els;
        style.nMatches = len(m->ranges);
        style.currentMatch = SearchMatcherIndex(m);
        style.matchBg = RgbaOpacity(th.warning, 0.35f);
        style.currentMatchBg = RgbaOpacity(th.warning, 0.75f);
    }
    // The rows are virtualized against the box they scroll in, and paint only
    // learns its height a frame later; the builder knows it now.
    if (state && h > 0) {
        float vh = h - editorPad.top - editorPad.bottom;
        InputRevealCaretOnResize(state, state->viewW, vh, state->lastLineH);
        state->viewH = vh;
    }
    // The wash under the caret's row reaches over the left padding too.
    style.activeLineBleedL = editorPad.left;
    El* editor = gpui::Editor::New(cx, state, style);
    // The stretch moves the text inside the frame. The bar stays put.
    float stretch = InputBouncePaint(state, cx->win);
    if (stretch != 0) editor->PaintOffset(0, stretch);
    bool padded = editorPad.left != 0 || editorPad.right != 0 ||
                  editorPad.top != 0 || editorPad.bottom != 0;
    El* scroller = editor;
    if (padded && h <= 0) {
        // The rows' own column reports where the text is, so the room goes
        // around it rather than into it.
        scroller = Div(a)
                       ->FlexCol()
                       ->W(kFill)
                       ->PadL(editorPad.left)
                       ->PadR(editorPad.right)
                       ->PadT(editorPad.top)
                       ->PadB(editorPad.bottom)
                       ->Child(editor);
    }
    if (h > 0) {
        // The scroll handle is the editor's: the rows slide under this box as
        // the caret moves, and the wheel moves them too. ScrollFromPath is
        // what the thumb drag looks the box up by next frame — without it
        // scrollId stays 0 and a grab does not move. A field that wraps has
        // nothing to reach sideways; one that does not is as wide as its
        // longest row, the way Textarea::IntoEl hangs ScrollX off !softWrap.
        scroller = InputBase::New(cx, id, true, AccessibilityRole::None)
                       ->BindInputText(state)
                       ->FlexCol()
                       ->W(kFill)
                       ->H(h)
                       ->ClipY()
                       ->ScrollY(InputLayoutScrollY(state))
                       ->ScrollFromPath()
                       // The rows own the tab stop. PathId makes this frame
                       // focusable, and Tab would otherwise land here before
                       // the editor, the way an Input frame stays out of the
                       // order with TabStop(false).
                       ->TabStop(false);
        if (state && !state->softWrap) {
            scroller->ScrollX(state->scrollX);
        }
        if (state && state->scrollbarRenderer) {
            scroller->prePaint = &EditorScrollbarPrePaint;
        }
        scroller->Child(editor);
        if (padded) {
            scroller->PadL(editorPad.left)
                ->PadR(editorPad.right)
                ->PadT(editorPad.top)
                ->PadB(editorPad.bottom);
        }
    }
    // Signature help goes first, so a completion menu over it stays on top.
    El* signatureHelp = SignatureHelpPopover::New(cx, state)->IntoEl();
    El* completionMenu = CompletionMenu::New(cx, state)->IntoEl();
    if (!completionMenu) {
        completionMenu = CodeActionMenu::New(cx, state)->IntoEl();
    }

    El* diagPopover = nullptr;
    if (state) {
        diagPopover = DiagnosticPopover::New(cx, state, state->hoverDiagnostic)
                          ->IntoEl();
        if (!diagPopover && state->hoverDiagnostic < 0) {
            diagPopover = HoverPopover::New(cx, state, state->hoverRange,
                                            state->hoverText)
                              ->IntoEl();
        }
    }
    El* renamePopover = RenamePopover::New(cx, state)->IntoEl();
    // Hover, diagnostic, completion, code-action and rename popovers place
    // themselves from window geometry. A zero-size absolute box keeps
    // them out of flex flow, so a row gap cannot narrow the text while
    // one is open.
    El* floating = nullptr;
    if (signatureHelp || completionMenu || diagPopover || renamePopover) {
        floating = Div(a)->Absolute()->Top(0)->Left(0)->W(0)->H(0);
        if (signatureHelp) floating->Child(signatureHelp);
        if (completionMenu) floating->Child(completionMenu);
        if (diagPopover) floating->Child(diagPopover);
        if (renamePopover) floating->Child(renamePopover);
    }
    if (completionMenu) {
        El* box = Div(a)->FlexCol()->W(kFill)->Child(scroller);
        if (floating) box->Child(floating);
        if (!searchable) {
            return box;
        }
        // `v_flex().size_full().children(search_panel)` -- the bar is a
        // sibling of the editor under a box that names itself nothing, and
        // upstream's `.id("search-panel")` is a bare constant because the
        // panel is a view of its own and rendering an entity pushes its
        // identity on the stack. The port has no entity to push, so the
        // editor's name is what stands in for it.
        El* frame = Div(a)->FlexCol()->W(kFill);
        return frame
            ->Child(SearchPanel::New(cx, StrDup(a, fmt("%s-search", id)), state)
                        ->IntoEl(frame))
            ->Child(box);
    }
    if (!searchable) {
        if (floating) {
            return Div(a)->FlexCol()->W(kFill)->Child(scroller)->Child(
                floating);
        }
        return scroller;
    }
    // The bar sits over the rows and takes its height off them, the way
    // Rust's overlay docks it at the top of the input.
    El* box = Div(a)->FlexCol()->W(kFill);
    box->Child(SearchPanel::New(cx, StrDup(a, fmt("%s-search", id)), state)
                   ->IntoEl(box))
        ->Child(scroller);
    if (floating) {
        box->Child(floating);
    }
    return box;
}

} // namespace component
} // namespace gpui
