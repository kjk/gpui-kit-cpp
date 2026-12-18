#include "gpui/driver.h"

#include "base/json.h"
#include "gpui/accessibility_roles.h"
#include "gpui/driver_recording.h"
#include "gpui/platform.h"
#include "gpui/test_app.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

namespace gpui {

DriverLaunchResult DriverLaunchDecide(DriverBuildFacts build, Str mode) {
    Str trimmed = StrTrim(mode);
    DriverLaunchResult out;
    if (!trimmed.s || len(trimmed) == 0) return out;
    if (!build.driver) return out;
    if (!build.debugAssertions && !build.driverInRelease) {
        out.kind = DriverLaunchKind::Refused;
        return out;
    }
    if (StrEq(trimmed, StrL("stdin"))) {
        out.kind = DriverLaunchKind::Stdin;
        return out;
    }
    if (StrStartsWith(trimmed, StrL("socket:"))) {
        Str path(trimmed.s + 7, len(trimmed) - 7);
        if (len(path) == 0) {
            out.kind = DriverLaunchKind::Invalid;
            return out;
        }
        out.kind = DriverLaunchKind::Socket;
        out.socketPath = path;
        return out;
    }
    out.kind = DriverLaunchKind::Invalid;
    return out;
}

void DriverNoteReleaseRefusal() {
    const char* raw = getenv("GPUI_KIT_DRIVER");
    if (!raw || !raw[0]) return;
    static bool noted = false;
    if (noted) return;
    noted = true;
    logf(
        "gpui-kit driver: GPUI_KIT_DRIVER is ignored outside debug builds; "
        "defining GPUI_DRIVER_IN_RELEASE lets a release build start it\n");
}

struct DriverTokens {
    ArenaVec<Str> words;
    int next = 0;

    Str Peek(int ahead = 0) const {
        int at = next + ahead;
        return at < len(words) ? words[at] : Str{};
    }

    Str Take() {
        Str token = Peek();
        if (token.s) next++;
        return token;
    }
};

static bool DriverIsSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' ||
           c == '\f';
}

static bool DriverTokenize(Arena* arena, Str line, DriverTokens* tokens) {
    int at = 0;
    while (at < len(line)) {
        while (at < len(line) && DriverIsSpace(line.s[at])) at++;
        if (at == len(line)) break;
        StrBuilder word(arena);
        while (at < len(line) && !DriverIsSpace(line.s[at])) {
            char c = line.s[at++];
            if (c != '"' && c != '\'') {
                word.AppendChar(c);
                continue;
            }
            char quote = c;
            while (at < len(line) && line.s[at] != quote) {
                c = line.s[at++];
                if (quote == '"' && c == '\\' && at < len(line)) {
                    c = line.s[at++];
                    if (c == 'n') c = '\n';
                    if (c == 't') c = '\t';
                }
                word.AppendChar(c);
            }
            if (at == len(line)) return false;
            at++;
        }
        Str value = len(word) ? word.TakeStr() : StrL("");
        if (!tokens->words.Append(arena, value)) return false;
    }
    return true;
}

static bool DriverNumber(Str token, float* value) {
    if (!len(token) || len(token) >= 64) return false;
    char copy[64];
    memcpy(copy, token.s, len(token));
    copy[len(token)] = 0;
    char* end = nullptr;
    float number = strtof(copy, &end);
    if (end != copy + len(token) || !isfinite(number)) return false;
    *value = number;
    return true;
}

static bool DriverIndex(Str token, int* value) {
    if (!len(token)) return false;
    int result = 0;
    for (int i = 0; i < len(token); i++) {
        int digit = token.s[i] - '0';
        if (digit < 0 || digit > 9 || result > (INT32_MAX - digit) / 10) {
            return false;
        }
        result = result * 10 + digit;
    }
    *value = result;
    return true;
}

struct DriverSelector {
    Str id;
    Str label;
    Str role;
    Str within;
    int nth = -1;
};

struct DriverTarget {
    DriverSelector selector;
    Point position = {};
    bool hasPosition = false;
};

static Str DriverOption(Str token, Str prefix) {
    if (!StrStartsWith(token, prefix)) return {};
    return Str(token.s + len(prefix), len(token) - len(prefix));
}

