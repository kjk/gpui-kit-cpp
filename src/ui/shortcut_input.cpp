#include "ui/shortcut_input.h"

#include "ui/styled.h"

namespace gpui {

namespace component {

static const char* kShortcutInputContext = "ShortcutInput";

static void KeystrokeFree(Keystroke* stroke) {
    if (!stroke) {
        return;
    }
    StrFree(stroke->key);
    *stroke = {};
}

static void KeystrokeOwn(Keystroke* dst, Keystroke src) {
    KeystrokeFree(dst);
    *dst = src;
    dst->key = StrDup(src.key);
}

static bool KeystrokeSame(bool hasA, const Keystroke& a, bool hasB,
                          const Keystroke& b) {
    if (hasA != hasB) {
        return false;
    }
    return !hasA || a == b;
}

static bool IsModifierName(Str key) {
    return StrEq(key, "shift") || StrEq(key, "control") || StrEq(key, "alt") ||
           StrEq(key, "platform") || StrEq(key, "function");
}

static bool ModifiersSubset(Modifiers next, Modifiers held) {
    return (!next.control || held.control) && (!next.alt || held.alt) &&
           (!next.shift || held.shift) && (!next.platform || held.platform) &&
           (!next.function || held.function);
}

static bool ModifiersEq(Modifiers a, Modifiers b) {
    return a.control == b.control && a.alt == b.alt && a.shift == b.shift &&
           a.platform == b.platform && a.function == b.function;
}

static Modifiers ModifiersOr(Modifiers a, Modifiers b) {
    Modifiers out;
    out.control = a.control || b.control;
    out.alt = a.alt || b.alt;
    out.shift = a.shift || b.shift;
    out.platform = a.platform || b.platform;
    out.function = a.function || b.function;
    return out;
}

// The keystroke a key event records. Shift+1 is "!" and leaves Shift out.
static Keystroke KeystrokeFromEvent(int vk, Modifiers modifiers) {
    Keystroke out;
    out.ctrl = modifiers.control;
    out.alt = modifiers.alt;
    out.shift = modifiers.shift;
    out.platform = modifiers.platform;
    out.function = modifiers.function;
    Str plain = KeyName(vk);
    Str named = KeyNameForStroke(vk, modifiers.shift);
    out.key = named;
    if (modifiers.shift && !StrEq(named, plain)) {
        out.shift = false;
    }
    return out;
}

enum class RecordedKind : uint8_t {
    Shortcut,
    Clear,
    Cancel,
    FocusMove,
    Nothing
};

static RecordedKind RecordedOf(const Keystroke& stroke) {
    bool otherThanShift =
        stroke.ctrl || stroke.alt || stroke.platform || stroke.function;
    if (IsModifierName(stroke.key)) {
        return RecordedKind::Nothing;
    }
    if (StrEq(stroke.key, "tab") && !otherThanShift) {
        return RecordedKind::FocusMove;
    }
    if (StrEq(stroke.key, "escape") && !stroke.ctrl && !stroke.alt &&
        !stroke.shift && !stroke.platform && !stroke.function) {
        return RecordedKind::Cancel;
    }
    if ((StrEq(stroke.key, "backspace") || StrEq(stroke.key, "delete")) &&
        !stroke.ctrl && !stroke.alt && !stroke.shift && !stroke.platform &&
        !stroke.function) {
        return RecordedKind::Clear;
    }
    return RecordedKind::Shortcut;
}

static bool ParseOwned(Str spec, Keystroke* out) {
    Arena* a = ArenaNew();
    Keystroke parsed;
    bool ok = a && KeystrokeParse(a, spec, &parsed);
    if (ok) {
        KeystrokeOwn(out, parsed);
    }
    ArenaDelete(a);
    return ok;
}

Entity<ShortcutInputState> ShortcutInputState::New(App* app, Window* win) {
    Entity<ShortcutInputState> out = EntityNewState<ShortcutInputState>(app);
    ShortcutInputState* self = out.Get(app);
    if (!self) {
        return out;
    }
    self->self = out;
    self->app = app;
    self->win = win;
    self->focus = FocusHandleNew(app);
    self->interceptor = ListenTo(out, &ShortcutInputState::OnKeystroke);
    AppInterceptKeystrokes(app, self->interceptor);
    if (win) {
        self->blur = WindowOnBlur(win, self->focus,
                                  ListenTo(out, &ShortcutInputState::OnBlur));
    }
    return out;
}

ShortcutInputState::~ShortcutInputState() {
    if (app) {
        AppRemoveKeystrokeInterceptor(app, interceptor);
    }
    if (win && blur.IsValid()) {
        WindowUnsubscribeBlur(win, blur);
    }
    KeystrokeFree(&value);
    KeystrokeFree(&heldKey);
}

void ShortcutInputState::DefaultValue(Keystroke stroke) {
    KeystrokeOwn(&value, stroke);
    hasValue = len(value.key) > 0;
}

void ShortcutInputState::DefaultValue(Str spec) {
    Keystroke parsed;
    if (ParseOwned(spec, &parsed)) {
        DefaultValue(parsed);
        KeystrokeFree(&parsed);
    }
}

const Keystroke* ShortcutInputState::Value() const {
    return hasValue ? &value : nullptr;
}

void ShortcutInputState::SetValue(const Keystroke* stroke, Ctx* cx) {
    if (stroke && len(stroke->key) > 0) {
        KeystrokeOwn(&value, *stroke);
        hasValue = true;
    } else {
        KeystrokeFree(&value);
        hasValue = false;
    }
    if (cx) {
        NotifyEntity(cx->app, self.id, cx->win);
    }
}

void ShortcutInputState::SetValue(Str spec, Ctx* cx) {
    if (len(spec) == 0) {
        SetValue(nullptr, cx);
        return;
    }
    Keystroke parsed;
    if (ParseOwned(spec, &parsed)) {
        SetValue(&parsed, cx);
        KeystrokeFree(&parsed);
    }
}

static void Record(ShortcutInputState* self, Ctx* cx, bool has,
                   Keystroke stroke) {
    if (KeystrokeSame(self->hasValue, self->value, has, stroke)) {
        return;
    }
    if (has) {
        KeystrokeOwn(&self->value, stroke);
        self->hasValue = true;
    } else {
        KeystrokeFree(&self->value);
        self->hasValue = false;
    }
    ShortcutInputEvent ev;
    ev.hasValue = self->hasValue;
    ev.value = self->value;
    EntityEmit(cx->app, cx->win, self->self, &ev);
    NotifyEntity(cx->app, self->self.id, cx->win);
}

void ShortcutInputState::OnKeystroke(ShortcutInputState* self, Ctx* cx,
                                     const KeystrokeEvent* ev) {
    if (!self || !cx || !ev || !cx->win) {
        return;
    }
    // A handle stays focused after its element is disabled or leaves the
    // window. The rendered key context tells that the input is still there.
    if (!FocusHandleIsFocused(cx->win, self->focus) ||
        WindowInnermostKeyContext(cx->win) !=
            KeyContextOf(Str(kShortcutInputContext))) {
        return;
    }
    Modifiers mods = ev->modifiers;
    Keystroke stroke = KeystrokeFromEvent(ev->key, mods);
    RecordedKind kind = RecordedOf(stroke);
    if (kind == RecordedKind::FocusMove) {
        return;
    }
    ((KeystrokeEvent*)ev)->propagate = false;
    bool repeat =
        self->hasHeld && (self->modifierReleased ||
                          (StrEq(self->heldKey.key, stroke.key) &&
                           ModifiersSubset(mods, self->heldModifiers)));
    if (kind == RecordedKind::Nothing || repeat) {
        return;
    }
    KeystrokeOwn(&self->heldKey, stroke);
    self->heldModifiers =
        cx->win ? ModifiersOr(cx->win->modifiers, mods) : mods;
    self->modifierReleased = false;
    self->hasHeld = true;
    if (kind == RecordedKind::Shortcut) {
        Record(self, cx, true, stroke);
    } else if (kind == RecordedKind::Clear) {
        Record(self, cx, false, {});
    } else if (kind == RecordedKind::Cancel) {
        WindowSetFocusId(cx->win, 0);
    }
}

void ShortcutInputState::OnBlur(ShortcutInputState* self, Ctx*,
                                const FocusHandle*) {
    if (!self) {
        return;
    }
    self->hasHeld = false;
    self->modifierReleased = false;
    KeystrokeFree(&self->heldKey);
}

void ShortcutInputState::OnKeyUp(ShortcutInputState* self, Ctx*,
                                 const KeyEvent*) {
    if (!self) {
        return;
    }
    self->hasHeld = false;
    self->modifierReleased = false;
    KeystrokeFree(&self->heldKey);
}

void ShortcutInputState::OnModifiersChanged(ShortcutInputState* self, Ctx*,
                                            const ModifiersChangedEvent* ev) {
    if (!self || !ev || !self->hasHeld) {
        return;
    }
    // AppKit sends no key up while Command is held, so any change ends the
    // hold of such a key.
    if (self->heldModifiers.platform ||
        !ModifiersSubset(ev->modifiers, self->heldModifiers)) {
        self->hasHeld = false;
        self->modifierReleased = false;
        KeystrokeFree(&self->heldKey);
        return;
    }
    if (!ModifiersEq(ev->modifiers, self->heldModifiers)) {
        self->modifierReleased = true;
    }
    self->heldModifiers = ev->modifiers;
}

void ShortcutInputState::OnMouseDownOut(ShortcutInputState* self, Ctx* cx,
                                        const MouseDownEvent*) {
    if (!self || !cx || !cx->win) {
        return;
    }
    // The press may have moved the focus already.
    if (FocusHandleIsFocused(cx->win, self->focus)) {
        WindowSetFocusId(cx->win, 0);
    }
}

void ShortcutInputState::OnAccessibilityClick(ShortcutInputState* self, Ctx* cx,
                                              const ClickEvent*) {
    if (self && cx && cx->win) {
        FocusHandleFocus(cx->win, self->focus);
    }
}

void ShortcutInputState::OnDeferredBlur(ShortcutInputState* self, Ctx* cx,
                                        const TickEvent*) {
    if (self && cx && cx->win && FocusHandleIsFocused(cx->win, self->focus)) {
        WindowSetFocusId(cx->win, 0);
    }
}

ShortcutInput* ShortcutInput::New(Ctx* cx, Entity<ShortcutInputState> state) {
    Arena* a = cx->a;
    ShortcutInput* s = ArenaNew<ShortcutInput>(a);
    s->a = a;
    s->cx = cx;
    s->state = state;
    return s;
}

ShortcutInput* ShortcutInput::Placeholder(Str text) {
    placeholder = text;
    return this;
}

ShortcutInput* ShortcutInput::AccessibilityLabel(Str label) {
    accessibilityLabel = label;
    return this;
}

ShortcutInput* ShortcutInput::Disabled(bool v) {
    disabled = v;
    return this;
}

ShortcutInput* ShortcutInput::WithSize(UiSize s) {
    size = s;
    return this;
}

ShortcutInput* ShortcutInput::W(float px) {
    width = px;
    hasWidth = true;
    return this;
}

El* ShortcutInput::IntoEl() {
    const Theme& th = ThemeNow(cx->app);
    ShortcutInputState* st = state.Get(cx);
    bool isFocused = st && FocusHandleIsFocused(cx->win, st->focus);
    bool focused = isFocused && !disabled;
    if (isFocused && disabled && st) {
        WindowPost(cx->win,
                   ListenTo(state, &ShortcutInputState::OnDeferredBlur));
    }

    El* el = Div(a)
                 ->Click(state.id.index + 1)
                 ->Role(AccessibilityRole::Button)
                 ->FlexRowDir(cx->app)
                 ->ItemsCenter()
                 ->W(hasWidth ? width : kFill);
    UiInputH(cx, el, size);
    UiInputPadX(el, size);
    UiInputTextSize(el, size);
    el->Radius(th.radius)
        ->Bg(th.inputBg)
        ->Border(1, focused ? th.ring : th.inputBorder)
        ->Fg(st && st->hasValue ? th.foreground : th.mutedFg);
    if (len(accessibilityLabel) > 0) {
        el->AriaLabel(accessibilityLabel);
    }
    if (st && st->hasValue) {
        char buf[64];
        int n = KbdFormat(st->value, buf, (int)sizeof(buf));
        el->AriaValue(StrDup(a, Str(buf, n)));
    }
    if (len(placeholder) > 0) {
        el->AriaPlaceholder(placeholder);
    }
    if (disabled) {
        el->Opacity(kDisabledOpacity)->AriaDisabled(true);
    } else if (st) {
        el->KeyContext(Str(kShortcutInputContext))
            ->TrackFocus(st->focus)
            ->FocusOnPress(true)
            ->OnKeyUp(ListenTo(state, &ShortcutInputState::OnKeyUp))
            ->OnModifiersChanged(
                ListenTo(state, &ShortcutInputState::OnModifiersChanged))
            ->OnAccessibilityDefault(
                ListenTo(state, &ShortcutInputState::OnAccessibilityClick));
    }
    if (focused && st) {
        el->OnMouseDownOut(ListenTo(state, &ShortcutInputState::OnMouseDownOut))
            ->FocusRing(true);
    }
    El* text = Div(a)->MinW(0)->Truncate();
    if (st && st->hasValue) {
        text->Child(Kbd::New(cx, st->value)->Appearance(false)->IntoEl());
    } else if (len(placeholder) > 0) {
        text->Child(TextEl(a, placeholder));
    }
    el->Child(text);
    return el;
}

} // namespace component
} // namespace gpui