static const char* DriverParseSelector(DriverTokens* tokens,
                                       DriverSelector* selector) {
    struct Field {
        Str prefix;
        Str DriverSelector::* slot;
    };
    const Field fields[] = {{StrL("id:"), &DriverSelector::id},
                            {StrL("label:"), &DriverSelector::label},
                            {StrL("role:"), &DriverSelector::role},
                            {StrL("within="), &DriverSelector::within}};
    while (Str word = tokens->Peek()) {
        Str value = DriverOption(word, StrL("nth="));
        if (value.s) {
            if (selector->nth >= 0) break;
            if (!DriverIndex(value, &selector->nth)) {
                return "nth must be a zero-based index";
            }
            tokens->Take();
            continue;
        }
        Str* field = nullptr;
        for (const Field& candidate : fields) {
            value = DriverOption(word, candidate.prefix);
            if (value.s) {
                field = &(selector->*(candidate.slot));
                break;
            }
        }
        if (!field || field->s) break;
        if (len(value) == 0) return "empty selector term";
        *field = value;
        tokens->Take();
    }
    if (!selector->id.s && !selector->label.s && !selector->role.s) {
        return "a selector needs id:, label: or role:";
    }
    return nullptr;
}

static const char* DriverParseTarget(DriverTokens* tokens,
                                     DriverTarget* target) {
    if (DriverNumber(tokens->Peek(), &target->position.x) &&
        DriverNumber(tokens->Peek(1), &target->position.y)) {
        target->hasPosition = true;
        tokens->next += 2;
        return nullptr;
    }
    return DriverParseSelector(tokens, &target->selector);
}

static void DriverError(DriverSession* session, StrBuilder* reply,
                        const char* error) {
    session->failed = true;
    JsonWriter out{reply};
    out.BeginObject();
    out.Bool("ok", false);
    out.String("error", Str(error));
    out.EndObject();
}

static void DriverFrame(Window* win) {
    if (!win || !win->running) return;
    win->driverObserved = true;
    WindowDrawFrameHeadless(win, win->paint.viewW, win->paint.viewH);
    if (win->plat) AppInvalidate(win);
}

static bool DriverNodeVisible(const Window* win, const AccessibilityNode& n) {
    Bounds content = {0, 0, win->paint.viewW, win->paint.viewH};
    Bounds visible = BoundsIntersect(content, n.bounds);
    return visible.w > 0 && visible.h > 0;
}

static Str DriverNormalizedRole(Arena* arena, Str name) {
    if (!name.s) return {};
    StrBuilder text(arena);
    for (int i = 0; i < len(name); i++) {
        char ch = name.s[i];
        if (ch == '-' || ch == '_' || DriverIsSpace(ch)) continue;
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 'a' - 'A');
        text.AppendChar(ch);
    }
    return text.TakeStr();
}

static bool DriverMatches(Arena* arena, const Window* win, int index,
                          const DriverSelector& selector) {
    const AccessibilityNode& node = win->accessibility[index];
    if (selector.id.s && !StrEq(selector.id, node.info.authorId) &&
        !StrEq(selector.id, node.elementName)) {
        return false;
    }
    if (selector.label.s && !StrEq(selector.label, node.info.PlatformName())) {
        return false;
    }
    if (selector.role.s &&
        !StrEq(selector.role,
               DriverNormalizedRole(
                   arena, AccessibilityRoleVariantName(node.info.role)))) {
        return false;
    }
    if (selector.within.s) {
        for (const PaintIdLink* path = node.driverPath; path;
             path = path->parent) {
            if (StrEq(selector.within, path->id)) return true;
        }
        for (int parent = node.parent; parent >= 0;) {
            const AccessibilityNode& ancestor = win->accessibility[parent];
            if (StrEq(selector.within, ancestor.info.authorId)) return true;
            parent = ancestor.parent;
        }
        return false;
    }
    return true;
}

static void DriverMatchesSorted(Arena* arena, const Window* win,
                                DriverSelector selector,
                                ArenaVec<int>* indices) {
    selector.role = DriverNormalizedRole(arena, selector.role);
    for (int i = 0; i < len(win->accessibility); i++) {
        if (!DriverMatches(arena, win, i, selector)) continue;
        Bounds bounds = win->accessibility[i].bounds;
        int j = len(*indices);
        if (!indices->Append(arena, i)) return;
        while (j > 0) {
            Bounds previous = win->accessibility[(*indices)[j - 1]].bounds;
            if (previous.y < bounds.y ||
                (previous.y == bounds.y && previous.x <= bounds.x)) {
                break;
            }
            (*indices)[j] = (*indices)[j - 1];
            j--;
        }
        (*indices)[j] = i;
    }
}

static const char* DriverResolve(Arena* arena, const Window* win,
                                 const DriverTarget& target, bool activates,
                                 Point* at) {
    if (target.hasPosition) {
        *at = target.position;
        return nullptr;
    }
    ArenaVec<int> matches;
    DriverMatchesSorted(arena, win, target.selector, &matches);
    if (!len(matches)) return "no element matches the selector";
    int chosen = target.selector.nth;
    if (chosen >= len(matches)) return "selector index is out of range";
    if (chosen < 0 && len(matches) == 1) chosen = 0;
    if (chosen < 0) {
        for (int i = 0; i < len(matches); i++) {
            if (!DriverNodeVisible(win, win->accessibility[matches[i]]))
                continue;
            if (chosen >= 0)
                return "multiple visible elements match the selector";
            chosen = i;
        }
    }
    if (chosen < 0) return "multiple hidden elements match the selector";
    const AccessibilityNode& node = win->accessibility[matches[chosen]];
    if (!DriverNodeVisible(win, node)) return "the target element is hidden";
    if (activates && node.info.disabled)
        return "the target element is disabled";
    *at = {node.bounds.x + node.bounds.w / 2,
           node.bounds.y + node.bounds.h / 2};
    return nullptr;
}

static void DriverNullableString(JsonWriter* out, const char* key, Str value) {
    if (value.s)
        out->String(key, value);
    else
        out->Null(key);
}

static void DriverElement(Arena* arena, JsonWriter* out, const Window* win,
                          const AccessibilityNode& node) {
    out->BeginObject();
    const auto& info = node.info;
    DriverNullableString(
        out, "role",
        DriverNormalizedRole(arena, AccessibilityRoleVariantName(info.role)));
    DriverNullableString(out, "label", info.PlatformName());
    DriverNullableString(out, "value", WindowAccessibilityTextValue(node));
    out->BeginObject("bounds");
    out->Number("x", node.bounds.x);
    out->Number("y", node.bounds.y);
    out->Number("width", node.bounds.w);
    out->Number("height", node.bounds.h);
    out->EndObject();
    out->Bool("visible", DriverNodeVisible(win, node));
    if (node.focusId)
        out->Bool("focused", win->focusId == node.focusId);
    else
        out->Null("focused");
    out->Bool("disabled", info.disabled);
    out->BeginArray("path");
    ArenaVec<Str> path;
    for (const PaintIdLink* id = node.driverPath; id; id = id->parent) {
        if (id->id.s) path.Append(arena, id->id);
    }
    for (int i = len(path) - 1; i >= 0; i--) {
        out->String(nullptr, path[i]);
    }
    out->EndArray();
    if (info.toggled != AccessibilityToggled::Unset) {
        if (info.toggled == AccessibilityToggled::Mixed)
            out->String("checked", StrL("mixed"));
        else
            out->Bool("checked", info.toggled == AccessibilityToggled::True);
    }
    if (info.hasSelected) out->Bool("selected", info.selected);
    if (info.hasExpanded) out->Bool("expanded", info.expanded);
    out->EndObject();
}

static const char* DriverModifiers(Str list, Modifiers* modifiers) {
    if (!len(list)) return "empty modifier list";
    for (int start = 0; start < len(list);) {
        int end = start;
        while (end < len(list) && list.s[end] != ',') end++;
        Str name(list.s + start, end - start);
        if (StrEq(name, StrL("shift"))) {
            modifiers->shift = true;
        } else if (StrEq(name, StrL("ctrl")) || StrEq(name, StrL("control"))) {
            modifiers->control = true;
        } else if (StrEq(name, StrL("alt")) || StrEq(name, StrL("option"))) {
            modifiers->alt = true;
        } else if (StrEq(name, StrL("cmd")) || StrEq(name, StrL("super"))) {
            modifiers->platform = true;
        } else if (StrEq(name, StrL("secondary"))) {
            if (PlatSecondaryIsCommand())
                modifiers->platform = true;
            else
                modifiers->control = true;
        } else {
            return "unknown modifier";
        }
        start = end + 1;
    }
    return nullptr;
}

struct DriverPointerOptions {
    MouseButton button = MouseButton::Left;
    int count = 0;
    Modifiers mods = {};
};

static const char* DriverParsePointerOptions(DriverTokens* tokens,
                                             DriverPointerOptions* options) {
    while (Str word = tokens->Take()) {
        if (StrEq(word, StrL("left")))
            options->button = MouseButton::Left;
        else if (StrEq(word, StrL("right")))
            options->button = MouseButton::Right;
        else if (StrEq(word, StrL("middle")))
            options->button = MouseButton::Middle;
        else if (Str mods = DriverOption(word, StrL("mods=")); mods.s) {
            if (const char* error = DriverModifiers(mods, &options->mods)) {
                return error;
            }
        } else if (Str count = DriverOption(word, StrL("count=")); count.s) {
            if (!DriverIndex(count, &options->count) || options->count < 1 ||
                options->count > 3) {
                return "click count must be between 1 and 3";
            }
        } else {
            return "unexpected pointer option";
        }
    }
    return nullptr;
}

static void DriverDispatch(Window* win, PlatformInput input) {
    WindowDispatchInput(win, &input);
    TestFlushEffects(win->app);
    DriverFrame(win);
}

static int DriverBeginClick(DriverSession* session, Window* win, Point at,
                            DriverPointerOptions options) {
    double now = TimeNow();
    float dx = at.x - session->lastClick.x;
    float dy = at.y - session->lastClick.y;
    bool repeated = session->pointerWindow == win &&
                    session->lastButton == options.button &&
                    now - session->lastClickAt <= 0.5 &&
                    dx * dx + dy * dy <= 16;
    int count = options.count;
    if (!count) count = repeated ? std::min(session->clickCount + 1, 3) : 1;
    session->pointerWindow = win;
    session->lastClick = at;
    session->lastClickAt = now;
    session->lastButton = options.button;
    session->pressedButton = options.button;
    session->clickCount = count;
    session->pressed = true;
    return count;
}

static const char* DriverPointer(DriverSession* session, Arena* arena,
                                 Window* win, Str verb, DriverTokens* tokens,
                                 JsonWriter* out) {
    DriverTarget target;
    if (const char* error = DriverParseTarget(tokens, &target)) return error;
    DriverPointerOptions options;
    if (const char* error = DriverParsePointerOptions(tokens, &options)) {
        return error;
    }
    bool move = StrEq(verb, StrL("move"));
    bool click = StrEq(verb, StrL("click"));
    bool down = StrEq(verb, StrL("down"));
    Point at;
    if (const char* error =
            DriverResolve(arena, win, target, click || down, &at)) {
        return error;
    }
    if (options.mods.shift || options.mods.control || options.mods.alt ||
        options.mods.platform) {
        WindowModifiersChanged(win, options.mods);
    }
    DriverDispatch(win, InputMouseMove(at.x, at.y, session->pressed,
                                       session->pressedButton, options.mods));
    int count = session->clickCount ? session->clickCount : 1;
    if (click || down) {
        count = DriverBeginClick(session, win, at, options);
        DriverDispatch(win, InputMouseDown(options.button, at.x, at.y,
                                           options.mods, count, false));
    }
    if (!move && !down) {
        session->pressed = false;
        DriverDispatch(
            win, InputMouseUp(options.button, at.x, at.y, options.mods, count));
    }
    WindowModifiersChanged(win, {});
    out->Number("x", at.x);
    out->Number("y", at.y);
    if (click || down) out->Number("clicks", count);
    return nullptr;
}

static const char* DriverDrag(DriverSession* session, Arena* arena, Window* win,
                              DriverTokens* tokens) {
    DriverTarget from;
    DriverTarget to;
    if (const char* error = DriverParseTarget(tokens, &from)) return error;
    if (StrEq(tokens->Peek(), StrL("to"))) tokens->Take();
    if (const char* error = DriverParseTarget(tokens, &to)) return error;
    int steps = 0;
    int durationMs = 0;
    DriverPointerOptions options;
    while (Str option = tokens->Take()) {
        if (Str value = DriverOption(option, StrL("steps=")); value.s) {
            if (!DriverIndex(value, &steps) || steps < 1 || steps > 10000) {
                return "drag steps must be a positive index";
            }
        } else if (Str duration = DriverOption(option, StrL("duration="));
                   duration.s) {
            if (!DriverIndex(duration, &durationMs))
                return "invalid drag duration";
        } else if (Str mods = DriverOption(option, StrL("mods=")); mods.s) {
            if (const char* error = DriverModifiers(mods, &options.mods)) {
                return error;
            }
        } else {
            return "unexpected drag option";
        }
    }
    if (!steps) steps = durationMs > 0 ? ClampI(durationMs / 16, 1, 10000) : 8;
    Point start;
    Point end;
    if (const char* error = DriverResolve(arena, win, from, true, &start))
        return error;
    if (const char* error = DriverResolve(arena, win, to, false, &end))
        return error;
    WindowModifiersChanged(win, options.mods);
    DriverDispatch(win, InputMouseMove(start.x, start.y, false,
                                       MouseButton::Left, options.mods));
    int count = DriverBeginClick(session, win, start, options);
    DriverDispatch(win, InputMouseDown(MouseButton::Left, start.x, start.y,
                                       options.mods, count, false));
    if (session->pace && durationMs > 0) {
        session->pacedWindowId = win->driverId;
        int elapsed = 0;
        for (int i = 1; i <= steps; i++) {
            float progress = (float)i / (float)steps;
            float x = start.x + (end.x - start.x) * progress;
            float y = start.y + (end.y - start.y) * progress;
            int next = (int)(((int64_t)durationMs * i) / steps);
            DriverPacedStep step;
            step.input =
                InputMouseMove(x, y, true, MouseButton::Left, options.mods);
            step.delayMs = next - elapsed;
            elapsed = next;
            VecAppend(session->pacedSteps, step);
        }
        DriverPacedStep release;
        release.input =
            InputMouseUp(MouseButton::Left, end.x, end.y, options.mods, count);
        release.release = true;
        VecAppend(session->pacedSteps, release);
        return nullptr;
    }
    for (int i = 1; i <= steps; i++) {
        float progress = (float)i / (float)steps;
        float x = start.x + (end.x - start.x) * progress;
        float y = start.y + (end.y - start.y) * progress;
        DriverDispatch(
            win, InputMouseMove(x, y, true, MouseButton::Left, options.mods));
    }
    session->pressed = false;
    DriverDispatch(win, InputMouseUp(MouseButton::Left, end.x, end.y,
                                     options.mods, count));
    WindowModifiersChanged(win, {});
    return nullptr;
}

static const char* DriverScroll(Arena* arena, Window* win,
                                DriverTokens* tokens) {
    DriverTarget target;
    if (const char* error = DriverParseTarget(tokens, &target)) return error;
    float dx = 0;
    float dy = 0;
    if (!DriverNumber(tokens->Take(), &dx) ||
        !DriverNumber(tokens->Take(), &dy)) {
        return "scroll needs x and y deltas";
    }
    Str unit = tokens->Take();
    bool pixels = !unit.s || StrEq(unit, StrL("pixel"));
    if ((!pixels && !StrEq(unit, StrL("line"))) || tokens->Peek().s) {
        return "scroll unit must be pixel or line";
    }
    if (!pixels) {
        float lineHeight = RuntimeStyleNow(win->app).fontSize * kLineHeight;
        dx *= lineHeight;
        dy *= lineHeight;
    }
    Point at;
    if (const char* error = DriverResolve(arena, win, target, false, &at)) {
        return error;
    }
    DriverDispatch(win, InputScrollWheel(at.x, at.y, dx, dy, pixels, {},
                                         TouchPhase::Moved));
    return nullptr;
}

void DriverDenyInput(Window* win) {
    if (win) win->driverInputDenied = true;
}

static Window* DriverWindow(DriverSession* session) {
    if (!session->app) return nullptr;
    Window* first = nullptr;
    for (Window* win : session->app->windows) {
        if (!win || !win->running) continue;
        if (!win->driverId) win->driverId = ++session->nextWindowId;
        if (!first) first = win;
    }
    for (Window* win : session->app->windows) {
        if (win && win->running && win == session->target) return win;
    }
    session->target = first;
    session->pointerWindow = nullptr;
    session->pressed = false;
    return first;
}

static void DriverWindows(DriverSession* session, JsonWriter* out) {
    out->BeginArray("windows");
    if (session->app) {
        const auto& windows = session->app->windows;
        for (int i = 0; i < len(windows); i++) {
            Window* win = windows[i];
            if (!win || !win->running) continue;
            out->BeginObject();
            out->Number("id", win->driverId);
            out->String("title", win->driverTitle);
            out->Number("width", win->paint.viewW);
            out->Number("height", win->paint.viewH);
            out->Bool("visible", win->plat && WindowIsVisible(win));
            out->Bool("denied", win->driverInputDenied);
            out->Bool("target", session->target == win);
            out->EndObject();
        }
    }
    out->EndArray();
}

static const char* DriverSelectWindow(DriverSession* session,
                                      DriverTokens* tokens, JsonWriter* out) {
    Str target = tokens->Take();
    if (!target.s || tokens->Peek().s || !session->app) {
        return "target needs a window id or title";
    }
    int id = 0;
    bool byId = DriverIndex(target, &id);
    Window* found = nullptr;
    const auto& windows = session->app->windows;
    for (int i = 0; i < len(windows); i++) {
        Window* win = windows[i];
        if (!win || !win->running) continue;
        if (byId ? win->driverId != id : !StrEq(target, win->driverTitle))
            continue;
        if (found) return "multiple windows match this title";
        found = win;
        id = win->driverId;
    }
    if (!found) return "no window matches";
    if (session->target != found) {
        session->target = found;
        session->pointerWindow = nullptr;
        session->pressed = false;
    }
    out->Number("id", id);
    return nullptr;
}

static const char* DriverFind(Arena* arena, Window* win, DriverTokens* tokens,
                              JsonWriter* out) {
    DriverSelector selector;
    if (const char* error = DriverParseSelector(tokens, &selector))
        return error;
    if (tokens->Peek().s) return "unexpected selector term";
    ArenaVec<int> matches;
    DriverMatchesSorted(arena, win, selector, &matches);
    int start = selector.nth < 0 ? 0 : selector.nth;
    if (len(matches) == 0) return "no element matches the selector";
    if (start >= len(matches)) return "selector index is out of range";
    int end = selector.nth < 0 ? len(matches) : start + 1;
    out->Number("count", end - start);
    out->BeginArray("elements");
    for (int i = start; i < end; i++) {
        DriverElement(arena, out, win, win->accessibility[matches[i]]);
    }
    out->EndArray();
    return nullptr;
}

static const char* DriverType(DriverSession* session, Arena* arena, Window* win,
                              Str line, JsonWriter* out) {
    Str value = StrTrimAscii(Str(line.s + 4, len(line) - 4));
    int delayMs = 0;
    if (Str option = DriverOption(value, StrL("delay=")); option.s) {
        int separator = 0;
        while (separator < len(option) && !DriverIsSpace(option.s[separator])) {
            separator++;
        }
        if (!DriverIndex(Str(option.s, separator), &delayMs)) {
            return "invalid typing delay";
        }
        value =
            StrTrimAscii(Str(option.s + separator, len(option) - separator));
    }
    if (!len(value)) return "type needs text";
    if (value.s[0] == '"' || value.s[0] == '\'') {
        DriverTokens tokens;
        if (!DriverTokenize(arena, value, &tokens) || len(tokens.words) != 1) {
            return "invalid quoted text";
        }
        value = tokens.Take();
    }
    int characters = 0;
    for (int at = 0; at < len(value); characters++) {
        uint32_t codepoint = 0;
        at += std::max(Utf8At(value, at, &codepoint), 1);
        if (session->pace && delayMs > 0) {
            DriverPacedStep step;
            step.character = codepoint;
            step.text = true;
            step.delayMs = characters ? delayMs : 0;
            VecAppend(session->pacedSteps, step);
        }
    }
    if (len(session->pacedSteps)) {
        session->pacedWindowId = win->driverId;
    } else {
        TestSimulateInput(win, value);
    }
    out->Number("characters", characters);
    return nullptr;
}

static const char* DriverScreenshot(Window* win, DriverTokens* tokens,
                                    JsonWriter* out) {
    Str path = tokens->Take();
    if (!len(path) || tokens->Peek().s) return "screenshot needs a path";
    TempStr result = WindowCapturePngTemp(win, path, false);
    if (!StrStartsWith(result, StrL("OK "))) return "window capture failed";
    int width = 0;
    int height = 0;
    float scale = 1;
    if (sscanf(result.s, "OK w=%d h=%d scale=%f", &width, &height, &scale) !=
        3) {
        return "window capture did not report its size";
    }
    out->String("path", path);
    out->Number("width", width);
    out->Number("height", height);
    out->Number("scale", scale);
    return nullptr;
}

static const char* DriverExecuteCommand(DriverSession* session, Arena* arena,
                                        Str line, DriverTokens* tokens,
                                        JsonWriter* out) {
    Str verb = tokens->Take();
    Window* win = DriverWindow(session);
    if (win && (!win->driverObserved || !win->frameSeq)) DriverFrame(win);
    if (StrEq(verb, StrL("windows"))) {
        if (tokens->Peek().s) return "windows takes no arguments";
        DriverWindows(session, out);
        return nullptr;
    }
    if (StrEq(verb, StrL("target")))
        return DriverSelectWindow(session, tokens, out);
    if (StrEq(verb, StrL("quit"))) {
        if (tokens->Peek().s) return "quit takes no arguments";
        session->quit = true;
        return nullptr;
    }
    if (!win) return "no window is available";
    if (StrEq(verb, StrL("find"))) return DriverFind(arena, win, tokens, out);
    if (StrEq(verb, StrL("record"))) {
        Str action = tokens->Take();
        if (StrEq(action, StrL("stop")) && !tokens->Peek().s) {
            return DriverRecordingStop(session, out);
        }
        if (!StrEq(action, StrL("start"))) return "record needs start or stop";
        Str path = tokens->Take();
        if (!len(path)) return "record start needs a file path";
        int fps = 30;
        if (Str option = tokens->Take(); option.s) {
            if (!DriverIndex(DriverOption(option, StrL("fps=")), &fps) ||
                fps < 1 || fps > 240 || tokens->Peek().s) {
                return "record fps must be between 1 and 240";
            }
        }
        return DriverRecordingStart(session, win, path, fps, out);
    }
    if (StrEq(verb, StrL("screenshot")))
        return DriverScreenshot(win, tokens, out);
    if (StrEq(verb, StrL("frame"))) {
        int count = 1;
        if (Str word = tokens->Take(); word.s) {
            if (!DriverIndex(word, &count) || count < 1 || count > 10000) {
                return "frame count must be positive";
            }
        }
        if (tokens->Peek().s) return "unexpected frame option";
        for (int i = 0; i < count; i++) DriverFrame(win);
        return nullptr;
    }
    if (StrEq(verb, StrL("wait"))) {
        if (!DriverIndex(tokens->Take(), &session->waitMs) || tokens->Peek()
                                                                  .s) {
            return "wait needs a duration in milliseconds";
        }
        DriverFrame(win);
        return nullptr;
    }
    if (StrEq(verb, StrL("resize"))) {
        int width = 0;
        int height = 0;
        if (!DriverIndex(tokens->Take(), &width) || width <= 0 ||
            !DriverIndex(tokens->Take(), &height) || height <= 0 ||
            tokens->Peek().s) {
            return "resize needs positive width and height";
        }
        if (win->plat) {
            ScreenBounds bounds = WindowFrameBounds(win);
            bounds.w += width - (int)win->paint.viewW;
            bounds.h += height - (int)win->paint.viewH;
            WindowSetFrameBounds(win, bounds);
        }
        WindowDrawFrameHeadless(win, (float)width, (float)height);
        return nullptr;
    }
    if (StrEq(verb, StrL("foreground"))) {
        Str option = tokens->Take();
        bool on = StrEq(option, StrL("on"));
        if ((!on && !StrEq(option, StrL("off"))) || tokens->Peek().s) {
            return "foreground needs on or off";
        }
        bool supported = DriverSetBackground(!on);
        out->Bool("foreground", on || !supported);
        return nullptr;
    }
    if (StrEq(verb, StrL("appearance"))) {
        Str option = tokens->Take();
        bool dark = StrEq(option, StrL("dark"));
        if ((!dark && !StrEq(option, StrL("light"))) || tokens->Peek().s) {
            return "appearance needs light or dark";
        }
        App* app = win->app;
        app->driverAppearance =
            dark ? WindowAppearance::Dark : WindowAppearance::Light;
        app->driverAppearanceOverridden = true;
        AppWindowAppearanceChanged(app);
        if (app->hostThemeHandler) app->hostThemeHandler(app, dark);
        if (win->plat) {
            WindowSetFrameAppearance(
                win, dark ? FrameAppearance::Dark : FrameAppearance::Light);
        }
        DriverFrame(win);
        return nullptr;
    }
    if (win->driverInputDenied) return "driver input denied for this window";
    if (StrEq(verb, StrL("move")) || StrEq(verb, StrL("click")) ||
        StrEq(verb, StrL("down")) || StrEq(verb, StrL("up"))) {
        return DriverPointer(session, arena, win, verb, tokens, out);
    }
    if (StrEq(verb, StrL("drag")))
        return DriverDrag(session, arena, win, tokens);
    if (StrEq(verb, StrL("scroll"))) return DriverScroll(arena, win, tokens);
    if (StrEq(verb, StrL("type")))
        return DriverType(session, arena, win, line, out);
    if (StrEq(verb, StrL("key"))) {
        if (!tokens->Peek().s) return "key needs at least one keystroke";
        Str keys = StrTrimAscii(Str(line.s + 3, len(line) - 3));
        TestSimulateKeystrokes(win, StrDup(arena, keys).s);
        DriverFrame(win);
        return nullptr;
    }
    return "unknown driver command";
}

void DriverSession::Execute(Str command, StrBuilder* reply) {
    if (!reply) return;
    reply->Reset();
    waitMs = 0;
    VecClear(pacedSteps);
    pacedAt = 0;
    Str line = StrTrimAscii(command);
    if (!len(line) || line.s[0] == '#') return;
    Arena* arena = ArenaNew();
    DriverTokens tokens;
    if (DriverTokenize(arena, line, &tokens)) {
        JsonWriter out{reply};
        out.BeginObject();
        out.Bool("ok", true);
        if (const char* error =
                DriverExecuteCommand(this, arena, line, &tokens, &out)) {
            reply->Reset();
            DriverError(this, reply, error);
        } else {
            out.EndObject();
        }
    } else {
        DriverError(this, reply, "unterminated quote");
    }
    ArenaDelete(arena);
}

int DriverSession::RunPacedStep() {
    Window* win = DriverWindow(this);
    if (!win || win->driverId != pacedWindowId) {
        VecClear(pacedSteps);
        pacedAt = 0;
        pressed = false;
        failed = true;
        return -2;
    }
    if (pacedAt >= len(pacedSteps)) return -1;
    const DriverPacedStep& step = pacedSteps[pacedAt++];
    if (step.text) {
        StrBuilder text;
        text.AppendUtf8(step.character);
        TestSimulateInput(win, Str(text.els, len(text)));
    } else {
        if (step.release) pressed = false;
        DriverDispatch(win, step.input);
        if (step.release) WindowModifiersChanged(win, {});
    }
    if (pacedAt < len(pacedSteps)) return pacedSteps[pacedAt].delayMs;
    VecClear(pacedSteps);
    pacedAt = 0;
    return -1;
}

DriverSession::~DriverSession() {
    DriverRecordingCancel(this);
    VecReset(pacedSteps);
}

} // namespace gpui
