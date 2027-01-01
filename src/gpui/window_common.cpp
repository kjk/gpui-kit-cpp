/* Everything a window does that is not the OS window: frame drawing, input
   dispatch, the app lifecycle. Window_win.cpp and Window_linux.cpp call in
   here; nothing here calls back out except through Platform.h. */

#include "gpui/platform.h"
#include "gpui/driver.h"

#include <math.h>
#include <stdio.h>
#include "gpui/keymap.h"
#include "gpui/image.h"
#include "gpui/paint.h"
#include "gpui/scene.h"
#include "sys/http.h"
#include "sys/executor.h"
#include "sys/task.h"
#include "sys/sysinfo.h"
#include "base/focus_trap.h"
#include "base/global_state.h"
#include "base/actions.h"
#include "base/input.h"
#include "base/layout_direction.h"
#include "base/theme.h"
#include "base/scrollable_mask.h"
#include "base/scroll_bounce.h"
#include "base/text_selection.h"
#include "base/tabs.h"
#include "base/radio_group.h"
#include "base/toggle_group.h"
#include "base/tooltip.h"
#include "base/text.h"

namespace gpui {

void OngoingScroll::Filter(Point* delta, TouchPhase phase) {
    if (!delta) {
        return;
    }
    float ax = delta->x < 0 ? -delta->x : delta->x;
    float ay = delta->y < 0 ? -delta->y : delta->y;
    if (!active || phase == TouchPhase::Started) {
        axis = ax > ay ? Axis::Horizontal : Axis::Vertical;
        active = true;
    } else if (axis == Axis::Horizontal && ay > ax * 2.f) {
        axis = Axis::Vertical;
    } else if (axis == Axis::Vertical && ax > ay * 2.f) {
        axis = Axis::Horizontal;
    }
    if (axis == Axis::Horizontal) {
        delta->y = 0;
    } else {
        delta->x = 0;
    }
    if (phase == TouchPhase::Ended || phase == TouchPhase::Cancelled) {
        active = false;
    }
}

int WindowCollectFrames(Window* win, uint64_t* cursor, FrameTiming* out,
                        int max) {
    if (!win || !cursor || !out || max <= 0) {
        return 0;
    }
    uint64_t from = *cursor;
    // Frames that fell out of the ring while nobody was collecting are gone.
    if (win->frameSeq > (uint64_t)kFrameTraceCap &&
        from < win->frameSeq - (uint64_t)kFrameTraceCap) {
        from = win->frameSeq - (uint64_t)kFrameTraceCap;
    }
    if (from + (uint64_t)max < win->frameSeq) {
        from = win->frameSeq - (uint64_t)max;
    }
    int n = 0;
    for (uint64_t i = from; i < win->frameSeq; i++) {
        out[n++] = win->frameTrace[i % (uint64_t)kFrameTraceCap];
    }
    *cursor = win->frameSeq;
    return n;
}

// ─── frame ────────────────────────────────────────────────────────────────

// GPUI_FRAME_BENCH=<n> draws n frames back to back, prints what each one
// cost, and quits. It is here rather than in a backend because what it times
// is Window::draw — building the element tree, laying it out, painting it —
// which is the number a frame budget is actually spent against, and because
// the split below is what says which of the three a change moved. Inert
// unless the variable is set.
static double gFrameBuildSecs = 0;
static double gFrameLayoutSecs = 0;
static double gFramePaintSecs = 0;

// GPUI_INTERACTION_BENCH records frames requested by actual input and timers.
// Unlike GPUI_FRAME_BENCH it neither manufactures frames nor quits the app;
// cmd/bench-scene.ts drives the window and consumes these machine-readable
// lines. Timing stops before this log, so file I/O is outside the sample.
static bool InteractionBenchOn() {
    static int on = -1;
    if (on < 0) {
        const char* value = getenv("GPUI_INTERACTION_BENCH");
        on = value && value[0] && value[0] != '0';
    }
    return on != 0;
}

static void InteractionBenchRecord(Window* win, const FrameTiming& timing) {
    if (!InteractionBenchOn()) {
        return;
    }
    const scene::SceneStats& sc = scene::Stats(&win->paint);
    uint64_t privateBytes = 0;
    SysSelfPrivateMemory(&privateBytes);
    logf(
        "interaction-bench frame=%llu draw=%.6f build=%.6f layout=%.6f "
        "paint=%.6f presented=%d invalidations=%llu prims=%d changed=%d "
        "damage=%.6f pathHits=%d pathMisses=%d pathBuild=%.6f arena=%llu "
        "arenaAllocs=%llu private=%llu",
        (unsigned long long)win->frameSeq, timing.drawSecs * 1000.f,
        gFrameBuildSecs * 1000.0, gFrameLayoutSecs * 1000.0,
        gFramePaintSecs * 1000.0, timing.presentAt >= 0 ? 1 : 0,
        (unsigned long long)timing.invalidations, SceneOn() ? sc.prims : -1,
        SceneOn() ? sc.primsChanged : -1, SceneOn() ? sc.damageFraction : -1.f,
        SceneOn() ? sc.framePathCacheHits : -1,
        SceneOn() ? sc.framePathCacheMisses : -1,
        SceneOn() ? sc.framePathBuildMs : -1.f,
        (unsigned long long)ArenaUsed(win->frameArena),
        (unsigned long long)win->frameArena->nAllocsSinceReset,
        (unsigned long long)privateBytes);
}

static void FrameBenchTick(Window* win, float secs) {
    static int want = -1;
    static int seen = 0;
    static int warm = 0;
    static Vec<float> samples;
    static Vec<float> build;
    static Vec<float> layout;
    static Vec<float> paint;
    if (want < 0) {
        char buf[16] = {};
        const char* e = getenv("GPUI_FRAME_BENCH");
        if (e) {
            StrCopyZ(buf, (int)sizeof(buf), e);
        }
        want = buf[0] ? StrToIntUnchecked(Str(buf)) : 0;
        if (want > 0) {
            // Back to back, so the measurement is of drawing and not of how
            // often something asked for a frame.
            win->anim = true;
        }
    }
    if (want <= 0) {
        return;
    }
    // Ask for the next frame by hand. `win->anim` alone is not enough: it is
    // only read when something arms the platform timer, and a page that is
    // not animating has nothing that would.
    AppInvalidate(win);
    PlatSetTimer(win, 1);
    // The first thirty are thrown away: the swap chain, the shaders, the
    // glyph atlas and the shaped-text cache all fill up in them, and none of
    // that is what a steady frame costs.
    if (warm < 30) {
        warm++;
        return;
    }
    VecAppend(samples, secs * 1000.f);
    VecAppend(build, (float)(gFrameBuildSecs * 1000.0));
    VecAppend(layout, (float)(gFrameLayoutSecs * 1000.0));
    VecAppend(paint, (float)(gFramePaintSecs * 1000.0));
    if (++seen < want) {
        return;
    }
    int n = len(samples);
    for (int i = 1; i < n; i++) {
        float v = samples[i];
        int j = i - 1;
        while (j >= 0 && samples[j] > v) {
            samples[j + 1] = samples[j];
            j--;
        }
        samples[j + 1] = v;
    }
    double sum = 0;
    for (int i = 0; i < n; i++) {
        sum += samples[i];
    }
    logf(
        "frame-bench n=%d mean=%.3fms median=%.3fms p95=%.3fms min=%.3fms "
        "max=%.3fms",
        n, sum / n, samples[n / 2], samples[(int)((float)n * 0.95f)],
        samples[0], samples[n - 1]);
    double sb = 0, sl = 0, sp = 0;
    for (int i = 0; i < n; i++) {
        sb += build[i];
        sl += layout[i];
        sp += paint[i];
    }
    logf("frame-bench phases build=%.3fms layout=%.3fms paint=%.3fms", sb / n,
         sl / n, sp / n);
    uint64_t privateBytes = 0;
    SysSelfPrivateMemory(&privateBytes);
    logf("frame-bench memory arena=%llu arenaAllocs=%llu El=%llu private=%llu",
         (unsigned long long)ArenaUsed(win->frameArena),
         (unsigned long long)win->frameArena->nAllocsSinceReset,
         (unsigned long long)sizeof(El), (unsigned long long)privateBytes);
    // What the last frame's layout had to tell taffy about. On a page that
    // did not change, made and dropped are zero and restyled is the handful
    // of boxes whose style is a function of something that moved.
    LayoutCacheStats ls = LayoutCacheLastStats(win->layout);
    logf(
        "frame-bench layout nodes=%d live=%d slots=%d made=%d dropped=%d "
        "restyled=%d remeasured=%d held=%d allocs=%d",
        ls.nodes, LayoutCacheNodeCount(win->layout),
        LayoutCacheSlotCount(win->layout), ls.made, ls.dropped, ls.restyled,
        ls.remeasured, ls.remeasureHeld, ls.allocs);
    if (SceneOn()) {
        const scene::SceneStats& sc = scene::Stats(&win->paint);
        logf(
            "frame-bench scene prims=%d culled=%d layers=%d clipPushes=%d "
            "maskChanges=%d paths=%d verbs=%d changed=%d",
            sc.prims, sc.culled, sc.layers, sc.clipPushes, sc.maskChanges,
            sc.pathPrims, sc.pathVerbs, sc.primsChanged);
        int lookups = sc.pathCacheHits + sc.pathCacheMisses;
        logf(
            "frame-bench scene cache hits=%d misses=%d live=%d hitRate=%.1f%% "
            "unchanged=%d/%d partial=%d meanDamage=%.1f%%",
            sc.pathCacheHits, sc.pathCacheMisses, sc.pathCacheLive,
            lookups ? 100.0 * sc.pathCacheHits / lookups : 0.0,
            sc.framesUnchanged, sc.frames, sc.framesPartial,
            sc.framesPartial ? 100.0 * sc.damageFracSum / sc.framesPartial
                             : 0.0);
        logf("frame-bench scene scroll blits=%d rejects=%d", sc.scrollBlits,
             sc.scrollRejects);
    }
    want = 0;
    PlatSetTimer(win, 0);
    AppQuit(win);
}

// ─── the laid-out tree, as text ───────────────────────────────────────────
//
// `GPUI_LAYOUT_DUMP=<path>` writes every frame's tree to a file: a header line
// per frame, then a line per element with where layout put it. It is the only
// way to see what a frame was laid out as without asking the window to draw
// again — a screenshot on Windows goes through PrintWindow, which makes the
// window render, so a capture can never show a frame that came out wrong and
// was left on screen. Diffing two consecutive frames says what moved.
//
// Inert unless the variable is set.
static FILE* LayoutDumpFile() {
    static FILE* f = nullptr;
    static bool tried = false;
    if (tried) {
        return f;
    }
    tried = true;
    const char* path = getenv("GPUI_LAYOUT_DUMP");
    if (!path || !path[0]) {
        return nullptr;
    }
    f = fopen(path, "wb");
    if (f) {
        logf("layout: dumping every frame to %s (GPUI_LAYOUT_DUMP)", Str(path));
    }
    return f;
}

static void LayoutDumpEl(FILE* f, El* e, int depth) {
    if (!e) {
        return;
    }
    // The text, cut short: what is on the line matters for telling one
    // element from another, not what it says.
    char text[41] = {};
    int n = len(e->text) < 40 ? len(e->text) : 40;
    for (int i = 0; i < n; i++) {
        char c = e->text.s[i];
        text[i] = (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
    }
    fprintf(f, "%*s%d id=%d x=%.1f y=%.1f w=%.1f h=%.1f%s%s\n", depth * 2, "",
            (int)e->kind, e->clickId, e->x, e->y, e->w, e->h,
            text[0] ? " " : "", text);
    for (El* c = e->first; c; c = c->next) {
        LayoutDumpEl(f, c, depth + 1);
    }
}

static void LayoutDumpFrame(Window* win, El* root) {
    FILE* f = LayoutDumpFile();
    if (!f || !win || !root) {
        return;
    }
    // What became of the frame, beside what it was: a frame the scene found
    // identical to the last one is not presented, so a dump that shows the
    // right layout and `presented=0` is a screen that is still showing the
    // frame before it.
    LayoutCacheStats ls = LayoutCacheLastStats(win->layout);
    fprintf(f,
            "--- frame %llu t=%.3f view=%.0fx%.0f prims=%d presented=%d "
            "nodes=%d slots=%d made=%d dropped=%d restyled=%d remeasured=%d "
            "held=%d allocs=%d\n",
            (unsigned long long)win->frameSeq, TimeNow(), win->paint.viewW,
            win->paint.viewH, SceneOn() ? scene::Stats(&win->paint).prims : -1,
            (SceneOn() && scene::SkipPresent(&win->paint)) ? 0 : 1, ls.nodes,
            LayoutCacheSlotCount(win->layout), ls.made, ls.dropped, ls.restyled,
            ls.remeasured, ls.remeasureHeld, ls.allocs);
    LayoutDumpEl(f, root, 0);
    fflush(f);
}

static uint64_t AccessibilityHashBytes(uint64_t hash, const void* data,
                                       int len) {
    return Fnv1a64(hash, data, (size_t)len);
}

static uint64_t AccessibilityHashStr(uint64_t hash, Str value) {
    hash = AccessibilityHashBytes(hash, &value.len, (int)sizeof(len(value)));
    return value.s && len(value) > 0
               ? AccessibilityHashBytes(hash, value.s, len(value))
               : hash;
}

static int CompareAccessibilityIdentities(const void* a, const void* b) {
    const auto& left = *static_cast<const AccessibilityIdentity*>(a);
    const auto& right = *static_cast<const AccessibilityIdentity*>(b);
    if (left.key != right.key) return left.key < right.key ? -1 : 1;
    return left.index - right.index;
}

static void AccessibilityRetainIds(Window* win) {
    int previous = win->accessibilityIdentityFrame;
    auto& last = win->accessibilityIdentities[previous];
    auto& current = win->accessibilityIdentities[1 - previous];
    auto& nodes = win->accessibility;
    if (!VecResize(current, len(nodes))) {
        // The frame-local numbers may name unrelated existing providers.
        VecClear(nodes);
        VecClear(current);
    }
    for (int i = 0; i < len(nodes); i++) current[i] = {nodes[i].identity, 0, i};
    if (len(current) > 1)
        qsort(current.els, (size_t)len(current), sizeof(current[0]),
              CompareAccessibilityIdentities);
    int before = 0;
    for (auto& item : current) {
        while (before < len(last) && last[before].key < item.key) before++;
        if (before < len(last) && last[before].key == item.key) {
            item.id = last[before++].id;
        } else if (win->accessibilityNextId <= UINT32_MAX) {
            item.id = (uint32_t)win->accessibilityNextId++;
        }
        nodes[item.index].id = item.id;
    }
    win->accessibilityIdentityFrame = 1 - previous;
}

static bool AccessibilityTrackLiveRegions(Window* win) {
    int previous = win->accessibilityLiveFrame;
    win->accessibilityLiveFrame = 1 - previous;
    const auto& last = win->accessibilityLive[previous];
    auto& current = win->accessibilityLive[win->accessibilityLiveFrame];
    VecClear(current);
    bool announce = false;
    for (int i = 0; i < len(win->accessibility); i++) {
        auto& node = win->accessibility[i];
        Str text = node.info.label;
        if (node.info.live == AccessibilityLive::Off || len(text) == 0) {
            continue;
        }
        uint64_t textHash = AccessibilityHashStr(0xcbf29ce484222325ull, text);
        node.liveChanged = true;
        for (int j = 0; j < len(last); j++) {
            if (last[j].id == node.id) {
                node.liveChanged = last[j].textHash != textHash;
                break;
            }
        }
        announce |= node.liveChanged;
        VecAppend(current, AccessibilityLiveSnapshot{node.id, textHash});
    }
    return announce;
}

static bool SameAnnouncementListener(const Listener& a, const Listener& b) {
    return a.fn == b.fn && a.view == b.view && a.arg == b.arg;
}

static void AccessibilityDispatchAnnouncements(Window* win, bool changed) {
    const Listener listener = win->onAccessibilityAnnouncement;
    if (!listener.IsValid()) return;
    bool initial = win->accessibilityAnnouncementInitial;
    if (!initial && !changed) return;
    win->accessibilityAnnouncementInitial = false;
    for (const auto& node : win->accessibility) {
        if (node.info.live == AccessibilityLive::Off || !len(node.info.label) ||
            (!initial && !node.liveChanged)) {
            continue;
        }
        AccessibilityAnnouncement event{node.id, node.info.label,
                                        node.info.live};
        ListenerCall(win->app, win, listener, &event);
        if (!SameAnnouncementListener(listener,
                                      win->onAccessibilityAnnouncement)) {
            break;
        }
    }
}

static void AccessibilityTrackDocuments(Window* win) {
    int previous = win->accessibilityDocumentFrame;
    win->accessibilityDocumentFrame = 1 - previous;
    const auto& last = win->accessibilityDocuments[previous];
    auto& current =
        win->accessibilityDocuments[win->accessibilityDocumentFrame];
    VecClear(current);
    for (int i = 0; i < len(win->accessibility); i++) {
        auto& node = win->accessibility[i];
        if (!node.document.text) continue;
        AccessibilityDocumentRevision revision{node.id,
                                               node.document.textRevision,
                                               node.document.selectionRevision};
        for (int j = 0; j < len(last); j++) {
            const auto& prior = last[j];
            if (prior.id != node.id) continue;
            node.documentTextChanged = prior.text != revision.text;
            node.documentSelectionChanged = prior.selection != revision
                                                                   .selection;
            break;
        }
        VecAppend(current, revision);
    }
}

static uint64_t AccessibilityTreeHash(const Vec<AccessibilityNode>& nodes) {
    uint64_t hash = 0xcbf29ce484222325ull;
    hash = AccessibilityHashBytes(hash, &nodes.len, (int)sizeof(len(nodes)));
#define GPUI_A11Y_HASH(value)                                                 \
    do {                                                                      \
        const auto hashValue = (value);                                       \
        hash =                                                                \
            AccessibilityHashBytes(hash, &hashValue, (int)sizeof(hashValue)); \
    } while (false)
    for (int i = 0; i < len(nodes); i++) {
        const AccessibilityNode& node = nodes[i];
        const AccessibilityInfo& info = node.info;
        GPUI_A11Y_HASH(node.id);
        GPUI_A11Y_HASH(node.elementPath);
        GPUI_A11Y_HASH(node.parent);
        if (kPlatAccessibilityTracksBounds) {
            GPUI_A11Y_HASH(node.bounds.x);
            GPUI_A11Y_HASH(node.bounds.y);
            GPUI_A11Y_HASH(node.bounds.w);
            GPUI_A11Y_HASH(node.bounds.h);
        }
        GPUI_A11Y_HASH(node.actions);
        GPUI_A11Y_HASH(node.focusId);
        GPUI_A11Y_HASH(node.textSelectionStart);
        GPUI_A11Y_HASH(node.textSelectionEnd);
        if (node.input) {
            GPUI_A11Y_HASH(InputIsMultiLine(node.input));
            GPUI_A11Y_HASH(InputIsEditable(node.input));
        }
        if (node.input && !node.document.text &&
            WindowAccessibilityHasText(node)) {
            Selection selection;
            if (WindowAccessibilityTextSelection(node, &selection)) {
                GPUI_A11Y_HASH(selection.start);
                GPUI_A11Y_HASH(selection.end);
            }
            GPUI_A11Y_HASH(WindowAccessibilityTextCaret(node));
        }
        GPUI_A11Y_HASH(node.textExcerptStart);
        hash = AccessibilityHashStr(hash, node.textExcerpt);
        GPUI_A11Y_HASH(node.document.text != nullptr);
        GPUI_A11Y_HASH(node.document.textRevision);
        GPUI_A11Y_HASH(node.document.selectionRevision);
        GPUI_A11Y_HASH(info.role);
        GPUI_A11Y_HASH(info.live);
        hash = AccessibilityHashStr(hash, info.authorId);
        GPUI_A11Y_HASH(info.label.s != nullptr);
        hash = AccessibilityHashStr(hash, info.label);
        GPUI_A11Y_HASH(info.description.s != nullptr);
        hash = AccessibilityHashStr(hash, info.description);
        hash = AccessibilityHashStr(hash, info.value);
        hash = AccessibilityHashStr(hash, info.placeholder);
        GPUI_A11Y_HASH(info.toggled);
        GPUI_A11Y_HASH(info.orientation);
        GPUI_A11Y_HASH(info.numericValue);
        GPUI_A11Y_HASH(info.minNumericValue);
        GPUI_A11Y_HASH(info.maxNumericValue);
        GPUI_A11Y_HASH(info.numericValueStep);
        GPUI_A11Y_HASH(info.positionInSet);
        GPUI_A11Y_HASH(info.sizeOfSet);
        GPUI_A11Y_HASH(info.rowCount);
        GPUI_A11Y_HASH(info.columnCount);
        GPUI_A11Y_HASH(info.rowIndex);
        GPUI_A11Y_HASH(info.columnIndex);
        GPUI_A11Y_HASH(info.level);
        GPUI_A11Y_HASH(info.hasNumericValue);
        GPUI_A11Y_HASH(info.hasMinNumericValue);
        GPUI_A11Y_HASH(info.hasMaxNumericValue);
        GPUI_A11Y_HASH(info.hasNumericValueStep);
        GPUI_A11Y_HASH(info.hasPositionInSet);
        GPUI_A11Y_HASH(info.hasSizeOfSet);
        GPUI_A11Y_HASH(info.hasRowCount);
        GPUI_A11Y_HASH(info.hasColumnCount);
        GPUI_A11Y_HASH(info.hasRowIndex);
        GPUI_A11Y_HASH(info.hasColumnIndex);
        GPUI_A11Y_HASH(info.hasLevel);
        GPUI_A11Y_HASH(info.selected);
        GPUI_A11Y_HASH(info.hasSelected);
        GPUI_A11Y_HASH(info.expanded);
        GPUI_A11Y_HASH(info.hasExpanded);
        GPUI_A11Y_HASH(info.activeDescendant);
        GPUI_A11Y_HASH(info.disabled);
        GPUI_A11Y_HASH(info.modal);
        GPUI_A11Y_HASH(info.zeroBasedGridIndices);
        GPUI_A11Y_HASH(info.expandCollapse);
    }
#undef GPUI_A11Y_HASH
    return hash;
}

static void AccessibilityProject(Window* win, El* root, bool headless) {
    // Tests and native readers see the tree after layout. Retain only the
    // numeric identities across arena resets, never frame-owned callbacks.
    if (win->onAccessibilityAnnouncement.IsValid() &&
        !EntityGet(win->app, win->onAccessibilityAnnouncement.view)) {
        win->onAccessibilityAnnouncement = {};
        win->accessibilityAnnouncementInitial = false;
    }
    if (headless || win->driverObserved || PlatAccessibilityWanted(win) ||
        win->onAccessibilityAnnouncement.IsValid()) {
        // The inspector's accessibility tab shows each node's element id.
        AccessibilityCollect(root, &win->accessibility,
                             win->driverObserved || win->inspector.on);
        if (!headless) PlatAccessibilityAddWindowRoot(win);
        AccessibilityRetainIds(win);
        uint64_t hash = AccessibilityTreeHash(win->accessibility);
        bool announce = AccessibilityTrackLiveRegions(win);
        if (announce || hash != win->accessibilityHash) {
            AccessibilityTrackDocuments(win);
            win->accessibilityHash = hash;
            PlatAccessibilityTreeChanged(win);
        }
        AccessibilityDispatchAnnouncements(win, announce);
        return;
    }
    win->accessibilityHash = 0;
    VecClear(win->accessibilityIdentities[win->accessibilityIdentityFrame]);
    VecClear(win->accessibilityLive[win->accessibilityLiveFrame]);
    VecClear(win->accessibilityDocuments[win->accessibilityDocumentFrame]);
}

// The hit rects under a point, innermost first; defined with the dispatch.
static void HitChain(Window* win, float x, float y, Vec<int>* out,
                     bool wheel = false);
// Last frame's occluders over a scrollbar band. Defined with the bar.
static void NoteScrollbarOcclusion(Window* win);

// `headless` is the test platform's frame (gpui/test_app.h): the whole
// pipeline runs — render, layout, prepaint, paint — with no target bound, so
// every backend's drawing call finds no surface and draws nothing, the way
// Rust's TestWindow hands its scene to no renderer.
static void (*gImePositionUpdate)(Window* win) = nullptr;

void PlatInstallImePositionUpdate(void (*update)(Window* win)) {
    gImePositionUpdate = update;
}

void WindowInvalidateCharacterCoordinates(Window* win) {
    if (!win) {
        return;
    }
    win->imeCoordinateCallbacks++;
    WindowRequestAnimationFrame(win);
}

int WindowFlushImeCoordinates(Window* win) {
    if (!win) {
        return 0;
    }
    int n = win->imeCoordinateCallbacks;
    win->imeCoordinateCallbacks = 0;
    if (n > 0 && gImePositionUpdate) {
        gImePositionUpdate(win);
    }
    return n;
}

static void UpdateCursor(Window* win, float x, float y);

static uint32_t HoveredTextLink(Window* win) {
    if (!win->pointerInWindow || win->lastInputKeyboard ||
        !win->paint.hasLinkHoverColorHits) {
        return 0;
    }
    const HitRect* hit = HitTestRect(&win->paint, win->mouseX, win->mouseY);
    return hit ? hit->linkHoverId : 0;
}

static void ScrollbarEndLostDrag(Window* win);

static void DrawFrame(Window* win, void* native, int pxW, int pxH, float dipW,
                      float dipH, bool headless) {
    if (!win) {
        return;
    }
    // Callbacks scheduled while the previous frame painted, before this one
    // measures the caret again.
    WindowFlushImeCoordinates(win);
    double drawStart = TimeNow();
    // One instant for the whole frame, which is what every transition in it
    // measures against, and the frame that has just been asked for: whatever
    // still has somewhere to go asks again below.
    win->frameNow = drawStart;
    bool animFrameAsked = win->animFrame;
    win->animFrame = false;
    double animationDeadline = win->animationDeadline;
    win->animationDeadline = 0;
    bool sceneFrameAsked = win->sceneAnimationPending;
    win->sceneAnimationPending = false;
    win->sceneAnimationDeadline = 0;
    win->paint.sceneReplayOnly =
        sceneFrameAsked && win->invalidations == 1 && SceneOn() &&
        !animFrameAsked && !win->anim && !win->opts.anim &&
        !(animationDeadline > 0 && animationDeadline <= drawStart) &&
        !len(win->paintedNativeSurfaces) && !win->inspector.on &&
        win->paint.viewW == dipW && win->paint.viewH == dipH &&
        (!headless || !scene::Recording());
    // Before the target is opened, because opening it starts the scene's
    // frame and the scene culls and clips against this size. A window that
    // has just grown would otherwise draw one frame culled to the size it
    // had before — everything outside the old view thrown away — and since
    // nothing asks for another frame after a resize, that frame is what
    // stays on screen until the next click or keystroke.
    if (win->frameSeq && win->mouseDown &&
        (win->paint.viewW != dipW || win->paint.viewH != dipH)) {
        WindowCancelPointerGesture(win);
    }
    win->paint.viewW = dipW;
    win->paint.viewH = dipH;
    win->paint.deviceScale =
        pxW > 0 && dipW > 0 ? (float)pxW / dipW : win->paint.dpi / 96.f;
    win->paint.headless = headless;
    if (!headless && !PaintTargetBegin(&win->paint, native, pxW, pxH)) {
        // No frame was drawn, so the animation frame that asked for this
        // one is still owed: put the request back rather than stall it.
        if (animFrameAsked) {
            WindowRequestAnimationFrame(win);
        }
        if (animationDeadline > 0) {
            WindowRequestAnimationFrameAt(win, animationDeadline);
        }
        if (sceneFrameAsked)
            WindowRequestSceneAnimationFrameAt(win,
                                               drawStart + scene::kSvgSpinStep);
        return;
    }
    if (win->paint.sceneReplayOnly) {
        bool targetEnded = true;
        if (headless)
            WindowRequestSceneAnimationFrameAt(win,
                                               drawStart + scene::kSvgSpinStep);
        else
            targetEnded = PaintTargetEnd(&win->paint);
        win->paint.sceneReplayOnly = false;
        double drawEnd = TimeNow();
        FrameTiming timing;
        timing.drawAt = drawStart;
        timing.drawSecs = (float)(drawEnd - drawStart);
        timing.paintSecs = timing.drawSecs;
        timing.invalidations = win->invalidations;
        timing.presentAt =
            targetEnded && !headless && !scene::SkipPresent(&win->paint)
                ? drawEnd
                : -1;
        win->frameTrace[win->frameSeq % (uint64_t)kFrameTraceCap] = timing;
        win->lastDrawTime = drawEnd;
        win->frameSeq++;
        win->invalidations = 0;
        if (animationDeadline > 0)
            WindowRequestAnimationFrameAt(win, animationDeadline);
        if (!targetEnded) AppInvalidate(win);
        return;
    }

    // Root/WindowBorder writes the client-decorated inset while rendering.
    // Clear the last frame first so removing that wrapper removes the inset.
    win->paint.clientInset = 0;

    TextSelectionRowsCapture(win);
    TextSelectionReflow selection = WindowSelectionCaptureReflow(win);

    // Accessibility strings and callbacks point into the frame arena. Drop
    // the old projection before that arena is reset, so no stale semantic
    // record survives while the next view tree is being built.
    VecClear(win->accessibility);
    if (win->frameArena) {
        win->frameArena->Reset();
    } else {
        win->frameArena = ArenaNew();
    }
    ResetTempArena();
    // element_opacity starts at 1 each frame, the way GPUI's window does.
    win->paint.opacity = 1.f;
    ElementIdFrameBegin();
#ifndef NDEBUG
    win->debugLabelShown = false;
    win->hasDebugSource = false;
    // window.mouse_hit_test, taken from the hitboxes the last frame painted
    // before they go: what this frame's paint_debug_info asks is hovered.
    {
        VecClear(win->debugHoveredPaths);
        Vec<int> chain;
        HitChain(win, win->mouseX, win->mouseY, &chain);
        for (int i = 0; i < len(chain); i++) {
            uint32_t path = win->paint.hits[chain[i]].pathId;
            if (path) {
                VecAppend(win->debugHoveredPaths, path);
            }
        }
        VecReset(chain);
    }
#endif
    // The bar's hover is decided while painting, before a later occluder
    // exists. Last frame's hits still say whether the pointer is on one.
    NoteScrollbarOcclusion(win);
    win->paint.hoveredTextLink = HoveredTextLink(win);
    win->paint.nextTextLinkHoverId = 0;
    VecClear(win->paint.hits);
    VecClear(win->paint.mouseObservers);
    win->paint.hasLinkTooltipHits = false;
    win->paint.hasLinkHoverColorHits = false;
    // Last frame's scroll boxes are kept one frame more, for a lazy list to
    // read the viewport it was given before it decides how many rows to
    // build; see Window::prevScrolls. The two storages trade places rather
    // than copy: Vec's copy constructor is a deep one.
    {
        Vec<ScrollRect>& now = win->paint.scrolls;
        Vec<ScrollRect>& was = win->prevScrolls;
        int n = len(now), cap = now.cap;
        ScrollRect* els = now.els;
        now.len = len(was);
        now.cap = was.cap;
        now.els = was.els;
        was.len = n;
        was.cap = cap;
        was.els = els;
    }
    VecClear(win->paint.scrolls);
    VecClear(win->revealNotes);
    VecClear(win->revealStack);
    win->revealFrame = {};
    VecClear(win->paint.ownScrollExtent);
    VecClear(win->paint.texts);
    VecClear(win->paint.textSourceHits);
    VecClear(win->paint.textSourceViews);
    win->paint.textViewSelectionReports = {};
    win->paint.textSourceView = -1;
    VecClear(win->paint.selectionSourceBlocks);
    VecClear(win->paint.tableCells);
    win->paint.tableCellDepth = 0;
    VecClear(win->paint.inputs);
    win->paint.textDocLen = 0;
    VecClear(win->paint.textIds);
    win->paint.textIdNode = -1;
    win->paint.selA = -1;
    win->paint.selB = -1;
    win->paint.hoverId = win->hoverId;
    win->paint.dragOverId = win->dragOverId;
    win->paint.dragKind = win->activeDrag.kind;
    // clicked_state.element: the element the press landed on, held until the
    // button comes back up. Unlike the hover it does not move with the
    // pointer, so a press that slides off still paints its active style.
    win->paint.activeId = win->mouseDown ? win->pressedId : 0;
    win->paint.focusId = win->focusId;
    win->paint.mouseX = win->mouseX;
    win->paint.mouseY = win->mouseY;
    win->paint.scrollDragId =
        (win->mouseDown || win->touchScrollbarDrag) ? win->scrollDragId : 0;
    win->paint.scrollDragHorizontal = win->scrollDragHorizontal;
    win->paint.picking = win->inspector.picking;
    win->paint.wantsAnimFrame = false;
    win->paint.pickHit = false;
    win->paint.paintDepth = 0;
    win->paint.hitParent = -1;
    win->paint.hasHitMask = false;
    win->paint.hitMask = {};
    win->paint.pickTier = 0;
    win->paint.pick = {};
    if (win->inspector.pending) {
        // The press is what this frame picks against, not the pointer.
        win->paint.mouseX = win->inspector.pendingX;
        win->paint.mouseY = win->inspector.pendingY;
    }
    TextMeasBeginFrame(&win->paint);
    // Remember whether this frame's trap was already open, then let the
    // current element tree declare its trap. A newly appearing trap takes
    // focus; an existing one only constrains Tab while focus remains in it.
    win->previousTrap = win->pendingTrap;
    win->pendingTrap = 0;
    win->pendingTrapHost = 0;
    win->pendingTrapEntry = FocusTrapEntry::Default;

    // Whatever the view pointed win->input at is the focused field. Start its
    // caret and stop the one that lost focus, so no app has to. Rust hangs
    // this off InputState::on_focus / on_blur, which is where InputFocus does
    // it too; this is the same handoff for a view that points win->input at a
    // field itself rather than calling InputFocus.
    if (win->input != win->prevInput) {
        if (win->prevInput) {
            BlinkStop(win->app, win, &win->prevInput->blink);
        }
        if (win->input) {
            BlinkStart(win->app, win, &win->input->blink);
        }
        win->prevInput = win->input;
    }

    // AutoScroll's tick. Rust spawns a 16 ms background task per state; the
    // frame is that clock here, so one tick is one frame and the request for
    // the next keeps it running while the pointer stays out at the edge. The
    // selection is re-run at the pointer's last place, since the content has
    // moved under it.
    // A held touch handle scrolls the same way (touch.rs update_edge_drag),
    // with no button down.
    if (win->input && win->input->autoScroll.IsActive() &&
        (win->mouseDown || win->input->touchDragging)) {
        InputState* s = win->input;
        double was = s->scrollY;
        s->scrollY += s->autoScroll.delta;
        if (s->scrollY < 0) {
            s->scrollY = 0;
        }
        double most = s->contentH - s->viewH;
        if (most < 0) {
            most = 0;
        }
        if (s->scrollY > most) {
            s->scrollY = most;
        }
        if (s->scrollY != was && s->autoScroll.hasLastDrag &&
            s->touchDragging) {
            InputExtendEdgeDragTo(s, win->app, win, s->autoScroll.lastDrag);
        } else if (s->scrollY != was && s->autoScroll.hasLastDrag) {
            bool affinity = false;
            int columns = 0;
            int offset = InputIndexForPosition(
                s, &win->paint, s->autoScroll.lastDrag.x,
                s->autoScroll.lastDrag.y, &affinity, &columns);
            if (s->columnSelectStart.IsValid()) {
                InputBuildColumnarSelection(
                    s, win->app, win, s->columnSelectStart, {offset, columns});
            } else {
                InputSelectToWithAffinity(s, win->app, win, offset, affinity);
            }
        }
        WindowRequestAnimationFrame(win);
    }

    // The window's own selection, before the view builds: an application
    // only says Selectable() on its text, the way Rust has the window drive
    // every registered run.
    WindowSelectionApply(win);
    uint64_t paintedSelection = TextSelectionRangesKey(win);
    win->paint.selectionReflow = &selection;
    win->paint.paintVirtualSelection = false;

    // A request no scroller took last frame is not this frame's.
    win->hasAutoscroll = false;

    // The three phases, timed apart, for GPUI_FRAME_BENCH.
    double tBuild0 = TimeNow();
    // The views this frame is made of, collected as they render: what a
    // notify aims at. GPUI's Window::dirty_views is filled the same way.
    win->rendered.len = 0;
    VecClear(win->debugViewRoots);
    win->hasRovingTabs = false;
    win->hasRovingRadios = false;
    win->hasRovingToggles = false;
    win->hasLiveRegions = false;
    El* root = EntityRender(win->app, win, win->frameArena, win->root);
    // Rust draws the prompt in place of a drag or a tooltip.
    El* prompt = win->prompt.IsValid()
                     ? EntityRender(win->app, win, win->frameArena, win->prompt)
                     : nullptr;
    if (prompt) {
        if (root) {
            root->Child(prompt);
        } else {
            root = prompt;
        }
    } else if (win->tooltip.IsValid()) {
        El* tooltip =
            EntityRender(win->app, win, win->frameArena, win->tooltip);
        if (tooltip) {
            if (root) {
                root->Child(tooltip);
            } else {
                root = tooltip;
            }
        }
    }
    gFrameBuildSecs = TimeNow() - tBuild0;

    // Every named element's id, joined with its ancestors'. Before layout,
    // because the hit rects paint reads and the focus rects FocusCollect
    // gathers are both keyed by what this fills in.
    IdsCollect(root);
    if (win->hasRovingTabs) {
        TabsPrepareFocus(win, root);
    }
    if (win->hasRovingRadios) {
        RadiosPrepareFocus(win, root);
    }
    if (win->hasRovingToggles) {
        ToggleGroupsPrepareFocus(win, root);
    }

    win->paint.app = win->app;
    win->paint.window = win;
    const RuntimeStyle& th = RuntimeStyleNow(win->app);
    CanvasClear(&win->paint,
                win->paint.transparent ? RgbaTransparent() : th.background);
    gFrameLayoutSecs = 0;
    gFramePaintSecs = 0;
    double tLay0 = TimeNow();
    FocusLostEvent lostFocus;
    if (root) {
        if (!win->layout) {
            win->layout = LayoutCacheNew();
        }
        // The window's text style: one rem, in the theme's foreground.
        LayoutEl(&win->paint, root, 0, 0, dipW, dipH, WindowRemSize(win),
                 th.foreground, win->layout);
        FocusCollect(win, root,
                     win->onFocusLost.IsValid() ? &lostFocus : nullptr);
    }
    AccessibilityProject(win, root, headless);
    double tPaint0 = 0;
    if (root) {
        // A dialog that has just opened takes focus into itself, which is what
        // Rust gets from tracking focus on the trap container.
        FocusTrapApplyPending(win);
        gFrameLayoutSecs = TimeNow() - tLay0;
        tPaint0 = TimeNow();
        if (win->paint.paintVirtualSelection) {
            win->paint.selA = win->paint.selB = -1;
            win->paint.selPoints = false;
        }
        PaintEl(&win->paint, root);
    }
    win->paint.selectionReflow = nullptr;
    win->paint.paintVirtualSelection = false;
    if (!TextSelectionRowsFollow(win, selection))
        WindowSelectionRestoreReflow(win, selection);
    // The text may have moved under the ends of the selection.
    WindowSelectionApply(win);
    if (TextSelectionRangesKey(win) != paintedSelection)
        WindowRequestAnimationFrame(win);
    if (root) gFramePaintSecs = TimeNow() - tPaint0;
    // A scroll offset layout clamped (the box grew past its content) is
    // reported once the frame is painted: the listener sets its own state and
    // asks for the frame that draws the corrected offset.
    if (len(win->scrollClampNotes) > 0) {
        for (int i = 0; i < len(win->scrollClampNotes); i++) {
            Window::ScrollClampNote note = win->scrollClampNotes[i];
            if (note.listener.IsValid()) {
                ListenerCall(win->app, win, note.listener, &note.ev);
            }
        }
        VecClear(win->scrollClampNotes);
    }
    // Native children are external to the scene and do not disappear by
    // themselves when the element that painted them is omitted.
    for (int i = len(win->paintedNativeSurfaces) - 1; i >= 0; i--) {
        const auto surface = win->paintedNativeSurfaces[i];
        if (surface.frame == win->frameSeq) continue;
        VecRemoveAtFast(win->paintedNativeSurfaces, i);
        ListenerCall(win->app, win, surface.onOmitted, nullptr);
    }
    ScrollbarEndLostDrag(win);
    // A Scrolling scrollbar part-way through its fade wants the next frame.
    // One ask for the whole tree, after it has painted, the way Rust's
    // scrollbar schedules its own idle timer.
    if (win->paint.wantsAnimFrame) {
        WindowRequestAnimationFrame(win);
    }
    // The element the pointer is over while picking, and the one already
    // picked: GPUI paints the same two highlights over everything.
    win->paint.paintLayer = kPaintLayerInspector;
    if (win->inspector.on) {
        const RuntimeStyle& ith = RuntimeStyleNow(win->app);
        if ((win->inspector.picking || win->inspector.pending) &&
            win->paint.pickHit) {
            Bounds b = win->paint.pick.bounds;
            FillRound(&win->paint, b.x, b.y, b.w, b.h, 0,
                      RgbaOpacity(ith.inspectorAccent, 0.2f));
            DrawRoundStroke(&win->paint, b.x, b.y, b.w, b.h, 0, 1,
                            ith.inspectorAccent);
        } else if (win->inspector.hasPick) {
            Bounds b = win->inspector.pick.bounds;
            DrawRoundStroke(&win->paint, b.x, b.y, b.w, b.h, 0, 1,
                            ith.inspectorAccent);
        }
    }

    win->paint.paintLayer = kPaintLayerTree;

    double tEnd0 = TimeNow();
    bool targetEnded = true;
    if (!headless) {
        targetEnded = PaintTargetEnd(&win->paint);
    }
    // The present goes with the painting: on the GPU path it is where the
    // multisampled surface is resolved, which is part of what drawing cost.
    gFramePaintSecs += TimeNow() - tEnd0;
    TextMeasEndFrame(&win->paint);
    LayoutDumpFrame(win, root);

    // Text-selection participants report their geometry while their view
    // renders. Rust schedules this sweep for the next-frame callback after
    // paint, so registration is independent of whether the lifecycle element
    // or a participant painted first.
    WindowSelectionFinishFrame(win);

    // The pick a press asked for is settled against the frame it aimed at.
    if (win->inspector.pending) {
        if (win->paint.pickHit) {
            win->inspector.pick = win->paint.pick;
            win->inspector.hasPick = true;
        }
        win->inspector.pending = false;
        win->inspector.picking = false;
        AppInvalidate(win);
    }

    // The transitions of anything the frame did not build are dropped, which
    // is GPUI's element state going with the element. Something that comes
    // back on screen starts its entrance again rather than resuming one.
    WindowMotionSweep(win);
    WindowScrollFadeSweep(win);
    // So is what an element kept in frame-scoped keyed state.
    WindowKeyedSweep(win);
    // A trigger that was not painted has no hover-leave to send. The
    // overlay it opened is cancelled here, once this frame's hits exist.
    TooltipDismissRemoved(win);
    TooltipUpdateLinkAtPointer(win);
    TextViewReportLinkHover(win);
    // Scrolling or reflow can move a different link under a still pointer.
    if (HoveredTextLink(win) != win->paint.hoveredTextLink) {
        win->redrawAfterFrame = true;
    }
    // A shape the element under a resting pointer changed shows now.
    if (win->pointerInWindow) {
        UpdateCursor(win, win->mouseX, win->mouseY);
    }

    // A picture is still on its way: this frame asked image.h for it and got
    // nothing. Nothing else need be keeping the window awake, so arm the
    // clock here — WindowTimerTick repaints while HttpFetchPending is
    // non-zero, and the picture appears the frame after the worker lands.
    if (HttpFetchPending() > 0) {
        PlatSetTimer(win, WindowTimerMs(win));
    }

    // Let newly opened traps and anything that took focus while painting
    // settle before the listener can restore focus to the remaining tree.
    if (lostFocus.lost.IsValid() && !WindowFocused(win).IsValid()) {
        ListenerCall(win->app, win, win->onFocusLost, &lostFocus);
    }

    // Record the frame for the trace. GPUI times Window::draw, which is this
    // whole function: build the element tree, lay it out, paint it.
    double drawEnd = TimeNow();
    FrameTiming timing;
    timing.drawAt = drawStart;
    timing.drawSecs = (float)(drawEnd - drawStart);
    timing.invalidations = win->invalidations;
    win->invalidations = 0;
    // The present happened inside PaintTargetEnd above, so this is the closest
    // thing to GPUI's `present_end` the runtime has; a frame the scene did not
    // present carries no present time at all.
    bool presented = targetEnded && !headless &&
                     !(SceneOn() && scene::SkipPresent(&win->paint));
    timing.presentAt = presented ? drawEnd : -1;
    timing.buildSecs = (float)gFrameBuildSecs;
    timing.layoutSecs = (float)gFrameLayoutSecs;
    timing.paintSecs = (float)gFramePaintSecs;
    win->frameTrace[win->frameSeq % (uint64_t)kFrameTraceCap] = timing;
    win->lastDrawTime = drawEnd;
    InteractionBenchRecord(win, timing);
    win->frameSeq++;
    FrameBenchTick(win, timing.drawSecs);
    // The device was lost and the target dropped with it: what this frame
    // drew never reached the screen, and nothing else is going to ask for
    // the frame that recreates the target.
    if (!targetEnded) {
        AppInvalidate(win);
    }
    TextViewSelectionReportsFinishFrame(win);
}

bool WindowIsTransparent(const Window* win) {
    return win && win->paint.transparent;
}

// A call made while rendering (a shell API on Windows) can pump messages and
// paint again; the nested frame would reset the arena the outer one builds in.
static void DrawFrameOnce(Window* win, void* native, int pxW, int pxH,
                          float dipW, float dipH, bool headless) {
    if (!win) {
        return;
    }
    if (win->inDrawFrame) {
        win->redrawAfterFrame = true;
        return;
    }
    win->inDrawFrame = true;
    DrawFrame(win, native, pxW, pxH, dipW, dipH, headless);
    win->inDrawFrame = false;
    if (win->redrawAfterFrame) {
        win->redrawAfterFrame = false;
        AppInvalidate(win);
    }
}

#if GPUI_WINDOW_IN_TREE
void AppInvalidate(Window* win) {
    if (!win) {
        return;
    }
    win->invalidations++;
    win->dirty = true;
    PlatInvalidate(win);
}

void ClipboardSetText(Window* win, Str text) {
    if (TestPlatformClipboardWrite(text)) {
        return;
    }
    if (!text.s || len(text) <= 0) {
        return;
    }
    PlatClipboardSetText(win, text);
}

WindowAppearance AppWindowAppearance(App* app) {
    if (app && app->driverAppearanceOverridden) return app->driverAppearance;
    return PlatWindowAppearance();
}

void AppOnWindowAppearanceChanged(App* app, WindowAppearanceFn fn) {
    if (!app) {
        return;
    }
    bool first = !app->onWindowAppearance;
    app->onWindowAppearance = fn;
    app->lastWindowAppearance = AppWindowAppearance(app);
    if (first && fn) {
        PlatWatchWindowAppearance();
    }
}

void AppWindowAppearanceChanged(App* app) {
    if (!app || !app->onWindowAppearance) {
        return;
    }
    WindowAppearance now = AppWindowAppearance(app);
    if (now == app->lastWindowAppearance) {
        return;
    }
    app->lastWindowAppearance = now;
    app->onWindowAppearance(app, now);
}

static OpenExternalHookFn gOpenExternalHook = nullptr;

void SetOpenExternalHook(OpenExternalHookFn fn) {
    gOpenExternalHook = fn;
}

bool OpenExternalHooked(Str urlOrPath, bool isPath) {
    return gOpenExternalHook && gOpenExternalHook(urlOrPath, isPath);
}

bool ClipboardSetImage(Window* win, const uint8_t* png, int pngLen) {
    if (!png || pngLen <= 0) {
        return false;
    }
    return PlatClipboardSetImage(win, png, pngLen);
}

bool ClipboardSetPaths(Window* win, Str paths, bool cut) {
    if (TestPlatformClipboardWritePaths(paths, cut)) {
        return len(paths) > 0;
    }
    if (len(paths) <= 0) {
        return false;
    }
    return PlatClipboardSetPaths(win, paths, cut);
}

bool ClipboardHasImage(Window* win) {
    ClipboardItem simulated;
    if (TestPlatformClipboardRead(GetTempArena(), &simulated)) {
        return simulated.HasImage();
    }
    return PlatClipboardHasImage(win);
}

bool ClipboardHasPaths(Window* win) {
    ClipboardItem simulated;
    if (TestPlatformClipboardRead(GetTempArena(), &simulated)) {
        return simulated.HasExternalPaths();
    }
    return PlatClipboardHasPaths(win);
}

void ClipboardClear(Window* win) {
    if (TestPlatformClipboardWrite(Str{})) {
        return;
    }
    PlatClipboardClear(win);
}

Str ClipboardGetText(Arena* a, Window* win) {
    ClipboardItem simulated;
    if (TestPlatformClipboardRead(a, &simulated)) {
        return simulated.text;
    }
    return PlatClipboardGetText(a, win);
}

ClipboardItem ClipboardGetItem(Arena* a, Window* win) {
    ClipboardItem simulated;
    if (TestPlatformClipboardRead(a, &simulated)) {
        return simulated;
    }
    return PlatClipboardGetItem(a, win);
}
#endif

bool WindowButtonSupport::Has(WindowButton button) const {
    switch (button) {
        case WindowButton::Minimize:
            return minimize;
        case WindowButton::Maximize:
            return maximize;
        case WindowButton::Close:
            return true;
        case WindowButton::Unset:
            return false;
    }
    return false;
}

static void ParseWindowButtonSide(Str text, WindowButton* out) {
    int count = 0;
    for (int start = 0; start < len(text) && count < kWindowButtonsPerSide;) {
        int end = start;
        while (end < len(text) && text.s[end] != ',') end++;
        Str token = StrTrimAscii(Str(text.s + start, end - start));
        start = end + 1;
        if (StrEq(token, StrL("minimize")))
            out[count++] = WindowButton::Minimize;
        else if (StrEq(token, StrL("maximize")))
            out[count++] = WindowButton::Maximize;
        else if (StrEq(token, StrL("close")))
            out[count++] = WindowButton::Close;
    }
}

bool WindowButtonLayoutParse(Str specification, WindowButtonLayout* out) {
    if (!out) return false;
    int split = 0;
    while (split < len(specification) && specification.s[split] != ':') split++;
    if (split == len(specification)) return false;
    WindowButtonLayout layout;
    layout.physicalSides = true;
    for (auto& button : layout.right) button = WindowButton::Unset;
    ParseWindowButtonSide(Str(specification.s, split), layout.left);
    ParseWindowButtonSide(
        Str(specification.s + split + 1, len(specification) - split - 1),
        layout.right);
    *out = layout;
    return true;
}

void WindowDrawFrame(Window* win, void* native, int pxW, int pxH, float dipW,
                     float dipH) {
    DrawFrameOnce(win, native, pxW, pxH, dipW, dipH, false);
}

void WindowDrawFrameHeadless(Window* win, float dipW, float dipH) {
    DrawFrameOnce(win, nullptr, 0, 0, dipW, dipH, true);
}

#if GPUI_DRIVER_RECORDING
bool DriverCaptureFrame(Window* win, int pxW, int pxH, uint8_t* bgra) {
    if (!win || !win->running || win->inDrawFrame || !bgra) return false;
    float scale = win->paint.dpi > 0 ? win->paint.dpi / 96.f : 1.f;
    PaintCtx offscreen;
    offscreen.pa = win->app->paint;
    if (!PaintTargetBeginOffscreenScaled(&offscreen, pxW, pxH, scale)) {
        return false;
    }
    PaintTarget* native = win->paint.rt;
    win->paint.rt = offscreen.rt;
    WindowRequestAnimationFrame(win);
    WindowDrawFrameHeadless(win, win->paint.viewW, win->paint.viewH);
    win->paint.rt = native;
    bool captured = PaintTargetEndOffscreen(&offscreen, bgra);
    if (win->plat) AppInvalidate(win);
    return captured;
}
#endif

// The hit rect an element id painted, from the last frame. The tree is
// Whether the frame gave this id a focus handle. CollectFocus walks the tree
// for `FocusId`, so an element that only has `Click(id)` is missing here.
static bool FocusIdIsFocusable(Window* win, int id) {
    for (int i = 0; i < len(win->focusEls); i++) {
        if (win->focusEls[i].id == id) {
            return true;
        }
    }
    return false;
}

// And whether it asked to take focus from a press. GPUI's `track_focus` gives
// an element a handle and a place in the Tab order and nothing else; the
// widgets that focus on a click say so themselves.
static bool FocusIdTakesPress(Window* win, int id) {
    for (int i = 0; i < len(win->focusEls); i++) {
        if (win->focusEls[i].id == id) {
            return win->focusEls[i].focusOnPress;
        }
    }
    return false;
}

// rebuilt every frame, so an id is the only handle that survives one.

// The index of the topmost hit rect containing (x, y), or -1: the leaf of
// the chain the pointer is on.
static int HitLeafAt(const PaintCtx& paint, float x, float y,
                     bool wheel = false) {
    for (int i = len(paint.hits) - 1; i >= 0; i--) {
        const HitRect& hit = paint.hits[i];
        if ((wheel || !hit.wheelHitOnly) && hit.bounds.Contains({x, y})) {
            return i;
        }
    }
    return -1;
}

// The last hit rect painted with this id, or -1.
static int HitIndexById(Window* win, int id) {
    if (!win || !id) {
        return -1;
    }
    for (int i = len(win->paint.hits) - 1; i >= 0; i--) {
        if (win->paint.hits[i].id == id) {
            return i;
        }
    }
    return -1;
}

static const HitRect* HitRectById(Window* win, int id) {
    int i = HitIndexById(win, id);
    return i < 0 ? nullptr : &win->paint.hits[i];
}

static const HitRect* HitRectByFocusId(Window* win, int focusId) {
    if (!win || !focusId) {
        return nullptr;
    }
    for (int i = len(win->paint.hits) - 1; i >= 0; i--) {
        if (win->paint.hits[i].focusId == focusId) {
            return &win->paint.hits[i];
        }
    }
    return nullptr;
}

// `hovered` in GPUI is asked of an element — bounds containment on the top
// layer — not of the one box the hit test names, so a wrapper with an
// on_hover hears the pointer arrive even when a button inside it is what was
// hit. The enclosing hit rects are that set: each of them contains the
// pointer, and two absolutely placed siblings are not inside one another, so
// the chain is what bounds containment would have found anyway.
//
// The element and everything it is inside of, innermost first.
static const int kHoverChainMax = 32;
static int HoverChain(Window* win, int ix, int* out) {
    int n = 0;
    while (ix >= 0 && ix < len(win->paint.hits) && n < kHoverChainMax) {
        out[n++] = ix;
        ix = win->paint.hits[ix].parent;
    }
    return n;
}

static bool InChain(const int* chain, int n, int ix) {
    for (int i = 0; i < n; i++) {
        if (chain[i] == ix) {
            return true;
        }
    }
    return false;
}

// A long press offered to the element under the finger and its ancestors.
// Answers whether one of them claimed it.
static bool ElementLongPress(Window* win, const LongPressEvent& ev) {
    if (!win || ev.phase != TouchPhase::Started) {
        return false;
    }
    win->defaultPrevented = false;
    Point at = {ev.startPosition.x, ev.startPosition.y};
    int ix = HitLeafAt(win->paint, at.x, at.y);
    while (ix >= 0 && ix < len(win->paint.hits)) {
        HitRect hr = win->paint.hits[ix];
        int parent = hr.parent;
        if (hr.onLongPress.IsValid()) {
            LongPressEvent local = ev;
            local.el = hr.bounds;
            ListenerCall(win->app, win, hr.onLongPress, &local);
            if (win->defaultPrevented) {
                return true;
            }
        }
        ix = parent;
    }
    return false;
}

// Only what changed hears anything: a box the pointer was already inside and
// is still inside stays hovered, which is what makes on_hover a pair of edges
// rather than a report every move.
static void WindowHoverChanged(Window* win, int wasId, int nowId) {
    int wasC[kHoverChainMax];
    int nowC[kHoverChainMax];
    int nWas = HoverChain(win, HitIndexById(win, wasId), wasC);
    int nNow = HoverChain(win, HitIndexById(win, nowId), nowC);
    // The handlers are copied out first: one of them can rebuild the tree,
    // and the frame these indices point into goes with it.
    Listener leaving[kHoverChainMax];
    Listener entering[kHoverChainMax];
    int nLeaving = 0;
    int nEntering = 0;
    for (int i = 0; i < nWas; i++) {
        const HitRect& hr = win->paint.hits[wasC[i]];
        if (hr.onHover.IsValid() && !InChain(nowC, nNow, wasC[i])) {
            leaving[nLeaving++] = hr.onHover;
        }
    }
    // Outermost first, so a card hears its trigger before the box around it.
    for (int i = nNow - 1; i >= 0; i--) {
        const HitRect& hr = win->paint.hits[nowC[i]];
        if (hr.onHover.IsValid() && !InChain(wasC, nWas, nowC[i])) {
            entering[nEntering++] = hr.onHover;
        }
    }
    HoverEvent left = {false};
    HoverEvent entered = {true};
    for (int i = 0; i < nLeaving; i++) {
        ListenerCall(win->app, win, leaving[i], &left);
    }
    for (int i = 0; i < nEntering; i++) {
        ListenerCall(win->app, win, entering[i], &entered);
    }
}

// ─── input ────────────────────────────────────────────────────────────────

// The press is this window's for as long as the button is down: GPUI grabs
// the pointer so a drag can leave the window and still be heard, and the
// release that ends it is the one that must never go missing.
static void SetMouseDown(Window* win, bool down) {
    if (win->mouseDown == down) {
        return;
    }
    win->mouseDown = down;
    PlatSetMouseCapture(win, down);
}

static bool SliderKeyStep(Window* win, int key);
static bool SemanticKeyStep(Window* win, int key, bool ctrl, bool alt);
static bool PageScrollBy(Window* win, int dir);

// The focused control has a click, so an unmodified Enter belongs to it.
static bool FocusedClickClaimsEnter(const Window* win) {
    if (!win || !win->focusId) {
        return false;
    }
    for (const HitRect& hit : win->paint.hits) {
        if (hit.focusId != win->focusId) {
            continue;
        }
        if (hit.onClick.IsValid() || hit.listener.IsValid() ||
            hit.clickAction) {
            return true;
        }
    }
    return false;
}

static bool WindowKeyDownDispatch(Window* win, int key, bool shift, bool ctrl,
                                  bool alt, bool platform, bool function,
                                  KeyDownFlags flags) {
    // The focused field gets the chord first, as GPUI dispatches an action to
    // whatever has focus before anything else sees the key. The view's own
    // subscription still hears it — that is Rust's cx.propagate(), which every
    // action the input does not consume ends with — but a key the field ate is
    // not also an Enter on the focused element.
    //
    // Unless a sequence is half-finished: the rest of a binding written as
    // "ctrl-k ctrl-o" belongs to the keymap and to nothing else, which is
    // what GPUI's matcher running ahead of the text input buys. Both the
    // field and the page's own Copy stand aside for it. The matcher still
    // has to see the keystroke — it is the only thing that can finish the
    // sequence or drop it — so `held` gates everything but the resolve.
    bool held = KeymapPending();
    win->eatChar = false;
    win->unclaimedEnterHost = 0;
    // GPUI's key-down listener clears `pending_keyboard_down` for every
    // keystroke that is not the activating one, and the activating case is
    // re-armed at the end. Cleared here so none of the returns on the way —
    // a chord that ran an action, a key the field took — leave an Enter-down
    // waiting to click on its release.
    bool wasKeyPressPending = win->keyPressPending;
    win->keyPressPending = false;
    bool eaten = false;

    // cx.intercept_keystrokes: ahead of the keymap and the key listeners, so
    // a recorder can take the shortcut the binding would otherwise run.
    {
        KeystrokeEvent intercept = {};
        intercept.key = key;
        intercept.modifiers.shift = shift;
        intercept.modifiers.control = ctrl;
        intercept.modifiers.alt = alt;
        intercept.modifiers.platform = platform;
        intercept.modifiers.function = function;
        if (!WindowRunKeystrokeInterceptors(win, &intercept)) {
            win->eatChar = true;
            win->eatReturn = false;
            AppInvalidate(win);
            return true;
        }
    }

    // The chord, resolved once. The matcher holds a half-finished sequence on
    // itself, so asking it twice for one keystroke would append the chord
    // twice; the answer is taken here and handed to whoever wants it.
    // GPUI tries every binding the chord completes, innermost context first,
    // and stops when a handler keeps the action. An empty settings search
    // passes Escape on so the dialog outside it can close.
    int64_t actionArgs[kMaxKeyMatches] = {};
    uint32_t actions[kMaxKeyMatches] = {};
    int nActions = 0;
    bool actionPending = false;
    nActions = WindowResolveKeyActions(win, key, shift, ctrl, alt, platform,
                                       function, actions, actionArgs,
                                       kMaxKeyMatches, &actionPending);
    uint32_t action = nActions > 0 ? actions[0] : 0;
    int64_t actionArg = nActions > 0 ? actionArgs[0] : 0;
    if (actionPending) {
        // Begun a sequence: nothing under the keymap sees this keystroke.
        win->eatChar = true;
        win->eatReturn = false;
        AppInvalidate(win);
        return true;
    }

    // capture_key_down: the elements around the focus, outermost first,
    // before the focused field or the keymap. GPUI runs the key listeners'
    // Capture phase ahead of both, and one that prevents the default ends the
    // keystroke there.
    if (!held) {
        KeyEvent kc = {};
        kc.vk = key;
        kc.down = true;
        kc.shift = shift;
        kc.ctrl = ctrl;
        kc.alt = alt;
        kc.platform = platform;
        kc.function = function;
        kc.held = flags.held;
        kc.preferCharacterInput = flags.preferCharacterInput;
        kc.imeInProgress = flags.imeInProgress;
        if (WindowDispatchKeyCaptureEvent(win, &kc)) {
            win->eatChar = true;
            win->eatReturn = false;
            AppInvalidate(win);
            return true;
        }
    }

    // The click's own key-down listener skips a key that a capture handler
    // prevented: it arms nothing, and a press already waiting for its release
    // keeps waiting.
    bool capturePrevented = win->defaultPrevented;

    // The focused field first, which is where its own key context puts it:
    // the bindings that resolved above are the ones state.rs installs, and
    // `Input` is the innermost context on the way out from the field.
    bool triedInput = !held && action && win->input && win->input->focused;
    if (triedInput) {
        InputAction act = InputActionOf(action, actionArg);
        // Enter's modifiers are part of the resolved action's payload.
        bool sh =
            act == InputAction::Enter ? InputEnterShift(actionArg) : shift;
        bool secondary =
            act == InputAction::Enter && InputEnterSecondary(actionArg);
        eaten = InputPerform(win->input, win->app, win, act, sh, secondary);
        if (eaten) {
            // Taken; nothing further looks at it, including a binding
            // further out that the field's own context shadowed.
            action = 0;
            nActions = 0;
        }
    }
    // Copy, once the focused field has had its go: a field with a selection
    // of its own copied that, and this is the page's selection — Rust's
    // TextSelection::selected_text, on the same chord. Nothing selected
    // leaves the key to whatever else wants it.
    if (!held && !eaten && key == KeyC && KeySecondary(ctrl, platform) &&
        !shift && !alt) {
        eaten = WindowSelectionCopy(win);
    }
    // The focused slider's arrows, before anything else looks at them: an
    // element bound to a SliderState is a slider whatever else it is.
    if (!held && !eaten && !shift && !ctrl && !alt && !platform && !function &&
        SliderKeyStep(win, key)) {
        win->eatChar = true;
        return true;
    }
    // A spinbutton's focused editor inherits the semantic operations from
    // its frame. Up/down invoke the same operation as assistive technology
    // and the two step buttons; horizontal arrows remain editor movement.
    if (!held && !eaten && SemanticKeyStep(win, key, ctrl, alt)) {
        win->eatChar = true;
        return true;
    }
    // A focused control with a click claims an unmodified Enter, the way
    // claim_enter does, so a dialog around it does not confirm. The click
    // itself is still made from the key release.
    if (!held && !eaten && key == KeyReturn && !shift && !ctrl && !alt &&
        !platform && !function && !flags.preferCharacterInput &&
        !flags.imeInProgress && FocusedClickClaimsEnter(win)) {
        win->defaultPrevented = true;
    }
    // div().on_key_down: the focused element's own listener, and then the
    // ones above it, before the keymap resolves the chord. A field that is
    // not a text editor reads keys here — the keymap has no action to give it
    // and `win->input` takes an InputState, which an OTP field is not.
    if (!held && !eaten) {
        KeyEvent kd = {};
        kd.vk = key;
        kd.down = true;
        kd.shift = shift;
        kd.ctrl = ctrl;
        kd.alt = alt;
        kd.platform = platform;
        kd.function = function;
        kd.held = flags.held;
        kd.preferCharacterInput = flags.preferCharacterInput;
        kd.imeInProgress = flags.imeInProgress;
        if (WindowDispatchKeyEvent(win, &kd)) {
            // The character it also arrives as belongs to the handler that
            // took the key, not to whatever is under it.
            win->eatChar = !kd.keepChar;
            AppInvalidate(win);
            return true;
        }
    }
    // The keymap, once the focused field has had its go: a field's own
    // editing is Rust's innermost key context, so a binding further out
    // cannot take a keystroke away from it. Each completed binding is tried
    // innermost first. A handler that propagates, or an action nobody
    // handled, lets the next context's binding run — GPUI's binding loop.
    // An action that is handled ends the keystroke here.
    if (!eaten) {
        for (int i = 0; i < nActions; i++) {
            // NoAction matches and stops the search. Nothing handles it, and
            // a binding further out — a popover's Confirm behind its content
            // — does not run. The focused control can still take the key.
            if (actions[i] == action::NoAction()) {
                break;
            }
            bool handled =
                (held || (i == 0 && triedInput))
                    ? WindowDispatchActionAfterInput(win, actions[i],
                                                     actionArgs[i])
                    : WindowDispatchAction(win, actions[i], actionArgs[i]);
            if (!handled) continue;
            // The character the keystroke also arrives as is the keymap's now:
            // the second chord of a sequence is an ordinary letter, and typing
            // it into the field underneath is what the binding was there to
            // stop.
            win->eatChar = true;
            win->eatReturn = false;
            AppInvalidate(win);
            return true;
        }
    }
    // A dialog host asked to confirm an Enter nothing else took. The keymap
    // has already had its turn, including a NoAction that left the key here.
    if (!eaten && !win->defaultPrevented && win->unclaimedEnterHost &&
        key == KeyReturn && !shift && !ctrl && !alt && !platform && !function &&
        !flags.preferCharacterInput && !flags.imeInProgress) {
        FocusHandle host;
        host.id = win->unclaimedEnterHost;
        win->unclaimedEnterHost = 0;
        if (WindowDispatchActionAtFocus(win, host, action::Confirm(), 0)) {
            win->eatChar = true;
            win->eatReturn = true;
            eaten = true;
        }
    }
    win->unclaimedEnterHost = 0;
    // The second chord of a sequence is the matcher's whether it finished a
    // binding nobody handled or finished nothing: Rust's matcher spends its
    // pending keystrokes either way and the window dispatches nothing else
    // for them, so the letter it also arrives as types nowhere.
    if (held) {
        win->eatChar = true;
        win->eatReturn = false;
        AppInvalidate(win);
        return true;
    }
    // The focus ring, last of the three: `tab` is bound on the window in
    // GPUI, the outermost key context there is, so a field indenting with it
    // and a binding over it both come first. Only a tab nobody wanted walks
    // the focus.
    if (!eaten && key == KeyTab && !ctrl && !alt && !platform && !function) {
        FocusTrapTab(win, shift);
        AppInvalidate(win);
        return true;
    }
    bool windowHandled = false;
    if (win->onKey.IsValid()) {
        KeyEvent ev = {};
        ev.vk = key;
        ev.down = true;
        ev.shift = shift;
        ev.ctrl = ctrl;
        ev.alt = alt;
        ev.platform = platform;
        ev.function = function;
        ev.held = flags.held;
        ev.preferCharacterInput = flags.preferCharacterInput;
        ev.imeInProgress = flags.imeInProgress;
        ListenerCall(win->app, win, win->onKey, &ev);
        windowHandled = !ev.propagate;
    }
    // PageUp / PageDown with no modifiers: a focused editor already moved
    // the caret by a page above. What is left is a text viewer (or any other
    // scrolled box) that has no keymap of its own — scroll it by its height.
    if (!eaten && !windowHandled && !shift && !ctrl && !alt && !platform &&
        (key == KeyPageUp || key == KeyPageDown)) {
        if (PageScrollBy(win, key == KeyPageUp ? -1 : 1)) {
            win->eatChar = true;
            AppInvalidate(win);
            return true;
        }
    }
    // Enter and Space both activate the focused element, and the press only
    // arms that: the click is made from the release, the same as the mouse's.
    // GPUI keeps the focus generation the keystroke went down at as
    // `pending_keyboard_down`, and its key-down listener clears it for every
    // other key — a chord that ran an action is not half of an activation.
    // A focused field takes the space as text instead, so it never arms.
    bool activates = (key == KeyReturn && !win->eatReturn) ||
                     (key == KeySpace && !(win->input && win->input->focused));
    bool modified = shift || ctrl || alt || platform || function;
    if (capturePrevented) {
        win->keyPressPending = wasKeyPressPending;
    } else {
        win->keyPressPending = activates && !modified && !eaten && win->focusId;
        win->keyPressGen = win->focusGen;
    }
    win->eatReturn = false;
    AppInvalidate(win);
    return eaten || windowHandled || win->keyPressPending;
}

bool WindowLastInputWasKeyboard(const Window* win) {
    return win && win->lastInputKeyboard;
}

// The pointer pressed without moving first: the window is back in mouse
// modality, and the element under the pointer (x, y) is hovered again. Rust
// recomputes the hover at the next paint; here the hover id is the hover, so
// it is put back now, with the on_hover edges it takes.
static void WindowPointerInput(Window* win, float x, float y) {
    if (!win->lastInputKeyboard) {
        return;
    }
    win->lastInputKeyboard = false;
    int id = HitTest(&win->paint, x, y);
    if (id != win->hoverId) {
        WindowHoverChanged(win, win->hoverId, id);
        win->hoverId = id;
    }
    AppInvalidate(win);
}

static bool IsModifierKeyCode(int key) {
    // VK_SHIFT/CONTROL/MENU, the left and right halves of each, the Windows
    // keys and caps lock: GPUI reports these as ModifiersChanged, which does
    // not move the modality.
    return key == KeyShift || key == KeyControl || key == KeyAlt ||
           key == 0x14 || key == 0x5B || key == 0x5C ||
           (key >= 0xA0 && key <= 0xA5);
}

// window.modifiers() after a key: what the event says is held, with a
// modifier key's own state taken from whether it went down or up. A change
// of the secondary modifier repaints a debug label, as paint_debug_info's
// ModifiersChanged listener refreshes the window.
static void WindowTrackModifiers(Window* win, int key, bool down, bool shift,
                                 bool ctrl, bool alt, bool platform,
                                 bool function) {
    Modifiers m;
    m.shift = shift;
    m.control = ctrl;
    m.alt = alt;
    m.platform = platform;
    m.function = function;
    if (key == KeyShift || key == 0xA0 || key == 0xA1) {
        m.shift = down;
    } else if (key == KeyControl || key == 0xA2 || key == 0xA3) {
        m.control = down;
    } else if (key == KeyAlt || key == 0xA4 || key == 0xA5) {
        m.alt = down;
    } else if (key == 0x5B || key == 0x5C) {
        m.platform = down;
    }
    WindowModifiersChanged(win, m);
}

// A letter or named key carries the modifiers that are down, but it is not
// itself a ModifiersChanged. GPUI updates that snapshot only from the
// modifier keys, and its test dispatch_keystroke leaves the listeners alone.
// Synthesizing a change here would make ShortcutInput treat the next key as
// a repeat of the one before it.
static void WindowSyncModifiers(Window* win, bool shift, bool ctrl, bool alt,
                                bool platform, bool function) {
    Modifiers m;
    m.shift = shift;
    m.control = ctrl;
    m.alt = alt;
    m.platform = platform;
    m.function = function;
    win->modifiers = m;
    win->pendingModifier = m;
}

void WindowModifiersChanged(Window* win, Modifiers m) {
    if (!win) {
        return;
    }
    const Modifiers& was = win->modifiers;
    bool changed = m.control != was.control || m.alt != was.alt ||
                   m.shift != was.shift || m.platform != was.platform ||
                   m.function != was.function;
    bool secondaryChanged = m.Secondary() != was.Secondary();
    bool altReleased = was.alt && !m.alt;
    bool altPressed = !was.alt && m.alt;
    win->modifiers = m;
    if (altPressed) {
        win->altUsed = false;
        win->altChord = false;
    }
    if (secondaryChanged && win->debugLabelShown) {
        AppInvalidate(win);
    }
    // PlatformInput::ModifiersChanged, which GPUI dispatches on the focus
    // path. A key that leaves the modifiers as they were is not one.
    if (changed) {
        ModifiersChangedEvent ev;
        ev.modifiers = m;
        WindowDispatchModifiersChanged(win, &ev);
    }
    // A modifier released with nothing else pressed since it went down is
    // the keystroke named after it: "shift", "control", "alt", "platform".
    // Interceptors see it before a binding such as "shift" can run.
    int wasMods = win->pendingModifier.Count();
    int nowMods = m.Count();
    int loneVk = 0;
    if (nowMods == 0 && wasMods == 1 && !win->pendingModifierSawOther) {
        if (win->pendingModifier.shift) {
            loneVk = KeyShift;
        } else if (win->pendingModifier.control) {
            loneVk = KeyControl;
        } else if (win->pendingModifier.alt) {
            loneVk = KeyAlt;
        } else if (win->pendingModifier.platform) {
            loneVk = 0x5B;
        }
    }
    if (wasMods == 0 && nowMods == 1) {
        win->pendingModifierSawOther = false;
    } else if (nowMods > 1) {
        win->pendingModifierSawOther = true;
    }
    win->pendingModifier = m;
    bool loneStopped = false;
    if (loneVk) {
        KeystrokeEvent intercept = {};
        intercept.key = loneVk;
        if (!WindowRunKeystrokeInterceptors(win, &intercept)) {
            loneStopped = true;
        } else {
            WindowDispatchKeyAction(win, loneVk, false, false, false, false,
                                    false);
        }
    }
    // GPUI sends an Alt released with no other key pressed as the keystroke
    // "alt". Observed after ModifiersChanged, as a keystroke observer is.
    // GPUI 0.3.0 still reports an Alt used for the mouse as that keystroke;
    // the observer reads altUsed and leaves the bar alone. A chord such as
    // Alt+X is not that keystroke. An interceptor that took the keystroke
    // keeps the observer from seeing it too.
    if (altReleased && !win->altChord && !loneStopped && win->app &&
        win->app->onKeystroke) {
        KeystrokeEvent ev;
        ev.key = KeyAlt;
        ev.modifiers = m;
        win->app->onKeystroke(win, &ev);
    }
}

Modifiers WindowPointerModifiers(const Window* win, Modifiers event) {
    if (win && !win->active && win->readPointerModifiers) {
        return win->readPointerModifiers();
    }
    return event;
}

float RevealAxisShift(float partStart, float partEnd, float viewStart,
                      float viewEnd) {
    float viewLen = viewEnd - viewStart;
    if (viewLen <= 0) {
        return 0;
    }
    float before = viewStart - partStart;
    float after = partEnd - viewEnd;
    float partLen = partEnd - partStart;
    if (before > 0 || partLen > viewLen) {
        return before;
    }
    if (after > 0) {
        return -after;
    }
    return 0;
}

void WindowNoteRevealTarget(Window* win, int focusId, Bounds bounds,
                            Bounds clip, int scrollCount) {
    if (!win || focusId == 0) {
        return;
    }
    RevealFocusNote note;
    note.focusId = focusId;
    note.bounds = bounds;
    note.clip = clip;
    int n = scrollCount < 0 ? len(win->revealStack) : scrollCount;
    int start = n > kRevealScrollCap ? n - kRevealScrollCap : 0;
    for (int i = start; i < n; i++) {
        const RevealScrollSlot& slot = win->revealStack[i];
        note.scrollIndex[note.scrollCount] = slot.scrollIndex;
        note.axisX[note.scrollCount] = slot.axisX;
        note.axisY[note.scrollCount] = slot.axisY;
        note.scrollCount++;
    }
    for (int i = 0; i < len(win->revealNotes); i++) {
        if (win->revealNotes[i].focusId == focusId) {
            win->revealNotes[i] = note;
            return;
        }
    }
    VecAppend(win->revealNotes, note);
}

static void ScrollbarEmit(Window* win, ScrollRect* s, float offsetX,
                          float offsetY);

static bool BoundsSame(Bounds a, Bounds b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static bool RevealNavKey(int key, bool ctrl, bool alt, bool platform,
                         bool function) {
    if (ctrl || alt || platform || function) {
        return false;
    }
    return key == KeyTab || key == KeyLeft || key == KeyRight || key == KeyUp ||
           key == KeyDown || key == KeyHome || key == KeyEnd ||
           key == KeyPageUp || key == KeyPageDown;
}

// Innermost scroller first. A clip that escapes the viewport is a deferred
// popup: leave that scroller, and the ones outside it, alone.
static void RevealKeyboardFocus(Window* win) {
    if (!win) {
        return;
    }
    RevealFocusNote* note = nullptr;
    for (int i = 0; i < len(win->revealNotes); i++) {
        if (win->revealNotes[i].focusId == win->focusId) {
            note = &win->revealNotes[i];
            break;
        }
    }
    if (!note) {
        return;
    }
    for (int s = note->scrollCount - 1; s >= 0; s--) {
        int ix = note->scrollIndex[s];
        if (ix < 0 || ix >= len(win->paint.scrolls)) {
            continue;
        }
        ScrollRect* rect = &win->paint.scrolls[ix];
        Bounds viewport = rect->bounds;
        if (!BoundsSame(BoundsIntersect(note->clip, viewport), note->clip)) {
            continue;
        }
        float nextX = rect->scrollX;
        float nextY = rect->scrollY;
        if (note->axisX[s]) {
            float dx = RevealAxisShift(note->bounds.x, note->bounds.Right(),
                                       viewport.x, viewport.Right());
            nextX = rect->scrollX - dx;
        }
        if (note->axisY[s]) {
            float dy = RevealAxisShift(note->bounds.y, note->bounds.Bottom(),
                                       viewport.y, viewport.Bottom());
            nextY = rect->scrollY - dy;
        }
        if (nextX != rect->scrollX || nextY != rect->scrollY) {
            float oldX = rect->scrollX;
            float oldY = rect->scrollY;
            ScrollbarEmit(win, rect, nextX, nextY);
            note->bounds.x -= rect->scrollX - oldX;
            note->bounds.y -= rect->scrollY - oldY;
        }
        note->bounds = BoundsIntersect(note->bounds, viewport);
    }
}

bool WindowKeyDown(Window* win, int key, bool shift, bool ctrl, bool alt,
                   bool platform, bool function, KeyDownFlags flags) {
    if (!win) {
        return false;
    }
    // Let capture handlers prevent the default for this keystroke.
    win->defaultPrevented = false;
    // A modifier key down is ModifiersChanged, not a keystroke. The keystroke
    // named after it arrives when that modifier is released alone.
    if (IsModifierKeyCode(key)) {
        WindowTrackModifiers(win, key, true, shift, ctrl, alt, platform,
                             function);
        return false;
    }
    WindowSyncModifiers(win, shift, ctrl, alt, platform, function);
    win->pendingModifierSawOther = true;
    if (win->modifiers.alt && !IsModifierKeyCode(key)) {
        win->altUsed = true;
        win->altChord = true;
    }
    // Window::dispatch_event: a KeyDown puts the window in keyboard modality
    // before anything handles it. `Hitbox::is_hovered` answers false from
    // then on, so the hovered element hears on_hover(false) once the key has
    // been handled — Rust defers it to the next paint, after the action.
    bool wasKeyboard = win->lastInputKeyboard;
    if (!IsModifierKeyCode(key)) {
        win->lastInputKeyboard = true;
        // InputState's intercept_keystrokes: every keystroke into a focused
        // field holds its caret lit, before any binding can consume it — a
        // copy that edits nothing still keeps the caret on screen.
        if (win->input && win->input->focused) {
            BlinkPause(win->app, win, &win->input->blink);
        }
    }
    int focusBefore = win->focusId;
    bool handled = WindowKeyDownDispatch(win, key, shift, ctrl, alt, platform,
                                         function, flags);
    // reveal_tab_focus.rs observe_navigation: after a plain navigation key,
    // scroll owners bring the newly focused control into view. Shift is
    // allowed. A modifier, a pointer, and a key that did not move focus are
    // not.
    if (win->lastInputKeyboard && win->focusId != focusBefore &&
        RevealNavKey(key, ctrl, alt, platform, function)) {
        RevealKeyboardFocus(win);
    }
    // WindowState observes every keystroke, whatever handled it.
    if (key == KeyEscape && !shift && !ctrl && !alt && !platform && !function) {
        TooltipDismissFromKeyboard(win);
    }
    // observe_keystrokes: after the keymap and the focus path, including a
    // key an app binding already took.
    if (win->app && win->app->onKeystroke && !IsModifierKeyCode(key)) {
        KeystrokeEvent ev;
        ev.key = key;
        ev.modifiers = win->modifiers;
        ev.action = handled ? 1 : 0;
        win->app->onKeystroke(win, &ev);
        if (!ev.propagate) {
            handled = true;
        }
    }
    if (!wasKeyboard && win->lastInputKeyboard) {
        if (win->hoverId) {
            WindowHoverChanged(win, win->hoverId, 0);
            win->hoverId = 0;
        }
        // The trigger is no longer hovered, so its tooltip hears the leave
        // the way Rust's hover listener does — a delayed one must not
        // appear over a reader who has moved to the keyboard.
        if (win->tooltipOwner) {
            win->tooltipOwner = false;
            TooltipRequestHide(win);
        }
        AppInvalidate(win);
    }
    return handled;
}

void WindowKeyUp(Window* win, int key, bool shift, bool ctrl, bool alt,
                 bool platform, bool function) {
    if (!win) {
        return;
    }
    // Each event starts with its default allowed; the press may have claimed
    // its own.
    win->defaultPrevented = false;
    if (IsModifierKeyCode(key)) {
        WindowTrackModifiers(win, key, false, shift, ctrl, alt, platform,
                             function);
    } else {
        WindowSyncModifiers(win, shift, ctrl, alt, platform, function);
    }
    // div().on_key_up: the focused element's own listener and the ones above
    // it, before the release is read as a keyboard activation. It never eats
    // the activation — GPUI's `on_key_up` observes the release rather than
    // claiming it — so what a handler stops is only the rest of this chain.
    {
        KeyEvent ku = {};
        ku.vk = key;
        ku.down = false;
        ku.shift = shift;
        ku.ctrl = ctrl;
        ku.alt = alt;
        ku.platform = platform;
        ku.function = function;
        WindowDispatchKeyUpEvent(win, &ku);
    }
    // The release consumes the pending press whatever it is: a clean
    // activation makes the click, and anything else — another key coming up
    // mid-press, a modifier that has since gone down — cancels it.
    bool pending = win->keyPressPending;
    int gen = win->keyPressGen;
    win->keyPressPending = false;
    if (!ClickFromKeyRelease(pending, gen, win->focusGen, key,
                             shift || ctrl || alt || platform || function)) {
        return;
    }
    // GPUI registers the keyboard activation on the painted element, so a
    // focus with nothing on screen behind it activates nothing.
    // An element tracking a FocusHandle is focused as the handle, not as
    // its click id, so look for the box that registered that focus too.
    const HitRect* focused = HitRectById(win, win->focusId);
    if (!focused) {
        focused = HitRectByFocusId(win, win->focusId);
    }
    if (!focused) {
        return;
    }
    // ClickEvent::Keyboard: no pointer was involved, so the position is the
    // element's own box, and there is no count or modifier to carry.
    ClickEvent ev = {0, 0, MouseButton::Left, win->focusId};
    ev.keyboard = true;
    ev.keyboardKey = key;
    ev.x = focused->bounds.CenterX();
    ev.y = focused->bounds.CenterY();
    ev.el = focused->bounds;
    // What a click on it would have run, and only that: a keyboard click
    // reaches the element's own listeners and the action it names, never the
    // window's unhandled-click path — nothing was clicked outside anything.
    HitRect hit = *focused;
    if (hit.listener.IsValid()) {
        ListenerCall(win->app, win, hit.listener, &ev);
    }
    if (hit.onClick.IsValid()) {
        hit.onClick.Call();
    }
    if (hit.clickAction) {
        WindowDispatchActionAtFocus(win, FocusHandle{hit.clickActionFocusId},
                                    hit.clickAction, hit.clickActionArg);
    }
    AppInvalidate(win);
}

void WindowChar(Window* win, uint32_t ch, bool ctrl, bool alt) {
    if (!win) {
        return;
    }
    if (win->onKey.IsValid() && ch >= 32) {
        KeyEvent ev = {};
        ev.ch = ch;
        ev.down = true;
        ev.ctrl = ctrl;
        ev.alt = alt;
        ListenerCall(win->app, win, win->onKey, &ev);
    }
    // A typed character reaches the focused field the way GPUI hands one to
    // the focused EntityInputHandler. The control codes are keys, not text:
    // backspace, tab, return and escape all came through WindowKeyDown
    // already, and Ctrl+letter arrives here as 1..26.
    bool ate = win->eatChar;
    win->eatChar = false;
    if (!ate && win->input && win->input->focused && ch >= 32 && ch != 127 &&
        !ctrl && !alt) {
        InputTypeChar(win->input, win->app, win, ch);
        ate = true;
    }
    // The focused element's own key listener hears the character half too:
    // a digit typed into an OTP field arrives as a WM_CHAR and never as a
    // chord the keymap could resolve.
    if (!ate && ch >= 32 && ch != 127 && !ctrl && !alt) {
        KeyEvent kd = {};
        kd.ch = ch;
        kd.down = true;
        if (WindowDispatchKeyEvent(win, &kd)) {
            AppInvalidate(win);
            return;
        }
    }
    AppInvalidate(win);
}

// cx.emit(SliderEvent::..) — the subscription lives on the state, the way
// InputState::onChange does.
static void SliderEmit(Window* win, SliderState* s, SliderEventKind kind) {
    if (!s->onChange.IsValid()) {
        return;
    }
    SliderEvent ev = {kind, s->value};
    ListenerCall(win->app, win, s->onChange, &ev);
}

static void SliderEmitStep(Window* win, const SliderState* s) {
    Listener listener = s->onChange;
    if (!listener.IsValid()) return;
    SliderEvent ev = {SliderEventKind::Change, s->value};
    ListenerCall(win->app, win, listener, &ev);
    ev.kind = SliderEventKind::Release;
    ListenerCall(win->app, win, listener, &ev);
}

bool WindowAccessibilityActive(Window* win) {
    return win &&
           (win->paint.headless || win->onAccessibilityAnnouncement.IsValid() ||
            PlatAccessibilityLabelsWanted(win));
}

void WindowOnAccessibilityAnnouncement(Window* win, Listener listener) {
    if (!win ||
        SameAnnouncementListener(win->onAccessibilityAnnouncement, listener))
        return;
    win->onAccessibilityAnnouncement = listener;
    win->accessibilityAnnouncementInitial = listener.IsValid();
    AppInvalidate(win);
}

const AccessibilityNode* WindowAccessibilityNode(const Window* win,
                                                 uint32_t nodeId) {
    if (!nodeId) {
        return nullptr;
    }
    int i = WindowAccessibilityNodeIndex(win, nodeId);
    return i < 0 ? nullptr : &win->accessibility[i];
}

int WindowAccessibilityNodeIndex(const Window* win, uint32_t nodeId) {
    if (!win) {
        return -1;
    }
    for (int i = 0; i < len(win->accessibility); i++) {
        if (win->accessibility[i].id == nodeId) {
            return i;
        }
    }
    return -1;
}

int WindowAccessibilityFocusIndex(const Window* win) {
    if (!win || !win->focusId) return -1;
    const auto& nodes = win->accessibility;
    for (int i = 0; i < len(nodes); i++) {
        if (nodes[i].focusId != win->focusId) continue;
        int focused = i;
        // The tree is in preorder. Only descendants of the keyboard-focused
        // semantic node can claim focus, and the last eligible claim wins.
        for (int j = i + 1; j < len(nodes) && nodes[j].parent >= i; j++) {
            if (nodes[j].info.activeDescendant) focused = j;
        }
        return focused;
    }
    return -1;
}

Str WindowAccessibilityTextValue(const AccessibilityNode& node) {
    if (node.document.text) {
        Str text = node.document.text(node.document.data);
        return text.s ? text : StrL("");
    }
    if (node.info.role == AccessibilityRole::Document) return node.info.value;
    if (!node.input || !AccessibilityRoleTakesText(node.info.role) ||
        node.info.role == AccessibilityRole::PasswordInput ||
        node.input->masked || !node.input->accessibilityValueExposed) {
        return {};
    }
    if (node.textExcerpt.s) return node.textExcerpt;
    if (!node.info.value.s || !InputExposesFullAccessibilityText(node.input)) {
        return {};
    }
    // Folded lines are left out of the value the frame collected. The live
    // document still holds them, so a folded field reads that snapshot.
    if (InputAccessibilityHidesBytes(node.input)) {
        return node.info.value;
    }
    Str text = InputValue(node.input);
    return text.s ? text : StrL("");
}

bool WindowAccessibilityHasText(const AccessibilityNode& node) {
    return node.document.text || WindowAccessibilityTextValue(node).s;
}

int WindowAccessibilityPartCount(const AccessibilityNode& node) {
    const AccessibilityDocumentSource& d = node.document;
    return d.partCount ? std::max(0, d.partCount(d.data)) : 0;
}

static bool AccessibilityPartValid(const AccessibilityNode& node, int part) {
    return part >= 0 && part < WindowAccessibilityPartCount(node);
}

Str WindowAccessibilityPartName(const AccessibilityNode& node, int part) {
    const AccessibilityDocumentSource& d = node.document;
    if (!d.partName || !AccessibilityPartValid(node, part)) return {};
    return d.partName(d.data, part);
}

Str WindowAccessibilityPartText(const AccessibilityNode& node, int part) {
    const AccessibilityDocumentSource& d = node.document;
    if (!d.partText || !AccessibilityPartValid(node, part)) return {};
    Str text = d.partText(d.data, part);
    return text.s ? text : StrL("");
}

bool WindowAccessibilityPartBounds(const AccessibilityNode& node, int part,
                                   Bounds* out) {
    const AccessibilityDocumentSource& d = node.document;
    if (!out || !d.partBounds || !AccessibilityPartValid(node, part)) {
        return false;
    }
    return d.partBounds(d.data, part, out);
}

bool WindowAccessibilityPartRange(const AccessibilityNode& node, int part,
                                  Selection* out) {
    const AccessibilityDocumentSource& d = node.document;
    if (!out || !d.partRange || !AccessibilityPartValid(node, part)) {
        return false;
    }
    int start = 0, end = 0;
    if (!d.partRange(d.data, part, &start, &end)) return false;
    *out = {start, end};
    return true;
}

bool WindowAccessibilityTextSelection(const AccessibilityNode& node,
                                      Selection* out) {
    if (!out) return false;
    if (node.document.text) {
        int start = 0, end = 0;
        if (!node.document.selection ||
            !node.document.selection(node.document.data, &start, &end)) {
            return false;
        }
        *out = {start, end};
        return true;
    }
    if (!WindowAccessibilityTextValue(node).s) return false;
    if (node.input) {
        out->start = InputAccessibilityVisibleOffset(
            node.input, node.input->selectedRange.start);
        out->end = InputAccessibilityVisibleOffset(
            node.input, node.input->selectedRange.end);
        if (node.textExcerpt.s) {
            out->start =
                std::max(0, std::min(out->start - node.textExcerptStart,
                                     len(node.textExcerpt)));
            out->end = std::max(0, std::min(out->end - node.textExcerptStart,
                                            len(node.textExcerpt)));
        }
        return true;
    }
    if (node.textSelectionStart < 0) return false;
    *out = {node.textSelectionStart, node.textSelectionEnd};
    return true;
}

bool WindowAccessibilitySetTextSelection(Window* win,
                                         const AccessibilityNode& node,
                                         Selection range, bool reversed) {
    Str text = WindowAccessibilityTextValue(node);
    if (!win || !node.input || !text.s) return false;
    if (range.start < 0 || range.end < 0 || range.start > len(text) ||
        range.end > len(text)) {
        return false;
    }
    int start = node.textExcerpt.s ? node.textExcerptStart : 0;
    int anchor = reversed ? range.end : range.start;
    int focus = reversed ? range.start : range.end;
    if (!InputAccessibilitySetTextSelection(
            node.input, win->app, win, start, start + len(text),
            node.textGivenRevision, node.textGivenFoldKey, start + anchor,
            start + focus)) {
        return false;
    }
    AppInvalidate(win);
    return true;
}

int WindowAccessibilityTextCaret(const AccessibilityNode& node) {
    if (node.input) {
        int focus = InputAccessibilityVisibleOffset(node.input,
                                                    InputCursor(node.input));
        if (node.textExcerpt.s) {
            focus = std::max(0, std::min(focus - node.textExcerptStart,
                                         len(node.textExcerpt)));
        }
        return focus;
    }
    Selection selection;
    if (node.document.text) {
        return WindowAccessibilityTextSelection(node, &selection)
                   ? selection.end
                   : 0;
    }
    return std::max(0, node.textSelectionEnd);
}

Selection AccessibilityTextLineAt(Str text, int offset) {
    offset = RopeClipOffset(text, offset, Bias::Left);
    int first = offset;
    while (first > 0 && text.s[first - 1] != '\n') {
        first--;
    }
    int end = offset;
    while (end < len(text) && text.s[end] != '\n') {
        end++;
    }
    return {first, end < len(text) ? end + 1 : end};
}

bool AccessibilityTextLineRange(Str text, int row, Selection* out) {
    if (!out || row < 0 || row >= RopeLinesLen(text)) return false;
    *out = AccessibilityTextLineAt(text, RopeLineStartOffset(text, row));
    return true;
}

bool WindowAccessibilityTextRangeBounds(Window* win,
                                        const AccessibilityNode& node,
                                        Selection range, Bounds* out) {
    Str text = WindowAccessibilityTextValue(node);
    if (!text.s || !out || !node.input || !InputIsSingleLine(node.input) ||
        !StrEq(text, node.info.value)) {
        return false;
    }
    Point start = {}, end = {};
    if (!InputLastCaretPoint(node.input, win, range.start, &start) ||
        !InputLastCaretPoint(node.input, win, range.end, &end)) {
        return false;
    }
    float left = std::max(node.bounds.x, std::min(start.x, end.x));
    float right = std::min(node.bounds.Right(), std::max(start.x, end.x));
    float top = std::max(node.bounds.y, start.y);
    float bottom =
        std::min(node.bounds.Bottom(), start.y + node.input->lastLineH);
    if (right < left || bottom <= top) return false;
    *out = {left, top, right - left, bottom - top};
    return true;
}

bool WindowAccessibilityPerform(Window* win, uint32_t nodeId,
                                AccessibilityAction action, Str value) {
    const AccessibilityNode* found = WindowAccessibilityNode(win, nodeId);
    if (!found) {
        return false;
    }
    // A listener may invalidate the window, so keep the frame record by value
    // before invoking application code.
    AccessibilityNode node = *found;
    uint8_t required = AccessibilityActionNone;
    switch (action) {
        case AccessibilityAction::Default:
            required = AccessibilityActionDefault;
            break;
        case AccessibilityAction::Focus:
            required = AccessibilityActionFocus;
            break;
        case AccessibilityAction::Increment:
            required = AccessibilityActionIncrement;
            break;
        case AccessibilityAction::Decrement:
            required = AccessibilityActionDecrement;
            break;
        case AccessibilityAction::SetValue:
            required = AccessibilityActionSetValue;
            break;
        case AccessibilityAction::Expand:
            required = AccessibilityActionExpand;
            break;
        case AccessibilityAction::Collapse:
            required = AccessibilityActionCollapse;
            break;
    }
    if (!(node.actions & required)) {
        return false;
    }
    ClickEvent ev = {};
    ev.x = node.bounds.CenterX();
    ev.y = node.bounds.CenterY();
    ev.id = node.clickId;
    ev.el = node.bounds;
    ev.keyboard = true;
    if (action == AccessibilityAction::Focus) {
        // input.rs handle_accessibility_focus: the node was collected on an
        // earlier frame, so an input disabled since then is asked again.
        if (node.input && node.input->disabled) {
            return false;
        }
        WindowSetFocusId(win, node.focusId);
        AppInvalidate(win);
        return true;
    }
    if (action == AccessibilityAction::Increment ||
        action == AccessibilityAction::Decrement) {
        Listener fn = action == AccessibilityAction::Increment
                          ? node.accessibilityIncrement
                          : node.accessibilityDecrement;
        Func0 direct = action == AccessibilityAction::Increment
                           ? node.accessibilityIncrementDirect
                           : node.accessibilityDecrementDirect;
        if (fn.IsValid()) {
            ListenerCall(win->app, win, fn, &ev);
        } else if (direct.IsValid()) {
            direct.Call();
        } else {
            int dir = action == AccessibilityAction::Increment ? 1 : -1;
            if (!node.slider ||
                !SliderStepThumb(node.slider, false,
                                 dir * SliderAccessibilityStep(node.slider))) {
                return false;
            }
            SliderEmitStep(win, node.slider);
        }
        AppInvalidate(win);
        return true;
    }
    if (action == AccessibilityAction::Expand ||
        action == AccessibilityAction::Collapse) {
        // A request that does not change the current state is offered and
        // ignored. A second request that would change it waits for the next
        // frame, even when the owner declines the first one.
        bool changing = action == AccessibilityAction::Expand
                            ? node.info.expanded == 0
                            : node.info.expanded != 0;
        if (!changing) return true;
        for (AccessibilityNode& live : win->accessibility) {
            if (live.id != node.id) continue;
            if (live.expandCollapseTaken) return true;
            live.expandCollapseTaken = true;
            break;
        }
        action = AccessibilityAction::Default;
    }
    if (action == AccessibilityAction::SetValue) {
        // handle_accessibility_set_value rechecks editability when the action
        // runs: InputReplaceAll is the programmatic path and lifts the edit
        // restrictions, so a field made read-only or disabled since the node
        // was collected must not be written through it.
        if (!InputAccessibilitySetValue(node.input, win->app, win, &value)) {
            return false;
        }
        AppInvalidate(win);
        return true;
    }

    if (node.accessibilityDefault.IsValid()) {
        ListenerCall(win->app, win, node.accessibilityDefault, &ev);
        AppInvalidate(win);
        return true;
    }
    if (node.listener.IsValid()) {
        ListenerCall(win->app, win, node.listener, &ev);
    }
    if (node.onClick.IsValid()) {
        node.onClick.Call();
    }
    if (node.clickAction) {
        WindowDispatchActionAtFocus(win, FocusHandle{node.clickActionFocusId},
                                    node.clickAction, node.clickActionArg);
    }
    AppInvalidate(win);
    return true;
}

bool WindowAccessibilitySetNumericValue(Window* win, uint32_t nodeId,
                                        float value, float* applied) {
    const AccessibilityNode* found = WindowAccessibilityNode(win, nodeId);
    if (!found || found->info.disabled || !found->slider) {
        return false;
    }
    AccessibilityNode node = *found;
    if (!isfinite(value)) return false;
    bool changed = SliderSetThumbValue(node.slider, false, value);
    if (applied) *applied = node.slider->value.End();
    if (changed) {
        SliderEmitStep(win, node.slider);
        AppInvalidate(win);
    }
    return true;
}

// SliderTrack::on_mouse_down and its on_drag_move: a press jumps the value to
// where it landed and takes the nearer end of a range; every move until the
// release keeps that end following the pointer.
static void SliderPress(Window* win, const HitRect* hit, Point at) {
    SliderState* s = hit->slider;
    // The rail reported its own box when it painted; a slider built without
    // one maps against the box that took the press instead.
    if (s->bounds.w <= 0 || s->bounds.h <= 0) {
        SliderSetBounds(s, hit->bounds);
    }
    bool rtl = LayoutIsRtl(win->app);
    s->dragStart = SliderIsStartAt(s, hit->sliderAxis, at, rtl);
    if (SliderUpdateByPosition(s, hit->sliderAxis, at, s->dragStart, rtl)) {
        SliderEmit(win, s, SliderEventKind::Change);
    }
    AppInvalidate(win);
}

// InputState::on_mouse_down(Right): the right button selects nothing. It
// focuses the field, moves the caret unless the press is inside the
// selection, and leaves the menu to the release.
static void InputRightPress(Window* win, const MouseDownEvent& in) {
    InputState* s = InputAtPosition(&win->paint, in.x, in.y);
    if (!s || s->disabled) {
        return;
    }
    // on_mouse_down focuses and pauses before the right-button branch, so a
    // secondary press shows the caret even when no menu will open.
    InputFocus(s, win->app, win);
    BlinkPause(win->app, win, &s->blink);
    if (!s->enableContextMenu) {
        return;
    }
    // The press publishes this field before a context menu resolves its
    // owner, including a field that was not focused in the last frame.
    int offset = InputIndexForPosition(s, &win->paint, in.x, in.y);
    s->hasPendingContextMenuHit =
        InputHitTest(s, win, {in.x, in.y}, &s->pendingContextMenuHit);
    if (!s->selectedRange.Contains(offset)) {
        InputMoveTo(s, win->app, win, offset);
    }
    s->hasPendingContextMenu = true;
    s->pendingContextMenuAt = {in.x, in.y};
    s->pendingContextMenuOffset = offset;
}

// InputState::on_mouse_down. A press focuses the field, puts the caret where
// it landed and opens a drag; shift extends the selection instead of dropping
// it, a second press takes the word and a third the line. A press anywhere
// else blurs whatever had focus, which is what GPUI's focus handle does.
static void InputPress(Window* win, const MouseDownEvent& in) {
    // A press a listener took -- a selection handle's, a token's -- places
    // no caret: on_mouse_down's `window.default_prevented()`.
    if (win->defaultPrevented) {
        return;
    }
    InputState* s = InputAtPosition(&win->paint, in.x, in.y);
    if (!s) {
        if (win->input) {
            InputBlur(win->input, win->app, win);
        }
        return;
    }
    if (s->disabled) {
        return;
    }
    // A press on a fold chevron toggles it and goes no further — Rust's icon
    // handler calls cx.stop_propagation() so the press never reaches the text
    // underneath and moves the caret.
    int foldLine = InputFoldIconAt(s, in.x, in.y);
    if (foldLine >= 0) {
        InputToggleFold(s, win->app, win, foldLine);
        return;
    }
    // The placeholder after a folded line's text. Only that element unfolds
    // it; the rest of the row still places the caret. Rust's handler calls
    // stop_propagation, so the press never reaches the text under it.
    if (in.button == MouseButton::Left) {
        int placeholder = InputFoldPlaceholderAt(s, in.x, in.y);
        if (placeholder >= 0) {
            FoldMapSetFolded(&s->folds, placeholder, false);
            AppInvalidate(win);
            return;
        }
    }
    // A tap asks for the virtual keyboard. Focus alone does not when it
    // moves from another input, or stays here, after the user hid it.
    // state.rs on_mouse_down. A fold chevron stopped the press above, the
    // way that icon's stop_propagation keeps it off the field.
    if (in.button == MouseButton::Left && BaseIsTouchPress(win->app) &&
        !s->readonly) {
        WindowRequestVirtualKeyboard(win);
    }
    // Treat every press like a cursor move: take focus now rather than
    // waiting for the frame handoff, show the caret and restart the idle
    // delay, whatever phase the blink was in. state.rs on_mouse_down.
    InputFocus(s, win->app, win);
    BlinkPause(win->app, win, &s->blink);
    // "Clear inline completion on any mouse interaction."
    InputClearInlineCompletion(s);
    // A tap on the touch selection asks for its menu back. Any other press
    // places the caret or starts a new drag, and the handles and the menu no
    // longer belong to what is selected.
    if (in.button == MouseButton::Left && in.clickCount == 1 &&
        InputReopenEditMenuAt(s, win->app, win, {in.x, in.y})) {
        return;
    }
    InputDismissTouchSelection(s, win->app, win);
    bool lineEndAffinity = false;
    int columnsPastLineEnd = 0;
    int offset = InputIndexForPosition(s, &win->paint, in.x, in.y,
                                       &lineEndAffinity, &columnsPastLineEnd);
    // `M::on_click(..)`, which is go-to-definition and returns true when it
    // took the press — so the same click does not also move the caret.
    // Alt is the multi-cursor modifier, so alt+secondary is not a jump.
    Modifiers definitionMods = WindowPointerModifiers(win, in.modifiers);
    if (InputClickDefinition(s, win->app, win, offset,
                             definitionMods.Secondary() && !definitionMods
                                                                .alt)) {
        return;
    }
    if (in.clickCount >= 3) {
        InputSelectLine(s, win->app, win, offset);
    } else if (in.clickCount == 2) {
        InputSelectWord(s, win->app, win, offset);
        // A double tap is touch's other way to select a word, and it gets the
        // handles and the menu like a long press does.
        if (BaseIsTouchPress(win->app)) {
            InputKeepTouchSelection(s, win->app, win);
        }
    } else if (InputIsMultiLine(s) && in.button == MouseButton::Left &&
               in.modifiers.alt) {
        // Multi-cursor placement, multi-line only. Alt+Shift starts a block;
        // Linux also accepts Ghostty's Ctrl+Alt. A plain alt-click adds a
        // caret, and is the block's anchor if the drag goes on from here.
        bool block = in.modifiers.shift;
        if (base::PlatBlockSelectUsesControl()) {
            block = block || in.modifiers.control;
        }
        if (block) {
            InputMoveToWithAffinity(s, win->app, win, offset, lineEndAffinity);
        } else {
            InputAddCursorAt(s, win->app, win, offset);
        }
        s->columnSelectStart = {offset, columnsPastLineEnd};
    } else if (in.modifiers.shift) {
        InputSelectToWithAffinity(s, win->app, win, offset, lineEndAffinity);
    } else {
        InputMoveToWithAffinity(s, win->app, win, offset, lineEndAffinity);
    }
    s->selecting = true;
}

// ─── scrollbar ────────────────────────────────────────────────────────────
//
// crates/base/src/scrollbar.rs installs a MouseDownEvent handler over the
// bar's bounds and a MouseMoveEvent one for the drag. The arithmetic is in
// src/base/scrollbar.cpp; this is the routing.

// Whether a box scrolls at all along one axis, which is what decides if it
// has a bar to aim at.
// 0 keeps the painted track as the viewport. scroll_viewport_size is the
// other case: the range is shorter than the bar.
static float ScrollViewportH(const ScrollRect& s) {
    return s.viewportH > 0 ? s.viewportH : s.bounds.h;
}
static float ScrollViewportW(const ScrollRect& s) {
    return s.viewportW > 0 ? s.viewportW : s.bounds.w;
}

static bool ScrollsY(const ScrollRect& s) {
    return s.contentH > ScrollViewportH(s) + 1.f;
}
static bool ScrollsX(const ScrollRect& s) {
    return s.contentW > ScrollViewportW(s) + 1.f;
}

static Bounds ScrollbarTrackFor(const ScrollRect& s, bool horizontal) {
    float other = horizontal && s.barY && ScrollsY(s) ? s.trackWidth : 0;
    return ScrollbarTrackBounds(
        s.bounds, horizontal ? Axis::Horizontal : Axis::Vertical, s.placement,
        s.trackWidth, s.horizontalBarInset, other, s.horizontalBarEndInset);
}

static float ScrollbarOuterDistance(const ScrollRect& s, bool horizontal,
                                    float x, float y) {
    if (horizontal) {
        return ScrollbarIsTop(s.placement) ? y - s.bounds.y
                                           : s.bounds.Bottom() - y;
    }
    return ScrollbarIsLeft(s.placement) ? x - s.bounds.x : s.bounds.Right() - x;
}

// An offset that stays inside the content, which is Rust's clamp on the
// scroll handle rather than anything the wheel does.
static float ClampScroll(float off, float content, float viewport) {
    float most = content - viewport;
    if (most < 0) {
        most = 0;
    }
    if (off > most) {
        off = most;
    }
    return off < 0 ? 0 : off;
}

// Where a delta of (dx, dy) leaves s, each axis clamped to its content and
// held where it is when that axis does not scroll.
static void ScrollOffsetBy(const ScrollRect& s, bool canX, bool canY, float dx,
                           float dy, float* offX, float* offY) {
    *offY = canY ? ClampScroll(s.scrollY - dy, s.contentH, ScrollViewportH(s))
                 : s.scrollY;
    *offX = canX ? ClampScroll(s.scrollX - dx, s.contentW, ScrollViewportW(s))
                 : s.scrollX;
}

// The scrolled box whose scrollbar band the pointer is in, or null, and which
// of its two bars. Innermost first, the way the hit test reads its rects.
static ScrollRect* ScrollbarAt(PaintCtx* ctx, float x, float y,
                               bool* horizontal) {
    for (int i = len(ctx->scrolls) - 1; i >= 0; i--) {
        const ScrollRect& s = ctx->scrolls[i];
        if (!s.onScroll.IsValid() && !s.input) {
            continue;
        }
        // A bar that has faded out keeps its band and its layout and takes no
        // press: scrollbar.rs disables the hitbox while it is hidden.
        if (!s.barVisible) {
            continue;
        }
        if (s.barY && ScrollsY(s) &&
            ScrollbarTrackFor(s, false).Contains({x, y})) {
            *horizontal = false;
            return &ctx->scrolls[i];
        }
        if (s.barX && ScrollsX(s) &&
            ScrollbarTrackFor(s, true).Contains({x, y})) {
            *horizontal = true;
            return &ctx->scrolls[i];
        }
    }
    return nullptr;
}

// A hit painted above the bar that occludes. Content under the bar is a
// hit from before barHit, and the bar still takes that press.
static bool ScrollbarCovered(const PaintCtx& paint, const ScrollRect& s,
                             float x, float y) {
    if (s.barHit < 0) {
        return false;
    }
    for (int i = HitLeafAt(paint, x, y); i >= 0; i = paint.hits[i].parent) {
        if (i >= s.barHit && paint.hits[i].stopMouseDown) {
            return true;
        }
    }
    return false;
}

static void NoteScrollbarOcclusion(Window* win) {
    VecClear(win->scrollbarOccluded);
    for (int i = 0; i < len(win->paint.scrolls); i++) {
        const ScrollRect& s = win->paint.scrolls[i];
        if (s.id == 0) {
            continue;
        }
        Point mouse = {win->mouseX, win->mouseY};
        bool onY = s.barY && ScrollsY(s) &&
                   ScrollbarTrackFor(s, false).Contains(mouse);
        bool onX =
            s.barX && ScrollsX(s) && ScrollbarTrackFor(s, true).Contains(mouse);
        if ((onY || onX) &&
            ScrollbarCovered(win->paint, s, win->mouseX, win->mouseY)) {
            VecAppend(win->scrollbarOccluded, s.id);
        }
    }
}

static void ScrollbarStore(Window* win, ScrollRect* s, float offsetX,
                           float offsetY) {
    offsetX = ClampScroll(offsetX, s->contentW, ScrollViewportW(*s));
    offsetY = ClampScroll(offsetY, s->contentH, ScrollViewportH(*s));
    s->scrollX = offsetX;
    s->scrollY = offsetY;
    // A text field owns its own offset — Rust's editor scrollbar reaches the
    // state's scroll handle the same way, rather than telling a view about it.
    if (s->input) {
        s->input->scrollX = offsetX;
        s->input->scrollY = offsetY;
    }
    win->scrollDragNotifyListener = s->onScroll;
    win->scrollDragNotifyEvent = {s->id, offsetY, offsetX};
    win->scrollDragNotifyPending = true;
}

static void ScrollbarFlush(Window* win, double now) {
    if (!win->scrollDragNotifyPending) return;
    Listener l = win->scrollDragNotifyListener;
    ScrollEvent ev = win->scrollDragNotifyEvent;
    win->scrollDragNotifyPending = false;
    win->scrollDragNotifyDue = 0;
    win->scrollDragLastNotify = now;
    if (l.IsValid()) ListenerCall(win->app, win, l, &ev);
    AppInvalidate(win);
}

static void ScrollbarEmit(Window* win, ScrollRect* s, float offsetX,
                          float offsetY) {
    ScrollbarStore(win, s, offsetX, offsetY);
    ScrollbarFlush(win, TimeNow());
}

static void ScrollbarQueueDrag(Window* win, ScrollRect* s, float offsetX,
                               float offsetY, bool immediate) {
    ScrollbarStore(win, s, offsetX, offsetY);
    double now = TimeNow();
    const double interval = 1.0 / 120.0;
    if (immediate || now - win->scrollDragLastNotify >= interval) {
        ScrollbarFlush(win, now);
        return;
    }
    win->scrollDragNotifyDue = win->scrollDragLastNotify + interval;
    PlatSetTimer(win, WindowTimerMs(win));
}

// Unhandled PageUp / PageDown: the innermost vertical scroller that still
// has overflow. A focused editor is skipped — its `input` pointer is set,
// and InputPerform already moved the caret. Prefer the box under the
// pointer, then the one that intersects the focused element, so a click in
// a text viewer pages that document even when focus is elsewhere.
static bool PageScrollBy(Window* win, int dir) {
    if (!win || dir == 0) {
        return false;
    }
    const HitRect* focused = HitRectById(win, win->focusId);
    Point pointer = {win->mouseX, win->mouseY};
    ScrollRect* underPointer = nullptr;
    ScrollRect* underFocus = nullptr;
    for (int i = len(win->paint.scrolls) - 1; i >= 0; i--) {
        ScrollRect& s = win->paint.scrolls[i];
        if (s.input || !s.onScroll.IsValid() || !ScrollsY(s)) {
            continue;
        }
        if (!underPointer && s.bounds.Contains(pointer)) {
            underPointer = &s;
        }
        if (!underFocus && focused) {
            const Bounds& a = focused->bounds;
            const Bounds& b = s.bounds;
            bool overlap = a.x < b.Right() && b.x < a.Right() &&
                           a.y < b.Bottom() && b.y < a.Bottom();
            if (overlap) {
                underFocus = &s;
            }
        }
        if (underPointer && underFocus) {
            break;
        }
    }
    ScrollRect* found = underPointer ? underPointer : underFocus;
    if (!found) {
        return false;
    }
    float next = found->scrollY + (float)dir * found->bounds.h;
    WindowScrollNoteUser(win, found->id);
    ScrollbarEmit(win, found, found->scrollX, next);
    return true;
}

// One scroll rect's track along one axis: where it starts, how long it is,
// the viewport and content it scrolls, and the current offset. Press and drag
// both lay the thumb out from it.
struct ScrollbarTrackAxis {
    float origin = 0;
    float track = 0;
    float viewport = 0;
    float content = 0;
    float current = 0;

    ScrollbarThumbGeometry Geometry(float inset, float minLength) const {
        return ScrollbarGeometry(origin, track, viewport, content, 0, inset,
                                 minLength);
    }
};

static ScrollbarTrackAxis ScrollbarTrackAxisOf(const ScrollRect* s,
                                               bool horizontal) {
    ScrollbarTrackAxis a;
    Bounds track = ScrollbarTrackFor(*s, horizontal);
    a.track = horizontal ? track.w : track.h;
    a.viewport = horizontal ? ScrollViewportW(*s) : ScrollViewportH(*s);
    a.content = horizontal ? s->contentW : s->contentH;
    a.origin = horizontal ? track.x : track.y;
    if (horizontal) {
        float insets = s->horizontalBarInset + s->horizontalBarEndInset;
        a.viewport -= insets;
        a.content -= insets;
    }
    a.current = horizontal ? s->scrollX : s->scrollY;
    return a;
}

enum class ScrollbarPressKind : uint8_t {
    Mouse,
    ShiftMouse,
    Touch,
};

// Unlike Rust's always-jump track press, Windows pages unless Shift is held.
static bool ScrollbarPress(Window* win, ScrollRect* s, float x, float y,
                           bool horizontal, ScrollbarPressKind kind) {
    ScrollbarTrackAxis axis = ScrollbarTrackAxisOf(s, horizontal);
    float at = horizontal ? x : y;
    float current = axis.current;
    ScrollbarThumbGeometry geometry =
        axis.Geometry(s->thumbInset, s->thumbMinLength);
    float thumbStart = geometry.Start(current);
    float thumbLength = geometry.length;
    float distance = ScrollbarOuterDistance(*s, horizontal, x, y);
    bool crossInside = distance >= s->thumbInset;
    bool onThumb =
        crossInside && at >= thumbStart && at <= thumbStart + thumbLength;
    if (!onThumb) {
        // The painted hover thumb is wider than the resting one. A press on
        // the extra pixels is still a grab, not a jump down the track.
        ScrollbarThumbGeometry hover =
            axis.Geometry(s->thumbHoverInset, s->thumbHoverMinLength);
        float hoverStart = hover.Start(current);
        float hoverLength = hover.length;
        bool hoverCross = distance >= s->thumbHoverInset;
        if (hoverCross && at >= hoverStart && at <= hoverStart + hoverLength) {
            onThumb = true;
            thumbStart = hoverStart;
            thumbLength = hoverLength;
        }
    }
    if (onThumb) {
        // The pointer has already selected thumb_hover in prepaint. Resolve
        // that state's potentially different inset and minimum before
        // retaining the grab point.
        geometry = axis.Geometry(s->thumbHoverInset, s->thumbHoverMinLength);
        thumbStart = geometry.Start(current);
        thumbLength = geometry.length;
        crossInside = distance >= s->thumbHoverInset;
        onThumb =
            crossInside && at >= thumbStart && at <= thumbStart + thumbLength;
    }
    if (onThumb) {
        win->scrollDragId = s->id;
        win->scrollDragHorizontal = horizontal;
        win->scrollDragGrab = at - thumbStart;
        win->scrollDragInput = s->input;
        // A notify the previous drag still owed its listener goes out
        // before this bar's state replaces it, or that bar's last offset
        // never reaches its view.
        ScrollbarFlush(win, TimeNow());
        win->scrollDragLastNotify = TimeNow();
        // Active styling can change the inset or minimum length. Re-invert
        // that geometry now so the painted grab point remains under the
        // pointer on the first active frame.
        ScrollbarThumbGeometry active =
            axis.Geometry(s->thumbActiveInset, s->thumbActiveMinLength);
        float off = active.DragOffset(at, win->scrollDragGrab, current);
        ScrollbarQueueDrag(win, s, horizontal ? off : s->scrollX,
                           horizontal ? s->scrollY : off, true);
        return true;
    }
    if (kind == ScrollbarPressKind::Touch) return false;

    // A track press moves once; only pressing the thumb starts a drag.
    WindowScrollNoteUser(win, s->id);
    float off;
    if (kind == ScrollbarPressKind::ShiftMouse) {
        off = geometry.DragOffset(at, geometry.length * .5f, current);
    } else {
        float direction = at < thumbStart ? -1.f : 1.f;
        float page = horizontal ? s->bounds.w : s->bounds.h;
        off = current + direction * page;
    }
    ScrollbarEmit(win, s, horizontal ? off : s->scrollX,
                  horizontal ? s->scrollY : off);
    return false;
}

// The scroll rect of an id, from the frame on screen. Zero is "not a
// handle": several boxes can have it, and a lookup would grab the wrong one.
static ScrollRect* ScrollRectById(Window* win, int id) {
    if (id == 0) {
        return nullptr;
    }
    for (int i = len(win->paint.scrolls) - 1; i >= 0; i--) {
        if (win->paint.scrolls[i].id == id) {
            return &win->paint.scrolls[i];
        }
    }
    return nullptr;
}

const ScrollRect* WindowLastScrollRect(const Window* win, int id) {
    if (!win || id == 0) {
        return nullptr;
    }
    for (int i = len(win->prevScrolls) - 1; i >= 0; i--) {
        if (win->prevScrolls[i].id == id) {
            return &win->prevScrolls[i];
        }
    }
    return nullptr;
}

static ScrollRect* ScrollRectForDrag(Window* win) {
    ScrollRect* s = ScrollRectById(win, win->scrollDragId);
    if (s) {
        return s;
    }
    if (!win->scrollDragInput) {
        return nullptr;
    }
    for (int i = len(win->paint.scrolls) - 1; i >= 0; i--) {
        if (win->paint.scrolls[i].input == win->scrollDragInput) {
            return &win->paint.scrolls[i];
        }
    }
    return nullptr;
}

// An axis that stops overflowing loses its track, and with it the thumb a
// drag holds. A thumb that comes back later is not the one that was grabbed.
static void ScrollbarEndLostDrag(Window* win) {
    if (!win->scrollDragId && !win->scrollDragInput) {
        return;
    }
    const ScrollRect* s = ScrollRectForDrag(win);
    if (!s || (win->scrollDragHorizontal ? ScrollsX(*s) : ScrollsY(*s))) {
        return;
    }
    win->scrollDragId = 0;
    win->scrollDragGrab = 0;
    win->scrollDragInput = nullptr;
}

static bool ScrollbarDrag(Window* win, float x, float y,
                          bool immediate = false) {
    ScrollRect* s = ScrollRectForDrag(win);
    if (!s || (!s->onScroll.IsValid() && !s->input)) {
        return false;
    }
    bool horizontal = win->scrollDragHorizontal;
    ScrollbarTrackAxis axis = ScrollbarTrackAxisOf(s, horizontal);
    float at = horizontal ? x : y;
    float current = axis.current;
    ScrollbarThumbGeometry geometry =
        axis.Geometry(s->thumbActiveInset, s->thumbActiveMinLength);
    float off = geometry.DragOffset(at, win->scrollDragGrab, current);
    if (off == current && !immediate) return false;
    ScrollbarQueueDrag(win, s, horizontal ? off : s->scrollX,
                       horizontal ? s->scrollY : off, immediate);
    return true;
}

static void SliderDrag(Window* win, const HitRect* hit, Point at) {
    SliderState* s = hit->slider;
    if (SliderUpdateByPosition(s, hit->sliderAxis, at, s->dragStart,
                               LayoutIsRtl(win->app))) {
        SliderEmit(win, s, SliderEventKind::Change);
        AppInvalidate(win);
    }
}

// Slider's on_mouse_up + on_mouse_up_out, which Rust puts on the root so a
// release counts wherever it lands. Every slider the frame painted is asked;
// handle_release clears the flag, so one that was not being dragged says
// nothing and a state bound twice only answers once.
static void SliderRelease(Window* win) {
    for (int i = 0; i < len(win->paint.hits); i++) {
        SliderState* s = win->paint.hits[i].slider;
        if (s && SliderHandleRelease(s)) {
            SliderEmit(win, s, SliderEventKind::Release);
            AppInvalidate(win);
        }
    }
}

// The focused slider's keys step the end thumb using the same grid and
// change/release events as assistive technology.
static bool SliderKeyStep(Window* win, int key) {
    if (!win->focusId) {
        return false;
    }
    for (int i = 0; i < len(win->paint.hits); i++) {
        const HitRect& hr = win->paint.hits[i];
        if (hr.focusId != win->focusId || !hr.slider) {
            continue;
        }
        SliderState* s = hr.slider;
        bool moved = false;
        if (!SliderKeyMove(s, key, false, hr.sliderAxis, LayoutIsRtl(win->app),
                           &moved)) {
            return false;
        }
        if (moved) {
            SliderEmitStep(win, s);
        }
        // The keystroke was the slider's whether or not it could move: an
        // arrow on a slider at its limit is not also a walk of the focus.
        AppInvalidate(win);
        return true;
    }
    return false;
}

static bool SemanticKeyStep(Window* win, int key, bool ctrl, bool alt) {
    if (ctrl || alt || !win->focusId || (key != KeyUp && key != KeyDown)) {
        return false;
    }
    for (int i = 0; i < len(win->focusEls); i++) {
        const FocusRect& fr = win->focusEls[i];
        if (fr.id != win->focusId) {
            continue;
        }
        Listener fn = key == KeyUp ? fr.accessibilityIncrement
                                   : fr.accessibilityDecrement;
        Func0 direct = key == KeyUp ? fr.accessibilityIncrementDirect
                                    : fr.accessibilityDecrementDirect;
        if (!fn.IsValid() && !direct.IsValid()) {
            return false;
        }
        ClickEvent ev = {};
        ev.x = fr.bounds.CenterX();
        ev.y = fr.bounds.CenterY();
        ev.el = fr.bounds;
        ev.keyboard = true;
        ev.keyboardKey = key;
        if (fn.IsValid()) {
            ListenerCall(win->app, win, fn, &ev);
        } else {
            direct.Call();
        }
        AppInvalidate(win);
        return true;
    }
    return false;
}

// How far the pointer travels before a press counts as a drag rather than a
// click. GPUI starts the drag from the first move that leaves the press
// behind; a few DIPs of slack is what a mouse gives a firm click.
static const float kDragThreshold = 4.f;

static void WindowApplyCursor(Window* win, CursorKind kind, CursorImage* img) {
    if (kind == win->cursor && img == win->cursorImage) {
        return;
    }
    win->cursor = kind;
    win->cursorImage = img;
    PlatSetCursor(win, kind);
}

// The hand over a symbol a secondary-hover found a definition for, which
// is the hitbox `hover_definition_hitbox` inserts. The bounds are last
// frame's, measured where the symbol was painted.
static bool HoverDefAt(Window* win, float x, float y) {
    for (int i = 0; i < len(win->paint.inputs); i++) {
        InputState* f = win->paint.inputs[i];
        if (len(f->hoverDef.locations) > 0 && f->hoverDef.bounds
                                                  .Contains({x, y})) {
            return true;
        }
    }
    return false;
}

// The shape the pointer at (x, y) asks for, from the last frame's hit rects.
// Called on every move and after every frame: Rust resets the cursor style
// each frame, so a shape changed under a resting pointer shows at once.
static void UpdateCursor(Window* win, float x, float y) {
    if (HoverDefAt(win, x, y)) {
        WindowApplyCursor(win, CursorKind::Pointer, nullptr);
        return;
    }
    // An I-beam over anything selectable, the way every text view does it.
    // TextHitOffsetAt only answers for text that asked to be Selectable().
    // Anything else, the element under the pointer says what shape it wants —
    // and a drag keeps the shape it started with, so a column edge stays a
    // resize cursor while the pointer runs off it.
    CursorKind want = CursorKind::Arrow;
    CursorImage* wantImage = nullptr;
    const HitRect* under = HitRectById(win, win->pressedId);
    if (!under || !win->mouseDown) {
        under = HitTestRect(&win->paint, x, y);
    }
    // An element that named a shape of its own wins over the I-beam: a link
    // inside a selectable TextView asks for the hand, and in GPUI the
    // cursor_pointer the link pushes is the innermost one and so the one that
    // takes. A control that suppresses selection (a button, a menu row) keeps
    // the arrow rather than inheriting the I-beam of text behind it. Anything
    // that named nothing leaves the selectable text on this stacking layer
    // to say — not the page under a popup.
    const HitRect* cursorHit = under;
    if (under && under->cursor == CursorKind::Arrow && !under->cursorImage &&
        !under->textHoverCursor && !under->suppressTextSelection) {
        for (int i = under->parent; i >= 0; i = win->paint.hits[i].parent) {
            const HitRect& parent = win->paint.hits[i];
            if (parent.textHoverCursor) {
                cursorHit = &parent;
                break;
            }
        }
    }
    bool selecting = win->mouseDown && win->sel &&
                     win->sel->gesture.selecting &&
                     win->sel->gesture.didHitText;
    if (selecting) {
        want = CursorKind::IBeam;
    } else if (cursorHit &&
               (cursorHit->cursor != CursorKind::Arrow ||
                cursorHit->cursorImage || cursorHit->textHoverCursor ||
                cursorHit->suppressTextSelection)) {
        want = cursorHit->cursor;
        wantImage = cursorHit->cursorImage;
    } else if (TextPointerOverText(&win->paint, x, y,
                                   under ? under->paintLayer : 0)) {
        // Over the text. A flow fragment includes inline code's padding and
        // the full line; the blank past a short line keeps the arrow until a
        // drag that is selecting text.
        want = CursorKind::IBeam;
    }
    WindowApplyCursor(win, want, wantImage);
}

template <typename Event>
static void DispatchMouseObservers(Window* win, const Event& input,
                                   Listener PaintCtx::MouseObserver::* member) {
    // Capture before the target handles the event. An observer cannot take
    // it away from another element, even if its handler stops propagation.
    bool stop = win->stopPropagation;
    bool prevented = win->defaultPrevented;
    for (const PaintCtx::MouseObserver& observer : win->paint.mouseObservers) {
        Listener listener = observer.*member;
        if (!listener.IsValid()) continue;
        Event event = input;
        event.el = observer.bounds;
        ListenerCall(win->app, win, listener, &event);
        win->stopPropagation = stop;
        win->defaultPrevented = prevented;
    }
}

static void DispatchMouseMove(Window* win, const MouseMoveEvent& in) {
    float x = in.x;
    float y = in.y;
    if (win->active && in.modifiers.alt && win->mouseDown) {
        win->altUsed = true;
    }
    win->mouseX = x;
    win->mouseY = y;
    win->pointerInWindow = true;
    if (win->mouseDown && win->pressedButton == MouseButton::Left &&
        !in.Dragging()) {
        WindowCancelPointerGesture(win);
    }
    // The press ends on the first move outside the trigger. A removed
    // trigger never reports a hover-leave, so this is the window's, and a
    // move that is still inside — hover also drops while the button is
    // held — leaves the dismissal in place.
    if (win->tooltipPressedTrigger.w >= 0 && !win->tooltipPressedTrigger
                                                  .Contains({x, y})) {
        win->tooltipPressedTrigger.w = -1;
    }
    // Back to mouse modality. The hover id is 0 since the key press, so the
    // hit test below finds the element as newly entered, tooltip and all.
    if (win->lastInputKeyboard) {
        win->lastInputKeyboard = false;
        AppInvalidate(win);
    }
    win->mouseModifiers = in.modifiers;
    // A move reports the modifiers that are held. If Alt went up without a
    // modifiers-changed event, this is that release.
    WindowModifiersChanged(win, in.modifiers);
    DispatchMouseObservers(win, in, &PaintCtx::MouseObserver::move);
    if (HoverDefAt(win, x, y)) {
        WindowApplyCursor(win, CursorKind::Pointer, nullptr);
        AppInvalidate(win);
        return;
    }
    UpdateCursor(win, x, y);
    int id = HitTest(&win->paint, x, y);
    if (id != win->hoverId) {
        // div().on_hover(..): the element the pointer left hears false and the
        // one it entered hears true. Both are read off the frame that is still
        // on screen, before hoverId moves, so the leaving element is still
        // findable.
        const HitRect* now = HitRectById(win, id);
        Str tip = now ? now->tooltip : Str{};
        Str tipShortcut = now ? now->tooltipShortcut : Str{};
        Bounds tipAt = now ? now->bounds : Bounds{};
        int tipPlacement = now ? now->tooltipPlacement : -1;
        int tipDelay = now ? now->tooltipShowDelayMs : -1;
        uint32_t tipPath = now ? now->pathId : 0;
        bool tipRoot = now && now->rootTooltip;
        WindowHoverChanged(win, win->hoverId, id);
        win->hoverId = id;
        // El::Tip is a tooltip trigger. Rust's triggers each listen for
        // hover, and a later sibling can enter before the earlier one
        // leaves; that leave is ignored unless it is still the current
        // trigger. Here the pointer is over one element, so a move between
        // triggers is only a show and the one that was left cannot cancel
        // it. Press-dismissal stays the bounds check above.
        if (tip.s) {
            // A press keeps the tooltip dismissed until the pointer leaves
            // the trigger. This also drops the hover-enter that a click
            // removing the trigger dispatches to the stale frame.
            bool held = win->tooltipPressedTrigger.w >= 0 &&
                        win->tooltipPressedTrigger.x == tipAt.x &&
                        win->tooltipPressedTrigger.y == tipAt.y &&
                        win->tooltipPressedTrigger.w == tipAt.w &&
                        win->tooltipPressedTrigger.h == tipAt.h;
            if (!held) {
                win->tooltipOwner = true;
                win->tooltipOwnerPath = tipPath;
                TooltipRequestShow(win, tip, tipAt, tipPlacement, tipRoot,
                                   tipDelay, tipShortcut, tipPath);
            }
        } else {
            win->tooltipOwner = false;
            TooltipRequestHide(win);
        }
        AppInvalidate(win);
    } else if (HoveredTextLink(win) != win->paint.hoveredTextLink) {
        // A text link can have a hover color without a general hover id.
        AppInvalidate(win);
    }
    TooltipUpdateLinkAtPointer(win);
    TextViewReportLinkHover(win);
    // The drag half of the window's selection, before the view's own handler
    // so a page that watches moves sees the selection already extended. A
    // drag and drop in flight owns the pointer: text_selection.rs
    // update_in_window does nothing while `cx.has_active_drag()`.
    if (!win->activeDrag.IsValid()) {
        WindowSelectionDrag(win, x, y);
    }
    if (win->onMouseMove.IsValid()) {
        ListenerCall(win->app, win, win->onMouseMove, &in);
    }
    const HitRect* movingOver = HitTestRect(&win->paint, x, y);
    if (movingOver && movingOver->onMouseMove.IsValid()) {
        MouseMoveEvent local = in;
        local.el = movingOver->bounds;
        ListenerCall(win->app, win, movingOver->onMouseMove, &local);
    }
    // Whether this press has become a drag: GPUI starts one from the move
    // that leaves the press behind, not from the press itself.
    if (win->mouseDown && !win->pressedMoved) {
        float dx = x - win->pressedX;
        float dy = y - win->pressedY;
        if (dx * dx + dy * dy > kDragThreshold * kDragThreshold) {
            win->pressedMoved = true;
        }
    }

    // on_drag_move: the element that took the press hears every move until
    // the release, wherever the pointer has got to by then. The press picked
    // up whatever payload the element named with on_drag, and every move
    // carries it back the way DragMoveEvent<T> does.
    // drag_over: which drop target the pointer is over, so an element that
    // takes this kind of drag can show itself while one is in flight.
    if (win->activeDrag.IsValid()) {
        const HitRect* over =
            HitTestDrop(&win->paint, x, y, win->activeDrag.kind);
        win->dragOverId = over ? over->id : 0;
    }
    const HitRect* pressed = HitRectById(win, win->pressedId);
    if (pressed && pressed->onDragMove.IsValid()) {
        DragMoveEvent ev = {pressed->drag, in, pressed->bounds};
        ListenerCall(win->app, win, pressed->onDragMove, &ev);
    }
    // A carousel viewport listens for the drag even when the press landed on
    // a child button. Walk ancestors so that capture-phase begin_drag on the
    // viewport still sees the moves.
    if (win->mouseDown && pressed && len(win->paint.hits) > 0) {
        int ix = (int)(pressed - &win->paint.hits[0]);
        if (ix >= 0 && ix < len(win->paint.hits)) {
            for (int i = win->paint.hits[ix].parent; i >= 0;
                 i = win->paint.hits[i].parent) {
                const HitRect& hr = win->paint.hits[i];
                if (hr.onDragMove.IsValid()) {
                    DragMoveEvent ev = {hr.drag, in, hr.bounds};
                    ListenerCall(win->app, win, hr.onDragMove, &ev);
                }
            }
        }
    }
    if (pressed && pressed->slider) {
        SliderDrag(win, pressed, {x, y});
    }
    // The bar keeps every move until the release, wherever the pointer has
    // got to — the same rule the slider and on_drag_move go by. A zero
    // scrollId still drags when the press named the InputState.
    bool scrollbarMoved = false;
    if (win->mouseDown && (win->scrollDragId || win->scrollDragInput)) {
        scrollbarMoved = ScrollbarDrag(win, x, y);
    }
    // InputState::on_drag_move: the field that took the press keeps every move
    // until the release, wherever the pointer has got to. The button being
    // held is `win->mouseDown` rather than the move event's own flag, the same
    // signal the slider drag and on_drag_move above go by.
    if (win->input && win->input->selecting && win->mouseDown) {
        InputState* s = win->input;
        s->autoScroll.lastDrag = Point{x, y};
        s->autoScroll.hasLastDrag = true;
        bool affinity = false;
        int columnsPastLineEnd = 0;
        int offset = InputIndexForPosition(s, &win->paint, x, y, &affinity,
                                           &columnsPastLineEnd);
        // An alt(+shift) press drags out a block instead of a range.
        if (s->columnSelectStart.IsValid()) {
            InputBuildColumnarSelection(s, win->app, win, s->columnSelectStart,
                                        {offset, columnsPastLineEnd});
        } else {
            InputSelectToWithAffinity(s, win->app, win, offset, affinity);
        }
        // A drag that has reached the edge of a field with somewhere to go
        // keeps scrolling it until the pointer comes back in. A single-line
        // field has nowhere to go, which is why Rust asks the same question.
        float delta = 0;
        if (!InputIsSingleLine(s) &&
            AutoScrollComputeDelta(y, s->inputBounds, &delta)) {
            s->autoScroll.Set(delta);
            AppInvalidate(win);
        } else {
            s->autoScroll.SetNone();
        }
    }
    if (win->mouseDown && !scrollbarMoved) {
        AppInvalidate(win);
    }
}

// How far the pointer may wander between two presses and still be one run.
// Windows asks the OS with SM_CXDOUBLECLK, which is 4 px on every default
// install; the other two have no setting to ask for.
static const float kClickSlop = 4;
// The title bar is 34 tall; a double click on empty chrome maximizes.
static const float kCaptionH = 34;

int WindowClickCount(Window* win, float x, float y, MouseButton button) {
    if (!win) {
        return 1;
    }
    double now = TimeNow();
    float dx = x - win->lastDownX;
    float dy = y - win->lastDownY;
    bool sameRun = win->clickRun > 0 && button == win->lastDownButton &&
                   now - win->lastDownAt <= PlatDoubleClickMs() / 1000.0 &&
                   dx * dx + dy * dy <= kClickSlop * kClickSlop;
    win->clickRun = sameRun ? win->clickRun + 1 : 1;
    win->lastDownAt = now;
    win->lastDownX = x;
    win->lastDownY = y;
    win->lastDownButton = button;
    return win->clickRun;
}

int WindowCurrentClickCount(Window* win) {
    return win && win->clickRun > 0 ? win->clickRun : 1;
}

// A press that something else took: whatever was pending stops being so, and
// the release that follows makes no click.
static void ClearPendingClick(Window* win) {
    win->pressPending = false;
    win->pressedId = 0;
    win->pressedMoved = false;
}

// ─── the dispatch chain ──────────────────────────────────────────────────

// cx.stop_propagation().
void WindowStopPropagation(Ctx* cx) {
    if (cx && cx->win) {
        cx->win->stopPropagation = true;
    }
}

void WindowPreventDefault(Ctx* cx) {
    if (cx && cx->win) {
        cx->win->defaultPrevented = true;
    }
}

bool WindowDefaultPrevented(const Window* win) {
    return win && (win->defaultPrevented || win->pressTookFocus);
}

// The chain of hit rects the pointer is inside, leaf first. Not every box
// that contains the point: two absolutely placed siblings can overlap without
// either being inside the other, so the chain is the one the paint recorded.

// The slider whose track (or a thumb on it) is under `at`: the first element
// on the hit chain bound to one. A disabled slider binds none. Rust claims
// through a layer over the track's hitbox, so an element covering the track
// keeps its own drags; one that is not the track's descendant is not on the
// chain either.
static const HitRect* SliderHitAt(Window* win, Point at) {
    Vec<int> chain;
    HitChain(win, at.x, at.y, &chain);
    const HitRect* found = nullptr;
    for (int i = 0; i < len(chain); i++) {
        if (win->paint.hits[chain[i]].slider) {
            found = &win->paint.hits[chain[i]];
            break;
        }
    }
    VecReset(chain);
    return found;
}

static bool SliderPainted(Window* win, const SliderState* s) {
    for (int i = 0; i < len(win->paint.hits); i++) {
        if (win->paint.hits[i].slider == s) {
            return true;
        }
    }
    return false;
}

// SliderTrack's TouchDragEvent listener. GPUI delivers a finger drag as a
// TouchDrag (when a handler claims it on Started) or as scrolling; on_drag
// is mouse-only. A drag that starts on the track is claimed and fed through
// the same update/release path as the mouse, so Change and Release fire as
// they do for it; a range moves the thumb nearer where the touch started.
// Answers whether the event was the slider's.
static bool SliderTouchDrag(Window* win, const TouchDragEvent& touch,
                            bool claimable) {
    if (touch.phase == TouchPhase::Started) {
        // A drag whose end never arrived ends when another begins.
        if (win->touchSlider) {
            SliderState* was = win->touchSlider;
            win->touchSlider = nullptr;
            if (SliderPainted(win, was) && SliderHandleRelease(was)) {
                SliderEmit(win, was, SliderEventKind::Release);
            }
        }
        const HitRect* hit =
            claimable ? SliderHitAt(win, touch.startPosition) : nullptr;
        if (!hit) {
            return false;
        }
        SliderState* s = hit->slider;
        if (s->bounds.w <= 0 || s->bounds.h <= 0) {
            SliderSetBounds(s, hit->bounds);
        }
        win->touchSlider = s;
        win->touchSliderAxis = hit->sliderAxis;
        win->touchSliderStart = SliderIsStartAt(
            s, hit->sliderAxis, touch.startPosition, LayoutIsRtl(win->app));
        s->dragStart = win->touchSliderStart;
    }
    SliderState* s = win->touchSlider;
    if (!s) {
        return false;
    }
    if (!SliderPainted(win, s)) {
        win->touchSlider = nullptr;
        return false;
    }
    if (touch.phase == TouchPhase::Started ||
        touch.phase == TouchPhase::Moved) {
        if (SliderUpdateByPosition(s, win->touchSliderAxis, touch.position,
                                   win->touchSliderStart,
                                   LayoutIsRtl(win->app))) {
            SliderEmit(win, s, SliderEventKind::Change);
        }
    } else {
        win->touchSlider = nullptr;
        if (SliderHandleRelease(s)) {
            SliderEmit(win, s, SliderEventKind::Release);
        }
    }
    AppInvalidate(win);
    return true;
}

static void HitChain(Window* win, float x, float y, Vec<int>* out, bool wheel) {
    VecClear(*out);
    int leaf = HitLeafAt(win->paint, x, y, wheel);
    for (int i = leaf; i >= 0; i = win->paint.hits[i].parent) {
        VecAppend(*out, i);
    }
}

bool WindowKeepsTextSelectionAt(Window* win, Point at) {
    if (!win) return false;
    if (WindowSelectionTouchUiContains(win, at)) return true;
    for (int i = HitLeafAt(win->paint, at.x, at.y); i >= 0;
         i = win->paint.hits[i].parent) {
        const HitRect& hit = win->paint.hits[i];
        if (hit.keepTextSelection && hit.bounds.Contains(at)) return true;
    }
    return false;
}

// Window::dispatch_event: the chain outside-in for the Capture phase, then
// inside-out for the Bubble phase, stopping wherever a handler said to.
// `pick` answers the handler an element registered, or an invalid Listener.
template <typename Ev, typename Pick>
static void DispatchChain(Window* win, const Vec<int>& chain, Ev* ev, Pick pick,
                          bool stopMouseDown = false) {
    win->stopPropagation = false;
    for (int k = len(chain) - 1; k >= 0 && !win->stopPropagation; k--) {
        const HitRect& hr = win->paint.hits[chain[k]];
        Listener l = pick(hr, DispatchPhase::Capture);
        if (l.IsValid()) {
            ev->phase = DispatchPhase::Capture;
            ev->el = hr.bounds;
            ListenerCall(win->app, win, l, ev);
        }
    }
    for (int k = 0; k < len(chain) && !win->stopPropagation; k++) {
        const HitRect& hr = win->paint.hits[chain[k]];
        Listener l = pick(hr, DispatchPhase::Bubble);
        if (l.IsValid()) {
            ev->phase = DispatchPhase::Bubble;
            ev->el = hr.bounds;
            ListenerCall(win->app, win, l, ev);
        }
        if (stopMouseDown && ev->IsFocusing()) {
            if (hr.focusOnMouseDownBubble && hr.focusId &&
                !win->stopPropagation && !WindowDefaultPrevented(win)) {
                WindowSetFocusId(win, hr.focusId);
                win->pressTookFocus = true;
            }
            if (hr.stopMouseDown) win->stopPropagation = true;
        }
    }
    win->stopPropagation = false;
}

// Every element whose box does not contain this press hears it. This walks
// the frame rather than the hit chain: GPUI registers on_mouse_down_out
// against an element's hitbox and it observes empty window space and sibling
// overlays too. It runs after the ordinary mouse-down chain, matching
// on_mouse_up_out and ensuring an open popover's trigger closes it before the
// content (which is necessarily elsewhere) observes the same press.
static void DispatchMouseDownOut(Window* win, const MouseDownEvent& in) {
    for (int i = 0; i < len(win->paint.hits); i++) {
        const HitRect& hr = win->paint.hits[i];
        if (hr.onMouseDownOut.IsValid() && !hr.bounds.Contains({in.x, in.y})) {
            ListenerCall(win->app, win, hr.onMouseDownOut, &in);
        }
    }
}

// on_mouse_down over the hit chain at (x, y), capture then bubble, with an
// element that stops a focusing press ending the walk there.
static void DispatchMouseDownChain(Window* win, float x, float y,
                                   const MouseDownEvent& in) {
    Vec<int> chain;
    HitChain(win, x, y, &chain);
    MouseDownEvent ev = in;
    DispatchChain(
        win, chain, &ev,
        [](const HitRect& hr, DispatchPhase phase) {
            return hr.mouseDownPhase == phase ? hr.onMouseDown : Listener{};
        },
        true);
    VecReset(chain);
}

static void DispatchMouseDown(Window* win, const MouseDownEvent& in) {
    WindowModifiersChanged(win, in.modifiers);
    if (win->active && in.modifiers.alt) {
        win->altUsed = true;
    }
#ifndef NDEBUG
    // paint_debug_info's capture-phase listener: a press on a debug label,
    // the secondary modifier held, prints where its element was made and
    // goes no further.
    if (win->hasDebugSource && in.modifiers.Secondary() &&
        win->debugSourceBounds.Contains({in.x, in.y})) {
        char cwd[1024] = {};
        PlatGetCwd(cwd, (int)sizeof(cwd));
        log(DebugSourceMessage(GetTempArena(), Str(cwd), win->debugSourceFile,
                               win->debugSourceLine, win->debugSourceColumn));
        win->debugSourcePrints++;
        return;
    }
#endif
    win->pressTookFocus = false;
    win->touchPress = win->touchPressPending;
    win->defaultPrevented = false;
    win->touchPressPending = false;
    float x = in.x;
    float y = in.y;
    WindowPointerInput(win, x, y);
    // text_selection.rs resets this in capture phase. Controls that own the
    // press set it while the event bubbles; selection begins afterwards.
    BaseResetTextSelectionSuppression(win->app);
    // Every mouse button dismisses both tooltip paths immediately. Hold the
    // trigger's tooltip off until the pointer leaves it.
    TooltipHide(win);
    win->tooltipPressedTrigger.w = -1;
    Vec<int> tipChain;
    HitChain(win, x, y, &tipChain);
    for (int k = 0; k < len(tipChain); k++) {
        const HitRect& hr = win->paint.hits[tipChain[k]];
        if (hr.tooltip.s) {
            win->tooltipPressedTrigger = hr.bounds;
            break;
        }
    }
    VecReset(tipChain);
    if (!in.fromNativeSurface) {
        for (const auto& surface : win->paintedNativeSurfaces) {
            if (surface.onMouseDown.IsValid()) {
                ListenerCall(win->app, win, surface.onMouseDown, &in);
            }
        }
    }
    if (win->onMouseDown.IsValid()) {
        ListenerCall(win->app, win, win->onMouseDown, &in);
    }
    // Secondary buttons reach mouse-down handlers and an opt-in auxiliary
    // click target. Only the primary button takes focus or places a caret.
    if (!in.IsFocusing()) {
        const HitRect* hit = HitTestRect(&win->paint, x, y);
        bool auxiliary =
            hit && hit->auxiliaryClick &&
            (in.button == MouseButton::Middle ||
             (in.button == MouseButton::Right && hit->auxiliaryRightClick));
        win->auxiliaryPressedId = auxiliary ? hit->id : 0;
        win->auxiliaryPressedButton = in.button;
        // Over the whole chain, not just the element the press landed on: a
        // table row marks itself as right-clicked and the context menu that
        // wraps the table opens, both from the one press. That is why
        // `cx.stop_propagation()` exists on this path at all — a cell that
        // takes a secondary press keeps the row under it from taking it too.
        // The field under the press is the innermost listener on the way out,
        // so it has the press first.
        if (in.button == MouseButton::Right &&
            !(hit && hit->preventDefaultOnMouseDown)) {
            InputRightPress(win, in);
        }
        DispatchMouseDownChain(win, x, y, in);
        DispatchMouseDownOut(win, in);
        ClearPendingClick(win);
        AppInvalidate(win);
        return;
    }
    // The scrollbar sits over whatever it scrolls, so it is asked first: a
    // press on the bar is the bar's, not the row underneath it. Rust says the
    // same with cx.stop_propagation().
    // Inspector::is_picking: the press picks the element under the pointer
    // and goes no further, so the page it is over is not clicked.
    if (win->inspector.picking) {
        win->inspector.pending = true;
        win->inspector.pendingX = x;
        win->inspector.pendingY = y;
        DispatchMouseDownOut(win, in);
        ClearPendingClick(win);
        AppInvalidate(win);
        return;
    }
    bool barHorizontal = false;
    ScrollRect* bar = ScrollbarAt(&win->paint, x, y, &barHorizontal);
    if (bar && ScrollbarCovered(win->paint, *bar, x, y)) {
        bar = nullptr;
    }
    if (bar) {
        SetMouseDown(win, true);
        // The release that lets the bar go is this button's, the same as
        // for an element press below.
        win->pressedButton = in.button;
        ScrollbarPressKind kind = in.modifiers.shift
                                      ? ScrollbarPressKind::ShiftMouse
                                      : ScrollbarPressKind::Mouse;
        (void)ScrollbarPress(win, bar, x, y, barHorizontal, kind);
        DispatchMouseDownOut(win, in);
        // The bar took the press, so nothing is waiting to become a click.
        ClearPendingClick(win);
        // d8376ad5 moved Rust's notify below its thumb/track branch. This
        // shared dispatch point already covers both: a track jump gets a
        // frame immediately even when the scroll handle only stages state.
        AppInvalidate(win);
        return;
    }
    const HitRect* hit = HitTestRect(&win->paint, x, y);
    int id = hit ? hit->id : 0;
    SetMouseDown(win, true);
    win->pressedId = id;
    // window.active_drag: a press on an element with a payload starts the
    // drag, and it lasts until the button comes back up.
    if (win->dragPathStorage) win->dragPathStorage->Reset();
    win->activeDrag = hit ? hit->drag : DragPayload{};
    if (StrEq(win->activeDrag.kind, kDraggedPathsKind) && win->activeDrag
                                                              .data) {
        if (!win->dragPathStorage) win->dragPathStorage = ArenaNew();
        Arena* storage = win->dragPathStorage;
        auto* source = (const DraggedPaths*)win->activeDrag.data;
        auto* paths = (Str*)Alloc(storage, source->count * sizeof(Str));
        for (int i = 0; i < source->count; i++)
            paths[i] = StrDup(storage, source->paths[i]);
        auto* copied = ArenaNew<DraggedPaths>(storage);
        *copied = {paths, source->count};
        win->activeDrag.data = copied;
    }
    win->dragOverId = 0;
    // cursor_offset, which GPUI takes as the drag starts: how far into the
    // element the press was.
    win->dragOffX = hit ? x - hit->bounds.x : 0;
    win->dragOffY = hit ? y - hit->bounds.y : 0;
    // A press takes focus only where the element asked for it. Rust gives a
    // disabled widget its element id all the same — `div().id(id)` is what
    // makes it hit-testable and hoverable — and hangs `track_focus` off
    // `when(!disabled)`, so pressing one leaves focus where it was; and
    // `track_focus` on an enabled one still does not focus it, which is why
    // only the widgets that call `focus()` themselves are `FocusOnPress`.
    // What the press focuses is what the element said it is focusable *as*,
    // which until focus handles existed was always the same number it is hit
    // as. A box tracking a handle is the first case where the two differ.
    //
    // Asked of the chain, not of the one rect the hit test names: a press is
    // *on* every box that contains it, the way `hovered` is. That is what
    // `list.rs` and `data_table.rs` rely on — the focus call hangs off a press
    // on a row, and the row is inside the thing that takes the focus. The
    // innermost box that wants the press wins, so a field inside a table still
    // takes it for itself, and a row that is only hit-testable is stepped over
    // rather than swallowing the press on the way past.
    int focusTarget = 0;
    {
        Vec<int> chain;
        HitChain(win, x, y, &chain);
        for (int k = 0; k < len(chain); k++) {
            int fid = win->paint.hits[chain[k]].focusId;
            if (fid && FocusIdIsFocusable(win, fid) &&
                FocusIdTakesPress(win, fid)) {
                focusTarget = fid;
                break;
            }
        }
        VecReset(chain);
    }
    // A divider claims the default action before either a tracked ancestor
    // or an input can take focus. Use the current hit, so a covered divider
    // cannot claim a press aimed at a control above it.
    if (hit && hit->preventDefaultOnMouseDown) {
        win->defaultPrevented = true;
    } else if (focusTarget) {
        WindowSetFocusId(win, focusTarget);
        // GPUI's focusable element prevents the default as it takes focus,
        // so what the press bubbles through next knows it was taken.
        win->pressTookFocus = true;
    }
    // on_mouse_down, ahead of the click: an element that wants the press
    // itself — a slider jumping to it — gets the whole event, not the
    // ClickEvent the click path builds.
    {
        // on_mouse_down over the whole chain, not just the element the press
        // landed on: a tile's frame hears the press its drag bar took, which
        // is what brings it to the front.
        DispatchMouseDownChain(win, x, y, in);
    }
    DispatchMouseDownOut(win, in);
    // A semantic control can suppress selection without consuming the mouse
    // event. Ask the whole hit chain because a text/icon child may be the
    // innermost rectangle while the Button around it owns the press.
    {
        Vec<int> chain;
        HitChain(win, x, y, &chain);
        for (int i = 0; i < len(chain); i++) {
            if (win->paint.hits[chain[i]].suppressTextSelection) {
                BaseSuppressTextSelection(win->app);
                break;
            }
        }
        VecReset(chain);
    }
    if (hit && hit->slider) {
        BaseSuppressTextSelection(win->app);
        SliderPress(win, hit, {x, y});
    }
    InputState* inputAtPress = InputAtPosition(&win->paint, x, y);
    if (inputAtPress && !inputAtPress->disabled) {
        BaseSuppressTextSelection(win->app);
    }
    // A finger selects read-only text with a long press only. Inputs keep
    // their native double-tap word selection; a touch-synthesized double
    // press on selectable text suppresses the pointer path entirely.
    if (win->touchPress && in.clickCount == 2 && !inputAtPress &&
        TextHitOffsetAt(&win->paint, x, y, false) >= 0) {
        BaseSuppressTextSelection(win->app);
    }
    InputPress(win, in);
    // Bubble handlers and built-in controls have now had the same chance to
    // suppress that Rust gives them. A press anywhere else starts or clears
    // the window-owned selection.
    WindowSelectionPress(win, x, y, in.clickCount, in.modifiers.shift);
    // The click itself is not here: GPUI holds the press and fires on_click
    // from the release, on the element that took both. DispatchMouseUp does
    // that; what the press leaves behind is pressedId and the count.
    win->pressPending = true;
    win->pressedCount = in.clickCount;
    win->pressedX = x;
    win->pressedY = y;
    win->pressedMoved = false;
    win->pressedButton = in.button;
    win->pressedModifiers = in.modifiers;
    // TitleBar::on_double_click -> window.zoom_window(), in title_bar.rs. The
    // press was dispatched first, so an element that put itself in the title
    // bar still saw it — Rust bubbles the same way. The empty half of the band
    // counts too, since the gap between a TitleBar's controls is no hit rect
    // of its own — but only in a window that draws its own title bar: in one
    // wearing the system caption the top of the client area is ordinary
    // content, and a double click there is not a zoom. Windows answers
    // WM_NCHITTEST with HTCAPTION over the caption and never sends that press
    // here at all, so on that platform this is only the empty half.
    bool caption = id == ClickWinCaption ||
                   (id == 0 && win->opts.clientTitleBar && y < kCaptionH);
    if (in.clickCount == 2 && caption && win->opts.maximizable) {
        AppToggleMaximize(win);
    }
    AppInvalidate(win);
}

static void DispatchMouseUp(Window* win, const MouseUpEvent& in,
                            bool canceled = false) {
    // The pointer is held for the button that took the press; a second
    // button coming up while that one is still down — a right click during
    // a left drag — is not the release the capture waits for.
    if (!win->mouseDown || in.button == win->pressedButton) {
        SetMouseDown(win, false);
    }
    // with_unset_drag_pos: the release ends the scrollbar drag wherever it
    // landed. The release itself may carry a final displacement without an
    // intervening move, so invert it before dropping the capture.
    if (in.button == MouseButton::Left || canceled) {
        if (!canceled && (win->scrollDragId || win->scrollDragInput)) {
            (void)ScrollbarDrag(win, in.x, in.y, true);
        }
        win->scrollDragId = 0;
        win->scrollDragGrab = 0;
        win->scrollDragInput = nullptr;
    }
    // End the selection before capture and bubble handlers can consume the
    // release.
    WindowSelectionRelease(win);
    if (!canceled)
        DispatchMouseObservers(win, in, &PaintCtx::MouseObserver::up);
    if (!canceled && win->onMouseUp.IsValid()) {
        ListenerCall(win->app, win, win->onMouseUp, &in);
    }
    // The element under the pointer hears the release, then the one that took
    // the press stops being held. A drag that ended somewhere else leaves the
    // first of those empty, which is what on_mouse_up_out is for.
    const HitRect* hit =
        canceled ? nullptr : HitTestRect(&win->paint, in.x, in.y);
    if (!canceled) {
        Vec<int> chain;
        HitChain(win, in.x, in.y, &chain);
        MouseUpEvent ev = in;
        DispatchChain(
            win, chain, &ev, [](const HitRect& hr, DispatchPhase phase) {
                return hr.mouseUpPhase == phase ? hr.onMouseUp : Listener{};
            });
        VecReset(chain);
    }
    // on_mouse_up_out: every element that asked for the release it did not
    // get. Rust hears one wherever the pointer is, so this walks the frame
    // rather than only the element that took the press — a drag that ended
    // off the edge is the case it exists for.
    for (int i = 0; i < len(win->paint.hits); i++) {
        const HitRect& hr = win->paint.hits[i];
        if (hr.onMouseUpOut.IsValid() &&
            (canceled || !hr.bounds.Contains({in.x, in.y}))) {
            ListenerCall(win->app, win, hr.onMouseUpOut, &in);
        }
    }
    // on_drop: the element under the pointer that takes this drag hears where
    // it landed. It runs after on_mouse_up_out, so a source that is winding
    // its own drag down has already done so by the time the target acts.
    // A drag that actually happened takes the release: GPUI hands the up to
    // the drop and the click never runs. A press that picked a payload up and
    // never went anywhere is still a click.
    bool dragged = !canceled && win->activeDrag.IsValid() && win->pressedMoved;
    if (dragged) {
        const HitRect* target =
            HitTestDrop(&win->paint, in.x, in.y, win->activeDrag.kind);
        if (target) {
            DropEvent ev = {win->activeDrag, in.x, in.y, target->bounds};
            if (win->fileDrop) {
                ev.externalPaths = win->fileDropPaths;
                ev.externalText = win->fileDropText;
                ev.externalUrl = win->fileDropUrl;
            }
            ListenerCall(win->app, win, target->onDrop, &ev);
        }
    }
    // active_drag.take(): the drag is over whether or not it went anywhere.
    // A press that picked a payload up and let go without moving used to
    // leave it behind, and whatever draws from it — the dragged tab's
    // preview, a drop target's highlight — kept drawing.
    win->activeDrag = {};
    win->dragOverId = 0;
    SliderRelease(win);
    // InputState::on_mouse_up: a right press that is waiting opens the
    // field's menu; the drag is over, and the word a double click pinned
    // stops holding the selection open.
    InputState* released = !canceled && in.button == MouseButton::Right
                               ? InputAtPosition(&win->paint, in.x, in.y)
                               : nullptr;
    if (released && released->hasPendingContextMenu) {
        InputState* s = released;
        s->hasPendingContextMenu = false;
        InputHandleRightClickMenu(
            s, win->app, win, s->pendingContextMenuAt,
            s->pendingContextMenuOffset,
            s->hasPendingContextMenuHit ? &s->pendingContextMenuHit : nullptr);
    } else if (in.button == MouseButton::Right) {
        // The release landed somewhere else: the menu the press was waiting
        // to open does not open, and the wait does not carry over to a later
        // right release over the field. The press focused the field, so it
        // is the window's input.
        if (win->input && win->input->hasPendingContextMenu) {
            win->input->hasPendingContextMenu = false;
        }
    }
    InputCancelMouseGesture(win->input);
    // The click, last: GPUI's on_click fires from the release, and only when
    // the same button that went down comes up over the element that took it.
    // A press that slid off somewhere else is no click at all — which is what
    // lets a reader change their mind by moving off the button before
    // letting go.
    int upId = hit ? hit->id : 0;
    if (canceled || in.button == win->auxiliaryPressedButton) {
        int pressed = win->auxiliaryPressedId;
        win->auxiliaryPressedId = 0;
        if (!canceled && pressed && pressed == upId && hit &&
            hit->auxiliaryClick &&
            (in.button == MouseButton::Middle || hit->auxiliaryRightClick)) {
            ClickEvent event = {in.x, in.y, in.button, upId};
            event.el = hit->bounds;
            event.clickCount = in.clickCount;
            event.modifiers = in.modifiers;
            ListenerCall(win->app, win, hit->listener, &event);
            if (hit->onClick.IsValid()) hit->onClick.Call();
        }
    }
    if (!canceled &&
        ClickFromRelease(win->pressPending, win->pressedId, win->pressedButton,
                         dragged, upId, in.button)) {
        ClickEvent ev = {in.x, in.y, in.button, win->pressedId};
        ev.clickCount = win->pressedCount;
        ev.modifiers = win->pressedModifiers;
        if (hit) {
            ev.el = hit->bounds;
        }
        // on_click bubbles. GPUI registers it in the Bubble phase against the
        // element's hitbox, so every enclosing element that asked for one
        // hears the click, innermost first, until one stops it — and none of
        // gpui-kit's own do: a `Button`'s handler stops nothing, and a
        // table's sort icon sits inside the column head whose click selects
        // the column, so pressing it sorts *and* selects. The port delivered
        // the click to the one rect the hit test named, which is why a box
        // made hit-testable anywhere between the pointer and a listener took
        // the click away from it.
        bool handled = false;
        {
            Vec<int> chain;
            HitChain(win, in.x, in.y, &chain);
            win->stopPropagation = false;
            for (int k = 0; k < len(chain) && !win->stopPropagation; k++) {
                const HitRect& hr = win->paint.hits[chain[k]];
                if (!hr.listener.IsValid()) {
                    if (hr.stopClick && hr.onClick.IsValid()) {
                        handled = true;
                        break;
                    }
                    continue;
                }
                handled = true;
                bool stops = hr.stopClick;
                ListenerCall(win->app, win, hr.listener, &ev);
                if (stops) {
                    break;
                }
            }
            VecReset(chain);
        }
        if (!handled && win->onClick.IsValid() && !(hit && hit->slider)) {
            // A press on a slider is handled by the slider, so it is not the
            // outside click that dismisses an overlay.
            ListenerCall(win->app, win, win->onClick, &ev);
        }
        if (hit && hit->onClick.IsValid()) {
            hit->onClick.Call();
        }
        // El::OnClickAction, last. The element asked for an action rather
        // than a handler, and the action walks out from the focus the way a
        // chord's would — so a dialog's Cancel button reaches the same
        // handler its escape key does.
        //
        // Out through the enclosing elements, not just the one the pointer
        // landed on: the wrapper that names the action is an ancestor of the
        // button that was actually hit, which is how Rust's Cancel and Action
        // wrappers are written. The first one that names an action wins.
        Vec<int> clickChain;
        HitChain(win, in.x, in.y, &clickChain);
        for (int k = 0; k < len(clickChain); k++) {
            const HitRect& hr = win->paint.hits[clickChain[k]];
            if (!hr.clickAction) {
                continue;
            }
            WindowDispatchActionAtFocus(win, FocusHandle{hr.clickActionFocusId},
                                        hr.clickAction, hr.clickActionArg);
            break;
        }
    }
    ClearPendingClick(win);
    AppInvalidate(win);
}

void WindowCancelPointerGesture(Window* win) {
    if (!win) return;
    win->auxiliaryPressedId = 0;
    if (!win->mouseDown) return;
    MouseUpEvent canceled;
    canceled.canceled = true;
    canceled.button = win->pressedButton;
    canceled.x = win->mouseX;
    canceled.y = win->mouseY;
    canceled.modifiers = win->mouseModifiers;
    DispatchMouseUp(win, canceled, true);
}

static void DispatchMouseExited(Window* win, const MouseExitEvent& in) {
    const HitRect* pressed = HitRectById(win, win->pressedId);
    bool resizing = pressed && (pressed->cursor == CursorKind::ColResize ||
                                pressed->cursor == CursorKind::RowResize);
    if (!in.pressed || resizing || (win->sel && win->sel->gesture.selecting) ||
        (win->input && win->input->selecting)) {
        WindowCancelPointerGesture(win);
    }
    win->pointerInWindow = false;
    // Some hosts report the last in-window position in their exit packet.
    // The event itself is what tells an editor hover the pointer has left.
    for (InputState* input : win->paint.inputs) {
        if (input->hoverText.s || !input->hoverAsked) {
            InputDismissHover(input);
        }
    }
    // leaving the window is leaving whatever was hovered, so its OnHover hears
    // it
    if (win->hoverId) {
        WindowHoverChanged(win, win->hoverId, 0);
    }
    win->hoverId = 0;
    TooltipUpdateLinkAtPointer(win);
    TextViewReportLinkHover(win);
    // The trigger's tooltip too: a pointer that left the window is off the
    // trigger, and a tooltip still waiting on its delay must not show up
    // over a window nothing is pointing at.
    if (win->tooltipOwner) {
        win->tooltipOwner = false;
        TooltipRequestHide(win);
    }
    if (win->onMouseExit.IsValid()) {
        ListenerCall(win->app, win, win->onMouseExit, &in);
    }
    AppInvalidate(win);
}

static bool HitDescendsFrom(const PaintCtx& paint, int leaf, int ancestor) {
    for (int i = leaf; i >= 0; i = paint.hits[i].parent) {
        if (i == ancestor) {
            return true;
        }
    }
    return false;
}

// The mask is a hitbox upstream. Here its scroll element records a hit-chain
// node, which gives the same occlusion answer without painting a transparent
// sibling: the topmost hit under the pointer must be the mask or one of its
// descendants.
static bool ScrollMaskIsTopmost(Window* win, const ScrollRect& s, float x,
                                float y) {
    if (s.maskHit < 0) {
        return true;
    }
    int leaf = HitLeafAt(win->paint, x, y);
    return leaf >= 0 && HitDescendsFrom(win->paint, leaf, s.maskHit);
}

static OngoingScroll* ScrollLockFor(Window* win, int id, Axis maskAxis) {
    int* slotId = maskAxis == Axis::Horizontal ? &win->scrollLockHorizontalId
                                               : &win->scrollLockVerticalId;
    OngoingScroll* slot = maskAxis == Axis::Horizontal
                              ? &win->scrollLockHorizontal
                              : &win->scrollLockVertical;
    if (*slotId != id) {
        *slotId = id;
        *slot = {};
    }
    return slot;
}

// ScrollableMask's capture-phase axis choice. Line-wheel deltas are compared
// independently; precise deltas keep the OngoingScroll lock for the gesture.
static Point ScrollMaskDelta(Window* win, const ScrollRect& s,
                             const ScrollWheelEvent& in, Axis maskAxis) {
    Point delta = WheelPixels(in, ScrollViewportW(s), ScrollViewportH(s));
    if (base::PlatScrollGestureLocks() && in.precise) {
        ScrollLockFor(win, s.id, maskAxis)->Filter(&delta, in.phase);
    }
    if (delta.x != 0 && delta.y != 0) {
        float ax = delta.x < 0 ? -delta.x : delta.x;
        float ay = delta.y < 0 ? -delta.y : delta.y;
        if (ax > ay) {
            delta.y = 0;
        } else {
            delta.x = 0;
        }
    }
    return delta;
}

static void DispatchScrollWheel(Window* win, const ScrollWheelEvent& in) {
    if (win->active && in.modifiers.alt) {
        win->altUsed = true;
    }
    ScrollWheelScope wheel(win, in);
    if (in.deltaX != 0 || in.deltaY != 0) TextSelectionRowsNoteScroll(win);
    // div().on_scroll_wheel: the element chain under the pointer, innermost
    // first, before anything scrolls. GPUI offers the gesture to the
    // interactive elements it passes through and only then to whatever would
    // scroll; a handler that clears `propagate` keeps it.
    {
        Vec<int> chain;
        HitChain(win, in.x, in.y, &chain, true);
        ScrollWheelEvent ev = in;
        ev.propagate = true;
        for (int k = len(chain) - 1; k >= 0; k--) {
            Listener listener = win->paint.hits[chain[k]].captureScrollWheel;
            if (!listener.IsValid()) continue;
            ListenerCall(win->app, win, listener, &ev);
            if (!ev.propagate) {
                wheel.TookPacket();
                VecReset(chain);
                AppInvalidate(win);
                return;
            }
        }
        for (int k = 0; k < len(chain); k++) {
            const HitRect& hr = win->paint.hits[chain[k]];
            if (!hr.onScrollWheel.IsValid()) {
                continue;
            }
            ListenerCall(win->app, win, hr.onScrollWheel, &ev);
            if (!ev.propagate) {
                wheel.TookPacket();
                VecReset(chain);
                AppInvalidate(win);
                return;
            }
        }
        VecReset(chain);
    }
    // An occluder ends the hit chain, the way gpui's occlude() does. A wheel
    // on it does not reach a scroller painted underneath, only the occluder
    // itself and what is inside it.
    int occluder = HitLeafAt(win->paint, in.x, in.y, true);
    if (occluder >= 0 && (!win->paint.hits[occluder].stopMouseDown ||
                          win->paint.hits[occluder].parent >= 0)) {
        occluder = -1;
    }
    // The field under the pointer scrolls before generic scroll boxes.
    // A single-line field passes a mostly vertical wheel through.
    InputState* field = InputAtPosition(&win->paint, in.x, in.y);
    if (occluder >= 0 && win->paint.hits[occluder].input != field) {
        field = nullptr;
    }
    if (field) {
        Point delta =
            WheelPixels(in, field->inputBounds.w, field->inputBounds.h);
        float dx = delta.x;
        float dy = delta.y;
        if (InputIsMultiLine(field)) {
            bool canY = field->contentH > field->viewH;
            // A field that does not wrap scrolls sideways too, and a wheel
            // with no sideways delta over one that can only go that way is
            // read as one, the way a scrolled box reads it. A single-line
            // field does not: a vertical wheel over wide text stays vertical.
            bool canX = field->contentW > field->viewW;
            if (canX && !canY && dx == 0) {
                dx = dy;
                dy = 0;
            }
        }
        bool mayStretch = true;
        for (const ScrollRect& s : win->paint.scrolls) {
            if (s.input != field && s.bounds.Contains({in.x, in.y}) &&
                ScrollRectTakesVerticalWheel(s, in)) {
                mayStretch = false;
                break;
            }
        }
        if (InputOnScrollWheel(field, win->app, win, dx, dy, in.phase,
                               in.precise, mayStretch)) {
            wheel.TookPacket();
            AppInvalidate(win);
            return;
        }
    }
    // The scrolled box under the pointer takes the wheel, which is what a
    // `div().overflow_scroll()` does in GPUI — the offset is the view's here,
    // so the box reports where it should now be rather than moving itself.
    // Only a box that asked for the event gets it; anything else falls
    // through to the window subscription, as it did before there were any.
    for (int i = len(win->paint.scrolls) - 1; i >= 0; i--) {
        ScrollRect& s = win->paint.scrolls[i];
        if (!s.onScroll.IsValid() || !s.bounds.Contains({in.x, in.y})) {
            continue;
        }
        if (occluder >= 0 &&
            !HitDescendsFrom(win->paint, s.ownerHit, occluder)) {
            continue;
        }
        // ScrollableMask::vertical_wheel. A plain wheel has no horizontal
        // axis, so its vertical lines move this scroller sideways. Once it
        // cannot move, the same event reaches the parent. Trackpad pixels
        // and a horizontal wheel fall through to the scroller below.
        if (s.maskAxes & 4) {
            // Occluded the same way as the other masks: an overlay keeps the
            // wheel off this strip and off the scroller under it.
            if (!ScrollMaskIsTopmost(win, s, in.x, in.y)) {
                AppInvalidate(win);
                return;
            }
        }
        if ((s.maskAxes & 4) && in.deltaX == 0) {
            // A page moves the strip by its width, once the axis is remapped.
            // Once it is at its edge the parent scrolls instead.
            float dy = in.pages ? in.pagesY * s.bounds.w : in.deltaY;
            bool finite = dy == dy && (dy - dy) == 0.f;
            if (!in.precise && dy != 0 && finite) {
                float axisMax = s.contentW - s.bounds.w;
                if (axisMax < 0) {
                    axisMax = 0;
                }
                float current = s.scrollX;
                if (current < 0) {
                    current = 0;
                }
                if (current > axisMax) {
                    current = axisMax;
                }
                // Rust stores a negative offset and adds pixel_delta.y. The
                // offset here grows as the strip scrolls toward its end, and
                // a notch toward the user is a negative deltaY.
                float next = current - dy;
                if (next < 0) {
                    next = 0;
                }
                if (next > axisMax) {
                    next = axisMax;
                }
                if (next != current) {
                    WindowScrollNoteUser(win, s.id);
                    ScrollbarEmit(win, &s, next, s.scrollY);
                    wheel.TookPacket();
                    return;
                }
            }
            continue;
        }
        if (s.maskAxes & 3) {
            // A horizontal mask whose content fits gives a swipe with any
            // vertical part back to the parent. The offset is not clamped
            // before the comparison upstream, so consuming the swipe would
            // swallow the document scroll over a table that cannot move.
            if ((s.maskAxes & 1) != 0 && (s.maskAxes & 2) == 0 &&
                in.deltaY != 0 && s.contentW <= ScrollViewportW(s)) {
                continue;
            }
            // A dialog/menu above the mask blocks the whole gesture; letting
            // the search continue would scroll the ancestor underneath the
            // same overlay instead.
            if (!ScrollMaskIsTopmost(win, s, in.x, in.y)) {
                AppInvalidate(win);
                return;
            }
            Point horizontal = {};
            Point vertical = {};
            if (s.maskAxes & 1) {
                horizontal = ScrollMaskDelta(win, s, in, Axis::Horizontal);
            }
            if (s.maskAxes & 2) {
                vertical = ScrollMaskDelta(win, s, in, Axis::Vertical);
            }

            // Both masks see the same gesture upstream. They agree on the
            // dominant axis; the raw comparison only resolves an exact-zero
            // or equal-delta case without making one axis remap the other.
            bool takeX = (s.maskAxes & 1) && horizontal.x != 0;
            bool takeY = (s.maskAxes & 2) && vertical.y != 0;
            if (takeX && takeY) {
                float ax = in.deltaX < 0 ? -in.deltaX : in.deltaX;
                float ay = in.deltaY < 0 ? -in.deltaY : in.deltaY;
                takeX = ax > ay;
                takeY = !takeX;
            }
            if (takeX) {
                // last_horizontal_scroll_claim: the clamped change, Rust's
                // sign. The offset stored below is already clamped, so a
                // transient past-edge value is not kept for the next event.
                if (horizontal.x != 0) {
                    float axisMax = s.contentW - s.bounds.w;
                    float moved = HorizontalScrollMoved(-s.scrollX,
                                                        horizontal.x, axisMax);
                    NoteHorizontalScrollClaim(moved);
                }
                float offX = ClampScroll(s.scrollX - horizontal.x, s.contentW,
                                         s.bounds.w);
                if (offX != s.scrollX) {
                    WindowScrollNoteUser(win, s.id);
                    ScrollbarEmit(win, &s, offX, s.scrollY);
                } else {
                    AppInvalidate(win);
                }
                // Horizontal masks trap the gesture even at the edge: GPUI
                // would otherwise remap it onto a vertical-only ancestor.
                wheel.TookPacket();
                return;
            }
            if (takeY) {
                float offY = ClampScroll(s.scrollY - vertical.y, s.contentH,
                                         ScrollViewportH(s));
                if (offY == s.scrollY) {
                    // Vertical scroll chaining: the parent gets the wheel at
                    // the edge or when this viewport has no overflow.
                    continue;
                }
                WindowScrollNoteUser(win, s.id);
                ScrollbarEmit(win, &s, s.scrollX, offY);
                wheel.TookPacket();
                return;
            }
            // Dominated by an axis this mask does not own.
            continue;
        }
        bool canY = ScrollsY(s);
        bool canX = ScrollsX(s);
        if (s.virtualListWheelAxis != ScrollWheelAxis::Any) {
            bool vertical = fabsf(in.deltaY) >= fabsf(in.deltaX);
            ScrollWheelAxis axis = vertical ? ScrollWheelAxis::Vertical
                                            : ScrollWheelAxis::Horizontal;
            if (s.virtualListWheelAxis != axis) continue;
            canY = vertical && s.contentH > ScrollViewportH(s);
            canX = !vertical && s.contentW > ScrollViewportW(s);
        }
        if (!canY && !canX) {
            continue;
        }
        Point delta = WheelPixels(in, ScrollViewportW(s), ScrollViewportH(s));
        float dx = delta.x;
        float dy = delta.y;
        // A vertical_wheel scroller keeps its axis lock: a vertical pixel
        // gesture was already handed to the parent above. Every other
        // horizontal-only box still reads a wheel with no sideways delta as
        // sideways, which is what a mouse without a tilt wheel needs.
        if (canX && !canY && dx == 0 && (s.maskAxes & 4) == 0) {
            dx = in.pages ? in.pagesY * ScrollViewportW(s) : dy;
            dy = 0;
        }
        float offX = 0, offY = 0;
        ScrollOffsetBy(s, canX, canY, dx, dy, &offX, &offY);
        if (offX == s.scrollX && offY == s.scrollY) {
            if (dx != 0 || dy != 0) continue;
            AppInvalidate(win);
            return;
        }
        WindowScrollNoteUser(win, s.id);
        ScrollbarEmit(win, &s, offX, offY);
        wheel.TookPacket();
        return;
    }
    if (occluder < 0 && win->onScrollWheel.IsValid()) {
        ListenerCall(win->app, win, win->onScrollWheel, &in);
    }
    AppInvalidate(win);
}

static void DispatchFileDrop(Window* win, const FileDropEvent& in);

// Where a platform gesture is hit-tested: where its touch began, so a pan
// or a pinch that wanders off the element (or a pan's inertia that carries
// past the window) stays with it.
static Point GestureHitPoint(Window* win, float x, float y) {
    return win->gestureAnchored ? win->gestureAnchor : Point{x, y};
}

// dispatch_mouse_event for a PinchEvent: the element chain under its center,
// innermost first, until a handler clears `propagate`. A touch-screen pinch
// uses the point its touch began at.
static void DispatchPinch(Window* win, const PinchEvent& in) {
    if (win->active && in.modifiers.alt) {
        win->altUsed = true;
    }
    Vec<int> chain;
    Point at = GestureHitPoint(win, in.x, in.y);
    HitChain(win, at.x, at.y, &chain);
    for (int k = 0; k < len(chain); k++) {
        const HitRect& hr = win->paint.hits[chain[k]];
        if (!hr.onPinch.IsValid()) {
            continue;
        }
        PinchEvent ev = in;
        ev.propagate = true;
        ListenerCall(win->app, win, hr.onPinch, &ev);
        if (!ev.propagate) {
            break;
        }
    }
    VecReset(chain);
    AppInvalidate(win);
}

// A GestureEvent goes the way a PinchEvent does. A pan no handler kept
// scrolls the box where it began, as a precise wheel.
static void DispatchGesture(Window* win, const GestureEvent& in) {
    Vec<int> chain;
    Point at = GestureHitPoint(win, in.x, in.y);
    HitChain(win, at.x, at.y, &chain);
    bool taken = false;
    for (int k = 0; k < len(chain); k++) {
        const HitRect& hr = win->paint.hits[chain[k]];
        if (!hr.onGesture.IsValid()) {
            continue;
        }
        GestureEvent ev = in;
        ev.propagate = true;
        ListenerCall(win->app, win, hr.onGesture, &ev);
        if (!ev.propagate) {
            taken = true;
            break;
        }
    }
    VecReset(chain);
    if (!taken && in.kind == GestureKind::Pan) {
        ScrollWheelEvent wheel = {};
        wheel.x = at.x;
        wheel.y = at.y;
        wheel.deltaX = in.dx;
        wheel.deltaY = in.dy;
        wheel.precise = true;
        wheel.modifiers = in.modifiers;
        wheel.phase = in.phase;
        DispatchScrollWheel(win, wheel);
        return;
    }
    AppInvalidate(win);
}

static TouchCapture* TouchCaptureFind(Window* win, uint32_t pointerId) {
    for (TouchCapture& c : win->touchCaptures) {
        if (c.listener.IsValid() && c.pointerId == pointerId) {
            return &c;
        }
    }
    return nullptr;
}

bool WindowTouchKept(Window* win, uint32_t pointerId) {
    return win && TouchCaptureFind(win, pointerId);
}

// A Started goes to the chain under it until a handler clears `propagate`;
// that handler keeps the contact. The rest go to it alone, or nowhere.
static void DispatchTouch(Window* win, const TouchEvent& in) {
    TouchCapture* held = TouchCaptureFind(win, in.pointerId);
    if (in.phase != TouchPhase::Started) {
        if (!held) {
            return;
        }
        Listener l = held->listener;
        if (in.phase == TouchPhase::Ended ||
            in.phase == TouchPhase::Cancelled) {
            *held = {};
        }
        TouchEvent ev = in;
        ListenerCall(win->app, win, l, &ev);
        AppInvalidate(win);
        return;
    }
    // a Started for a contact still held means its end went missing
    if (held) {
        *held = {};
    }
    Vec<int> chain;
    HitChain(win, in.x, in.y, &chain);
    for (int k = 0; k < len(chain); k++) {
        Listener l = win->paint.hits[chain[k]].onTouch;
        if (!l.IsValid()) {
            continue;
        }
        TouchEvent ev = in;
        ev.propagate = true;
        ListenerCall(win->app, win, l, &ev);
        if (ev.propagate) {
            continue;
        }
        TouchCapture* slot = TouchCaptureFind(win, in.pointerId);
        for (TouchCapture& c : win->touchCaptures) {
            if (!slot && !c.listener.IsValid()) {
                slot = &c;
            }
        }
        if (slot) {
            *slot = {in.pointerId, l};
        }
        break;
    }
    VecReset(chain);
    AppInvalidate(win);
}

void WindowGestureBegin(Window* win, float x, float y) {
    if (!win) {
        return;
    }
    win->gestureAnchored = true;
    win->gestureAnchor = {x, y};
}

void WindowGestureEnd(Window* win) {
    if (win) {
        win->gestureAnchored = false;
    }
}

bool WindowWantsGestures(Window* win, float x, float y) {
    if (!win) {
        return false;
    }
    Vec<int> chain;
    HitChain(win, x, y, &chain);
    bool wants = false;
    for (int k = 0; k < len(chain); k++) {
        if (win->paint.hits[chain[k]].onGesture.IsValid()) {
            wants = true;
            break;
        }
    }
    VecReset(chain);
    return wants;
}

float TouchZoomDelta(TouchZoom* z, float distance, TouchPhase phase) {
    if (phase == TouchPhase::Started || z->first <= 0) {
        z->first = distance;
        z->last = distance;
        return 0;
    }
    float delta = (distance - z->last) / z->first;
    z->last = distance;
    if (phase == TouchPhase::Ended || phase == TouchPhase::Cancelled) {
        *z = {};
    }
    return delta;
}

static bool DeviceNameAlnum(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z');
}

static char DeviceNameLower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

// Whether `word`, lowercase, is one of the words of `s`, any case.
static bool HasWordNoCase(Str s, const char* word) {
    int n = (int)strlen(word);
    int i = 0;
    while (i < len(s)) {
        while (i < len(s) && !DeviceNameAlnum(s.s[i])) {
            i++;
        }
        int start = i;
        while (i < len(s) && DeviceNameAlnum(s.s[i])) {
            i++;
        }
        if (i - start != n) {
            continue;
        }
        bool same = true;
        for (int k = 0; k < n && same; k++) {
            same = DeviceNameLower(s.s[start + k]) == word[k];
        }
        if (same) {
            return true;
        }
    }
    return false;
}

PenTool PenToolOf(Str deviceName, bool hasTouch, bool hasPressure) {
    if (hasTouch) {
        return PenTool::NotPen;
    }
    bool eraser = HasWordNoCase(deviceName, "eraser");
    // "pen" alone is not enough: a tablet called "... Pen" names its puck
    // "... Pen Mouse (0x..)", which has no pressure
    if (!hasPressure && !eraser && !HasWordNoCase(deviceName, "stylus")) {
        return PenTool::NotPen;
    }
    return eraser ? PenTool::Eraser : PenTool::Pen;
}

float ScrollAxisNotches(ScrollAxisState* axis, double value) {
    bool known = axis->known;
    double last = axis->last;
    axis->known = true;
    axis->last = value;
    if (!known || axis->increment == 0) {
        return 0;
    }
    return (float)((last - value) / axis->increment);
}

void PenContactTip(PenContact* pc, uint32_t pointerId, bool eraser,
                   uint32_t time) {
    pc->pending = true;
    pc->pointerId = pointerId;
    pc->eraser = eraser;
    pc->time = time;
}

bool PenContactCore(Window* win, PenContact* pc, TouchPhase phase,
                    uint32_t time, float x, float y, Modifiers mods) {
    if (phase == TouchPhase::Started) {
        // a tip whose core press went elsewhere must not claim a mouse's
        bool pen = pc->pending && pc->time == time;
        pc->pending = false;
        if (!pen) {
            return false;
        }
    } else if (!pc->down) {
        return false;
    }
    TouchEvent ev = {};
    ev.phase = phase;
    ev.pointerId = pc->pointerId;
    ev.x = x;
    ev.y = y;
    ev.pen = true;
    ev.eraser = pc->eraser;
    ev.modifiers = mods;
    PlatformInput in = InputTouch(ev);
    WindowDispatchInput(win, &in);
    if (phase == TouchPhase::Started) {
        pc->down = WindowTouchKept(win, pc->pointerId);
        return pc->down;
    }
    if (phase == TouchPhase::Ended || phase == TouchPhase::Cancelled) {
        pc->down = false;
    }
    return true;
}

void WindowDispatchInput(Window* win, const PlatformInput* input) {
    if (!win || !input) {
        return;
    }
    switch (input->kind) {
        case PlatformInputKind::MouseDown:
            DispatchMouseDown(win, input->mouseDown);
            break;
        case PlatformInputKind::MouseUp:
            DispatchMouseUp(win, input->mouseUp);
            break;
        case PlatformInputKind::MouseMove:
            DispatchMouseMove(win, input->mouseMove);
            break;
        case PlatformInputKind::MouseExited:
            DispatchMouseExited(win, input->mouseExited);
            break;
        case PlatformInputKind::ScrollWheel:
            DispatchScrollWheel(win, input->scrollWheel);
            break;
        case PlatformInputKind::TouchDrag: {
            const TouchDragEvent& touch = input->touchDrag;
            if (touch.phase == TouchPhase::Ended ||
                touch.phase == TouchPhase::Cancelled) {
                // The drag was the finger's whole gesture; no press follows.
                win->touchPressPending = false;
            }
            if (touch.phase == TouchPhase::Started) {
                // GlobalState::note_touch: every touch is offered as a drag
                // first, which is how a tap's mouse events are later told
                // apart from a mouse's.
                BaseNoteTouch(win->app);
                win->touchPressPending = true;
                win->touchScrollbarDrag = false;
                win->scrollDragId = 0;
                win->scrollDragGrab = 0;
                win->scrollDragInput = nullptr;
                if (win->sel) {
                    win->sel->hasTouchEdgeDrag = false;
                }
                bool horizontal = false;
                ScrollRect* bar =
                    ScrollbarAt(&win->paint, touch.startPosition.x,
                                touch.startPosition.y, &horizontal);
                if (bar &&
                    ScrollbarCovered(win->paint, *bar, touch.startPosition.x,
                                     touch.startPosition.y)) {
                    bar = nullptr;
                }
                win->touchScrollbarDrag =
                    bar && ScrollbarPress(win, bar, touch.startPosition.x,
                                          touch.startPosition.y, horizontal,
                                          ScrollbarPressKind::Touch);
                if (win->touchScrollbarDrag &&
                    (touch.position.x != touch.startPosition.x ||
                     touch.position.y != touch.startPosition.y)) {
                    (void)ScrollbarDrag(win, touch.position.x, touch.position.y,
                                        true);
                }
                if (!win->touchScrollbarDrag) {
                    TouchSelectionSnapshot snap = {};
                    if (WindowSelectionTouchSnapshot(win, &snap)) {
                        for (int edge = 0; edge < 2; edge++) {
                            SelectionEdge which = edge == 0
                                                      ? SelectionEdge::Start
                                                      : SelectionEdge::End;
                            if (!snap.IsEdgeVisible(which)) {
                                continue;
                            }
                            Bounds hit =
                                TouchHandle::HitBounds(which, snap.Edge(which));
                            if (!hit.Contains(touch.position)) {
                                continue;
                            }
                            WindowSelectionBeginTouchEdgeDrag(
                                win, which, snap.Edge(which), touch.position);
                            break;
                        }
                    }
                }
                // A handle of the focused field's touch selection, which
                // SelectionHandles offers the drag to before the window can
                // take it for a pan.
                win->touchInputHandle = false;
                if (!win->touchScrollbarDrag && win->input &&
                    !(win->sel && win->sel->hasTouchEdgeDrag)) {
                    TouchSelectionSnapshot snap = {};
                    if (InputTouchSelection(win->input, win, &snap) &&
                        !snap.IsEmpty()) {
                        for (int edge = 0; edge < 2; edge++) {
                            SelectionEdge which = edge == 0
                                                      ? SelectionEdge::Start
                                                      : SelectionEdge::End;
                            if (snap.IsEdgeVisible(which) &&
                                TouchHandle::HitBounds(which, snap.Edge(which))
                                    .Contains(touch.position)) {
                                InputBeginEdgeDrag(win->input, win->app, win,
                                                   which, touch.position);
                                win->touchInputHandle = true;
                                break;
                            }
                        }
                    }
                }
                // The scrollbar and a selection handle claim first; what
                // neither took may be a slider's.
                (void)SliderTouchDrag(
                    win, touch,
                    !win->touchScrollbarDrag && !win->touchInputHandle &&
                        !(win->sel && win->sel->hasTouchEdgeDrag));
            } else if (win->touchSlider) {
                (void)SliderTouchDrag(win, touch, false);
            } else if (win->touchScrollbarDrag) {
                if (touch.phase == TouchPhase::Moved ||
                    touch.phase == TouchPhase::Ended) {
                    (void)ScrollbarDrag(win, touch.position.x, touch.position.y,
                                        touch.phase == TouchPhase::Ended);
                }
                if (touch.phase == TouchPhase::Ended ||
                    touch.phase == TouchPhase::Cancelled) {
                    ScrollbarFlush(win, TimeNow());
                    win->touchScrollbarDrag = false;
                    win->scrollDragId = 0;
                    win->scrollDragGrab = 0;
                    win->scrollDragInput = nullptr;
                }
            } else if (win->touchInputHandle) {
                if (win->input && touch.phase == TouchPhase::Moved) {
                    InputUpdateEdgeDrag(win->input, win->app, win,
                                        touch.position);
                }
                if (touch.phase == TouchPhase::Ended ||
                    touch.phase == TouchPhase::Cancelled) {
                    if (win->input) {
                        InputEndEdgeDrag(win->input, win->app, win);
                    }
                    win->touchInputHandle = false;
                }
                AppInvalidate(win);
            } else if (win->sel && win->sel->hasTouchEdgeDrag) {
                if (touch.phase == TouchPhase::Moved) {
                    Point at = win->sel->touchEdgeDrag
                                   .TextPosition(touch.position);
                    WindowSelectionDrag(win, at.x, at.y);
                }
                if (touch.phase == TouchPhase::Ended ||
                    touch.phase == TouchPhase::Cancelled) {
                    WindowSelectionRelease(win);
                    win->sel->hasTouchEdgeDrag = false;
                    if (touch.phase == TouchPhase::Ended) {
                        win->sel->touchMenuOpen =
                            WindowSelectionHas(win) ||
                            (win->sel->touchActive && win->sel->pendingReflow
                                                          .owner.IsValid());
                    }
                }
                AppInvalidate(win);
            }
            break;
        }
        case PlatformInputKind::LongPress: {
            const LongPressEvent& touch = input->longPress;
            // A field under the finger selects on its own (touch.rs
            // on_long_press), and claiming the press keeps the rest of the
            // gesture its own and out of the window's text selection.
            if (touch.phase == TouchPhase::Started) {
                win->longPressInput = nullptr;
                InputState* field = InputAtPosition(
                    &win->paint, touch.startPosition.x, touch.startPosition.y);
                if (field && InputOnLongPress(field, win->app, win, touch)) {
                    win->longPressInput = field;
                    win->longPressSelection = false;
                    AppInvalidate(win);
                    break;
                }
            } else if (win->longPressInput) {
                InputState* field = win->longPressInput;
                if (touch.phase == TouchPhase::Ended ||
                    touch.phase == TouchPhase::Cancelled) {
                    win->longPressInput = nullptr;
                }
                // The press focused it; a field that has since gone is no
                // longer the window's input.
                if (field == win->input) {
                    InputOnLongPress(field, win->app, win, touch);
                }
                AppInvalidate(win);
                break;
            }
            if (touch.phase == TouchPhase::Started) {
                if (win->sel) {
                    win->sel->touchMenuOpen = false;
                    win->sel->hasTouchEdgeDrag = false;
                }
                // A context menu on the trigger. Selectable text keeps the
                // gesture; the menu sets defaultPrevented when it opens.
                if (ElementLongPress(win, touch)) {
                    win->longPressSelection =
                        win->sel && win->sel->touchSource.entity.IsValid() &&
                        WindowSelectionHas(win);
                    AppInvalidate(win);
                    break;
                }
                win->longPressSelection = WindowSelectionLongPressStart(
                    win, touch.startPosition.x, touch.startPosition.y);
            } else if (win->longPressSelection) {
                if (touch.phase == TouchPhase::Moved) {
                    WindowSelectionDrag(win, touch.position.x,
                                        touch.position.y);
                }
                if (touch.phase == TouchPhase::Ended ||
                    touch.phase == TouchPhase::Cancelled) {
                    WindowSelectionRelease(win);
                    win->longPressSelection = false;
                    if (touch.phase == TouchPhase::Ended && win->sel) {
                        win->sel->touchMenuOpen = WindowSelectionHas(win);
                    }
                }
            }
            AppInvalidate(win);
            break;
        }
        case PlatformInputKind::FileDrop:
            DispatchFileDrop(win, input->fileDrop);
            break;
        case PlatformInputKind::Pinch:
            DispatchPinch(win, input->pinch);
            break;
        case PlatformInputKind::Gesture:
            DispatchGesture(win, input->gesture);
            break;
        case PlatformInputKind::Touch:
            DispatchTouch(win, input->touch);
            break;
    }
}

PlatformInput InputMouseDown(MouseButton button, float x, float y,
                             Modifiers modifiers, int clickCount,
                             bool firstMouse) {
    PlatformInput in = {};
    in.kind = PlatformInputKind::MouseDown;
    in.mouseDown.button = button;
    in.mouseDown.x = x;
    in.mouseDown.y = y;
    in.mouseDown.modifiers = modifiers;
    in.mouseDown.clickCount = clickCount;
    in.mouseDown.firstMouse = firstMouse;
    return in;
}

PlatformInput InputMouseUp(MouseButton button, float x, float y,
                           Modifiers modifiers, int clickCount) {
    PlatformInput in = {};
    in.kind = PlatformInputKind::MouseUp;
    in.mouseUp.button = button;
    in.mouseUp.x = x;
    in.mouseUp.y = y;
    in.mouseUp.modifiers = modifiers;
    in.mouseUp.clickCount = clickCount;
    return in;
}

PlatformInput InputMouseMove(float x, float y, bool pressed,
                             MouseButton pressedButton, Modifiers modifiers) {
    PlatformInput in = {};
    in.kind = PlatformInputKind::MouseMove;
    in.mouseMove.x = x;
    in.mouseMove.y = y;
    in.mouseMove.pressed = pressed;
    in.mouseMove.pressedButton = pressedButton;
    in.mouseMove.modifiers = modifiers;
    return in;
}

PlatformInput InputMouseExited(float x, float y, bool pressed,
                               MouseButton pressedButton, Modifiers modifiers) {
    PlatformInput in = {};
    in.kind = PlatformInputKind::MouseExited;
    in.mouseExited.x = x;
    in.mouseExited.y = y;
    in.mouseExited.pressed = pressed;
    in.mouseExited.pressedButton = pressedButton;
    in.mouseExited.modifiers = modifiers;
    return in;
}

PlatformInput InputPinch(float x, float y, float delta, Modifiers modifiers,
                         TouchPhase phase) {
    PlatformInput in = {};
    in.kind = PlatformInputKind::Pinch;
    in.pinch.x = x;
    in.pinch.y = y;
    in.pinch.delta = delta;
    in.pinch.modifiers = modifiers;
    in.pinch.phase = phase;
    return in;
}

PlatformInput InputGesture(const GestureEvent& ev) {
    PlatformInput in = {};
    in.kind = PlatformInputKind::Gesture;
    in.gesture = ev;
    return in;
}

PlatformInput InputTouch(const TouchEvent& ev) {
    PlatformInput in = {};
    in.kind = PlatformInputKind::Touch;
    in.touch = ev;
    return in;
}

PlatformInput InputScrollWheel(float x, float y, float deltaX, float deltaY,
                               bool precise, Modifiers modifiers,
                               TouchPhase phase) {
    PlatformInput in = {};
    in.kind = PlatformInputKind::ScrollWheel;
    // The union starts as a MouseDownEvent, which is smaller than this one.
    in.scrollWheel = {};
    in.scrollWheel.x = x;
    in.scrollWheel.y = y;
    in.scrollWheel.deltaX = deltaX;
    in.scrollWheel.deltaY = deltaY;
    in.scrollWheel.precise = precise;
    in.scrollWheel.modifiers = modifiers;
    in.scrollWheel.phase = phase;
    return in;
}

// SPI_GETWHEELSCROLLLINES is three on a default Windows install and the other
// two platforms scroll by the same three lines. Windows reads the setting
// only for one screen at a time, so the constant is named rather than spelled
// out four times.
static const float kWheelScrollLines = 3.f;

PlatformInput InputScrollWheelPages(App* app, float x, float y, float pagesX,
                                    float pagesY, Modifiers modifiers) {
    float line = WheelNotchPixels(app) / kWheelScrollLines;
    PlatformInput in = InputScrollWheel(x, y, pagesX * line, pagesY * line,
                                        false, modifiers, TouchPhase::Moved);
    in.scrollWheel.pages = true;
    in.scrollWheel.pagesX = pagesX;
    in.scrollWheel.pagesY = pagesY;
    return in;
}

PlatformInput InputTouchDrag(TouchPhase phase, Point start, Point position) {
    PlatformInput in = {};
    in.kind = PlatformInputKind::TouchDrag;
    in.touchDrag.phase = phase;
    in.touchDrag.startPosition = start;
    in.touchDrag.position = position;
    return in;
}

PlatformInput InputLongPress(TouchPhase phase, Point start, Point position) {
    PlatformInput in = {};
    in.kind = PlatformInputKind::LongPress;
    in.longPress.phase = phase;
    in.longPress.startPosition = start;
    in.longPress.position = position;
    return in;
}

PlatformInput InputFileDrop(FileDropPhase phase, float x, float y, Str paths) {
    PlatformInput in = {};
    in.kind = PlatformInputKind::FileDrop;
    // `= {}` initializes the union's first member only: the payload past it
    // would be whatever was on the stack.
    in.fileDrop = FileDropEvent{};
    in.fileDrop.phase = phase;
    in.fileDrop.x = x;
    in.fileDrop.y = y;
    in.fileDrop.paths = paths;
    return in;
}

PlatformInput InputTextDrop(FileDropPhase phase, float x, float y, Str text,
                            Str url) {
    PlatformInput in = InputFileDrop(phase, x, y, {});
    in.fileDrop.text = text;
    in.fileDrop.url = url;
    return in;
}

static void FileDropSet(Str* dst, Str src) {
    StrFree(*dst);
    *dst = src.s && len(src) > 0 ? StrDup(src) : Str{};
}

static void FileDropStore(Window* win, const FileDropEvent& in) {
    FileDropSet(&win->fileDropPaths, in.paths);
    FileDropSet(&win->fileDropText, in.text);
    FileDropSet(&win->fileDropUrl, in.url);
}

static void FileDropClear(Window* win) {
    FileDropSet(&win->fileDropPaths, {});
    FileDropSet(&win->fileDropText, {});
    FileDropSet(&win->fileDropUrl, {});
    // Only a file drag that was installed takes the press state back with
    // it. An Exited after a refused Entered (Windows sends DragLeave either
    // way) must not turn an in-app drag's pressedMoved back into a click.
    if (win->fileDrop) {
        win->activeDrag = {};
        win->dragOverId = 0;
        win->pressedMoved = false;
    }
    win->fileDrop = false;
}

// gpui's translation of PlatformInput::FileDrop into an ExternalPaths drag:
// enter installs the drag, move and pending are a left-button move, submit
// is the mouse up that on_drop hears, and leaving takes the drag back.
static void DispatchFileDrop(Window* win, const FileDropEvent& in) {
    if (in.phase == FileDropPhase::Exited) {
        FileDropClear(win);
        AppInvalidate(win);
        return;
    }
    if (in.phase == FileDropPhase::Entered) {
        // An in-app drag already owns the pointer. A file drag does not
        // replace it. A second enter is the same file drag learning its
        // paths (the browser only has names at the drop).
        if (win->activeDrag.IsValid() && !win->fileDrop) {
            return;
        }
        FileDropStore(win, in);
        // Not in Rust: no files but text or a link is an ExternalText drag.
        bool text = len(in.paths) <= 0 && (len(in.text) > 0 || len(in.url) > 0);
        win->activeDrag
            .kind = text ? StrL("ExternalText") : StrL("ExternalPaths");
        win->activeDrag.ix = 0;
        win->activeDrag.data = nullptr;
        win->fileDrop = true;
        // The pointer already moved in the other process. The release is a
        // drop, and the click the press would have made does not run.
        win->pressedMoved = true;
        win->dragOffX = 0;
        win->dragOffY = 0;
    }
    if (!win->fileDrop) {
        return;
    }
    if (in.phase == FileDropPhase::Submit) {
        WindowSetActive(win, true);
        MouseUpEvent up = {};
        up.button = MouseButton::Left;
        up.x = in.x;
        up.y = in.y;
        up.clickCount = 1;
        DispatchMouseUp(win, up);
        FileDropClear(win);
        return;
    }
    MouseMoveEvent mv = {};
    mv.x = in.x;
    mv.y = in.y;
    mv.pressed = true;
    mv.pressedButton = MouseButton::Left;
    DispatchMouseMove(win, mv);
}

static bool AppendDecoded(StrBuilder& out, Str src) {
    if (len(src) <= 0) {
        return true;
    }
    TempStr decoded = AllocStrTemp(len(src));
    if (!decoded.s) {
        return false;
    }
    decoded.len = PercentDecode(src, decoded.s);
    return out.Append(decoded);
}

Str FileUriListToPaths(Arena* a, Str list) {
    StrBuilder out(a);
    int i = 0;
    int n = len(list);
    while (i < n) {
        int start = i;
        while (i < n && list.s[i] != '\n' && list.s[i] != '\r') {
            i++;
        }
        Str line = Str(list.s + start, i - start);
        if (i < n && list.s[i] == '\r') {
            i++;
        }
        if (i < n && list.s[i] == '\n') {
            i++;
        }
        while (len(line) > 0 && (line.s[0] == ' ' || line.s[0] == '\t')) {
            line.s++;
            line.len--;
        }
        while (len(line) > 0 && (line.s[len(line) - 1] == ' ' ||
                                 line.s[len(line) - 1] == '\t')) {
            line.len--;
        }
        if (len(line) == 0 || line.s[0] == '#') {
            continue;
        }
        Str path = line;
        if (len(line) >= 5 && memcmp(line.s, "file:", 5) == 0) {
            path = Str(line.s + 5, len(line) - 5);
            if (len(path) >= 2 && path.s[0] == '/' && path.s[1] == '/') {
                path.s += 2;
                path.len -= 2;
                int slash = 0;
                while (slash < len(path) && path.s[slash] != '/') {
                    slash++;
                }
                path.s += slash;
                path.len -= slash;
            }
        } else if (line.s[0] != '/') {
            continue;
        }
        if (len(path) == 0) {
            continue;
        }
        if (len(out) > 0 && !out.AppendChar('\n')) {
            return {};
        }
        int at = len(out);
        if (!AppendDecoded(out, path)) {
            return {};
        }
        if (len(out) == at) {
            continue;
        }
    }
    return out.TakeStr();
}

static const float kTouchSlopPx = 10.f;
static const double kTouchLongPressS = 0.5;

static float TouchDist2(Point a, Point b) {
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    return dx * dx + dy * dy;
}

static void TouchHostReset(Window* win) {
    win->touchHost = TouchHostKind::None;
    win->touchHostStart = {};
    win->touchHostLast = {};
    win->touchHostStartAt = 0;
}

static bool TouchHostHitHandle(Window* win, Point at) {
    TouchSelectionSnapshot snap = {};
    if (!WindowSelectionTouchSnapshot(win, &snap)) {
        return false;
    }
    for (int edge = 0; edge < 2; edge++) {
        SelectionEdge which =
            edge == 0 ? SelectionEdge::Start : SelectionEdge::End;
        if (!snap.IsEdgeVisible(which)) {
            continue;
        }
        if (TouchHandle::HitBounds(which, snap.Edge(which)).Contains(at)) {
            return true;
        }
    }
    return false;
}

static bool TouchHostIsDrag(TouchHostKind kind) {
    return kind == TouchHostKind::BarDrag ||
           kind == TouchHostKind::HandleDrag ||
           kind == TouchHostKind::SliderDrag;
}

static void TouchHostEmitScroll(Window* win, TouchPhase phase, Point last,
                                Point now) {
    PlatformInput in = InputScrollWheel(now.x, now.y, now.x - last.x,
                                        now.y - last.y, true, {}, phase);
    WindowDispatchInput(win, &in);
}

static void TouchHostEmitDrag(Window* win, TouchPhase phase, Point now) {
    PlatformInput in = InputTouchDrag(phase, win->touchHostStart, now);
    WindowDispatchInput(win, &in);
}

bool WindowScrollApply(Window* win, float x, float y, float dx, float dy) {
    if (!win) {
        return false;
    }
    for (int i = len(win->paint.scrolls) - 1; i >= 0; i--) {
        ScrollRect& s = win->paint.scrolls[i];
        if (!s.onScroll.IsValid() || !s.bounds.Contains({x, y})) {
            continue;
        }
        bool canY = ScrollsY(s);
        bool canX = ScrollsX(s);
        if (!canY && !canX) {
            continue;
        }
        float offX = 0, offY = 0;
        ScrollOffsetBy(s, canX, canY, dx, dy, &offX, &offY);
        if (offX == s.scrollX && offY == s.scrollY) {
            return false;
        }
        WindowScrollNoteUser(win, s.id);
        ScrollbarEmit(win, &s, offX, offY);
        return true;
    }
    return false;
}

void WindowTouchBegin(Window* win, float x, float y) {
    if (!win) {
        return;
    }
    win->touchPressPending = true;
    Point at = {x, y};
    win->touchHostStart = at;
    win->touchHostLast = at;
    win->touchHostStartAt = TimeNow();
    if (TouchHostHitHandle(win, at)) {
        win->touchHost = TouchHostKind::HandleDrag;
        TouchHostEmitDrag(win, TouchPhase::Started, at);
        return;
    }
    win->touchHost = TouchHostKind::Pending;
    PlatSetTimer(win, WindowTimerMs(win));
}

void WindowTouchPoll(Window* win, double now) {
    if (!win || win->touchHost != TouchHostKind::Pending) {
        return;
    }
    if (now - win->touchHostStartAt < kTouchLongPressS) {
        return;
    }
    win->touchHost = TouchHostKind::LongPress;
    PlatformInput in = InputLongPress(TouchPhase::Started, win->touchHostStart,
                                      win->touchHostLast);
    WindowDispatchInput(win, &in);
}

void WindowTouchMove(Window* win, float x, float y) {
    if (!win || win->touchHost == TouchHostKind::None) {
        return;
    }
    Point now = {x, y};
    WindowTouchPoll(win, TimeNow());
    if (win->touchHost == TouchHostKind::Pending) {
        if (TouchDist2(now, win->touchHostStart) <
            kTouchSlopPx * kTouchSlopPx) {
            win->touchHostLast = now;
            return;
        }
        bool horizontal = false;
        ScrollRect* bar = ScrollbarAt(&win->paint, win->touchHostStart.x,
                                      win->touchHostStart.y, &horizontal);
        if (bar && ScrollbarCovered(win->paint, *bar, win->touchHostStart.x,
                                    win->touchHostStart.y)) {
            bar = nullptr;
        }
        if (bar) {
            win->touchHost = TouchHostKind::BarDrag;
            TouchHostEmitDrag(win, TouchPhase::Started, win->touchHostStart);
            TouchHostEmitDrag(win, TouchPhase::Moved, now);
        } else if (SliderHitAt(win, win->touchHostStart)) {
            // slider.rs claims a drag that starts on its track, so the
            // finger moves the thumb instead of scrolling the page.
            win->touchHost = TouchHostKind::SliderDrag;
            TouchHostEmitDrag(win, TouchPhase::Started, win->touchHostStart);
            TouchHostEmitDrag(win, TouchPhase::Moved, now);
        } else {
            win->touchHost = TouchHostKind::Scroll;
            TouchHostEmitScroll(win, TouchPhase::Started, win->touchHostStart,
                                now);
        }
        win->touchHostLast = now;
        return;
    }
    if (win->touchHost == TouchHostKind::LongPress) {
        PlatformInput in =
            InputLongPress(TouchPhase::Moved, win->touchHostStart, now);
        WindowDispatchInput(win, &in);
    } else if (win->touchHost == TouchHostKind::Scroll) {
        TouchHostEmitScroll(win, TouchPhase::Moved, win->touchHostLast, now);
    } else if (TouchHostIsDrag(win->touchHost)) {
        TouchHostEmitDrag(win, TouchPhase::Moved, now);
    }
    win->touchHostLast = now;
}

// A finger the host classified as a gesture was spent on it: no tap's mouse
// press follows, so the "next press is a finger" note WindowTouchBegin left
// must not outlive it and mark a real mouse press as touch. A tap (still
// Pending at the end) keeps the note for the press the host sends next.
static void TouchHostFinish(Window* win) {
    if (win->touchHost != TouchHostKind::Pending) {
        win->touchPressPending = false;
    }
    TouchHostReset(win);
}

void WindowTouchEnd(Window* win, float x, float y) {
    if (!win || win->touchHost == TouchHostKind::None) {
        return;
    }
    Point now = {x, y};
    WindowTouchPoll(win, TimeNow());
    if (win->touchHost == TouchHostKind::LongPress) {
        PlatformInput in =
            InputLongPress(TouchPhase::Ended, win->touchHostStart, now);
        WindowDispatchInput(win, &in);
    } else if (win->touchHost == TouchHostKind::Scroll) {
        TouchHostEmitScroll(win, TouchPhase::Ended, win->touchHostLast, now);
    } else if (TouchHostIsDrag(win->touchHost)) {
        TouchHostEmitDrag(win, TouchPhase::Ended, now);
    }
    TouchHostFinish(win);
}

void WindowTouchCancel(Window* win) {
    if (!win || win->touchHost == TouchHostKind::None) {
        return;
    }
    Point now = win->touchHostLast;
    if (win->touchHost == TouchHostKind::LongPress) {
        PlatformInput in =
            InputLongPress(TouchPhase::Cancelled, win->touchHostStart, now);
        WindowDispatchInput(win, &in);
    } else if (win->touchHost == TouchHostKind::Scroll) {
        TouchHostEmitScroll(win, TouchPhase::Cancelled, now, now);
    } else if (TouchHostIsDrag(win->touchHost)) {
        TouchHostEmitDrag(win, TouchPhase::Cancelled, now);
    }
    TouchHostFinish(win);
}

// blink_cursor.rs: PAUSE_DELAY. The phase length is the theme policy.
static const int kBlinkPauseMs = 300;

struct BlinkRegistry {
    Vec<EntityId> ids;
};

static BlinkCursor* BlinkGet(App* app, EntityId handle) {
    return (BlinkCursor*)EntityGet(app, handle);
}

static BlinkRegistry* BlinkRegistryOf(App* app) {
    return AppGlobalGet<BlinkRegistry>(app);
}

static void BlinkRegister(App* app, EntityId id) {
    BlinkRegistry* reg = AppGlobalEnsure<BlinkRegistry>(app);
    if (!reg || !id.IsValid()) {
        return;
    }
    for (int i = 0; i < len(reg->ids); i++) {
        if (reg->ids[i] == id) {
            return;
        }
    }
    VecAppend(reg->ids, id);
}

static void BlinkUnregister(App* app, EntityId id) {
    BlinkRegistry* reg = BlinkRegistryOf(app);
    if (!reg) {
        return;
    }
    for (int i = 0; i < len(reg->ids); i++) {
        if (reg->ids[i] != id) {
            continue;
        }
        reg->ids[i] = reg->ids[len(reg->ids) - 1];
        reg->ids.len--;
        return;
    }
}

BlinkCursor::~BlinkCursor() {
    if (app) {
        BlinkUnregister(app, self);
    }
}

// The Listener a timer calls back through, bound to the cursor's own entity —
// which is what makes the timer die with it.
template <typename T, typename E>
static Listener BlinkListener(EntityId handle, void (*fn)(T*, Ctx*, const E*)) {
    Listener l;
    l.SetFn(fn);
    l.view = handle;
    return l;
}

static CursorBlink BlinkPolicyNow(App* app) {
    const BaseTheme* theme = BaseThemeGlobal(app);
    if (!theme) {
        return {};
    }
    return theme->cursorBlink.Normalized();
}

static bool BlinkPolicySame(CursorBlink a, CursorBlink b) {
    a = a.Normalized();
    b = b.Normalized();
    return a.intervalMs == b.intervalMs && a.idleTimeoutMs == b.idleTimeoutMs;
}

// Whole milliseconds. Deadlines are this integer divided by 1000, so four
// 100 ms timers land on the same instant as one 400 ms advance. Adding the
// binary fraction 0.1 four times does not.
static int64_t BlinkNowMs() {
    double ms = TimeNow() * 1000.0;
    if (ms <= 0) {
        return 0;
    }
    return (int64_t)(ms + 0.5);
}

static int BlinkElapsedMs(const BlinkCursor* b) {
    if (!b || b->lastActivityMs < 0) {
        return 0;
    }
    int64_t delta = BlinkNowMs() - b->lastActivityMs;
    if (delta <= 0) {
        return 0;
    }
    if (delta > 2000000000) {
        return 2000000000;
    }
    return (int)delta;
}

static void BlinkSetVisible(BlinkCursor* b, bool visible) {
    if (!b || b->visible == visible) {
        return;
    }
    b->visible = visible;
    if (b->win) {
        AppInvalidate(b->win);
    }
}

static void BlinkCancelTimer(BlinkCursor* b) {
    if (b->timer && b->win) {
        WindowCancelTimer(b->win, b->timer);
    }
    b->timer = 0;
}

// The caret follows its field to `win`. The timer it has armed belongs to
// the window it was armed on, so it is cancelled there before the move —
// cancelling after would ask the new window about a timer it never had.
static void BlinkMoveTo(BlinkCursor* b, Window* win) {
    if (b->win != win) {
        BlinkCancelTimer(b);
    }
    b->win = win;
}

// blink_cursor.rs blink_delay. False is None: steady, not running, or idle.
static bool BlinkDelay(const BlinkCursor* b, int* outMs) {
    if (!b || b->lastActivityMs < 0) {
        return false;
    }
    int interval = 0;
    if (!b->policy.Interval(&interval)) {
        return false;
    }
    int elapsed = BlinkElapsedMs(b);
    int delay = b->paused && elapsed < kBlinkPauseMs ? kBlinkPauseMs - elapsed
                                                     : interval;
    int idle = 0;
    if (b->policy.IdleTimeout(&idle)) {
        if (elapsed >= idle) {
            return false;
        }
        int remain = idle - elapsed;
        if (remain < delay) {
            delay = remain;
        }
    }
    if (delay < 1) {
        delay = 1;
    }
    if (outMs) {
        *outMs = delay;
    }
    return true;
}

static void BlinkSchedule(BlinkCursor* b);

void BlinkCursor::OnTick(BlinkCursor* self, Ctx* cx, const TickEvent*) {
    self->timer = 0;
    if (self->epoch != self->armedEpoch) {
        return;
    }
    int delay = 0;
    if (BlinkDelay(self, &delay)) {
        // The pause held the caret lit, so the first phase after it is dark.
        self->paused = false;
        BlinkSetVisible(self, !self->visible);
    }
    BlinkSchedule(self);
    (void)cx;
}

static void BlinkSchedule(BlinkCursor* b) {
    BlinkCancelTimer(b);
    int delay = 0;
    if (!BlinkDelay(b, &delay)) {
        // Steady, or the idle timeout has elapsed: the caret stays visible
        // and nothing is armed. "No timer" is not "hidden".
        b->paused = false;
        BlinkSetVisible(b, true);
        return;
    }
    if (!b->win) {
        return;
    }
    b->armedEpoch = b->epoch;
    b->timer = WindowSetTimeout(b->win, delay,
                                BlinkListener(b->self, &BlinkCursor::OnTick));
    // WindowSetTimeout deadlines chain the binary fraction. Pin this one to
    // the integer millisecond counted from the last activity.
    int64_t fireAt = b->lastActivityMs + BlinkElapsedMs(b) + delay;
    double due = (double)fireAt / 1000.0;
    for (int i = 0; i < len(b->win->timers); i++) {
        if (b->win->timers[i].id == b->timer) {
            b->win->timers[i].dueAt = due;
            break;
        }
    }
}

void BlinkRetarget(App* app, const CursorBlink& policy) {
    BlinkRegistry* reg = BlinkRegistryOf(app);
    if (!reg) {
        return;
    }
    CursorBlink next = policy.Normalized();
    for (int i = 0; i < len(reg->ids); i++) {
        BlinkCursor* b = BlinkGet(app, reg->ids[i]);
        if (!b || BlinkPolicySame(b->policy, next)) {
            continue;
        }
        b->policy = next;
        // A caret that is not running stores the policy and waits for start.
        if (b->lastActivityMs < 0) {
            continue;
        }
        b->epoch++;
        BlinkSetVisible(b, true);
        BlinkSchedule(b);
    }
}

void BlinkStart(App* app, Window* win, EntityId* handle) {
    if (!app || !win || !handle) {
        return;
    }
    if (!handle->IsValid()) {
        // cx.new(|cx| BlinkCursor::new(cx))
        BlinkCursor* created = new BlinkCursor();
        *handle =
            EntityNewRaw(app, created, nullptr, &EntityDropT<BlinkCursor>);
        if (!handle->IsValid()) {
            delete created;
            return;
        }
        created->app = app;
        created->self = *handle;
        created->win = win;
        created->policy = BlinkPolicyNow(app);
        BlinkRegister(app, *handle);
    }
    BlinkCursor* b = BlinkGet(app, *handle);
    if (!b) {
        return;
    }
    // blink_cursor.rs start: a focus calls this twice (InputState::focus,
    // then on_focus) and window activation calls it too. Every start drops
    // the pending timer and begins again from a visible caret, so the second
    // call does not hide the one that just appeared.
    BlinkMoveTo(b, win);
    b->epoch++;
    b->lastActivityMs = BlinkNowMs();
    b->paused = false;
    BlinkSetVisible(b, true);
    BlinkSchedule(b);
}

void BlinkStop(App* app, Window* win, EntityId* handle) {
    if (!app || !win || !handle || !handle->IsValid()) {
        return;
    }
    BlinkCursor* b = BlinkGet(app, *handle);
    if (!b) {
        return;
    }
    BlinkMoveTo(b, win);
    b->epoch++;
    b->lastActivityMs = -1;
    b->paused = false;
    BlinkCancelTimer(b);
    BlinkSetVisible(b, false);
}

void BlinkPause(App* app, Window* win, EntityId* handle) {
    if (!app || !win || !handle || !handle->IsValid()) {
        return;
    }
    BlinkCursor* b = BlinkGet(app, *handle);
    // Not running: a pause must not create a timer or a caret.
    if (!b || b->lastActivityMs < 0) {
        return;
    }
    BlinkMoveTo(b, win);
    b->epoch++;
    b->lastActivityMs = BlinkNowMs();
    b->paused = true;
    BlinkSetVisible(b, true);
    BlinkSchedule(b);
}

bool BlinkVisible(App* app, EntityId handle) {
    BlinkCursor* b = BlinkGet(app, handle);
    // Stopped is hidden. Steady and idle stay visible with no timer.
    return b && b->visible;
}

// How long an animating window waits between frames: one 60Hz frame, whether
// or not it is the active one, since `inactive_frame_interval` is unset.
static const double kAnimationFrameInterval = 0.016;
// The same for a window the display paces, which normally never waits this
// long: WindowFrameTick comes first.
static const double kDisplayPacedInterval = 0.1;

static bool WindowAnimates(const Window* win) {
    return win->anim || win->opts.anim || win->animFrame;
}

bool WindowWantsFrames(const Window* win) {
    return win && (WindowAnimates(win) || len(win->nextFrame) > 0);
}

double WindowFrameDue(const Window* win) {
    if (!WindowWantsFrames(win)) {
        return -1;
    }
    double last = std::max(win->lastDrawTime, win->lastFrameAt);
    return last + (win->displayPaced ? kDisplayPacedInterval
                                     : kAnimationFrameInterval);
}

int WindowSetDisplayPaced(Window* win, bool on, int ms) {
    if (win->displayPaced == on) {
        return ms;
    }
    win->displayPaced = on;
    return ms > 0 ? WindowTimerMs(win) : ms;
}

double DisplayGridNext(double now, double period) {
    if (!(period > 0)) {
        period = 1.0 / 60;
    }
    double next = (floor(now / period) + 1) * period;
    // That is the frame that just started, when the clock reads a hair before
    // it.
    return next - now < period * 0.1 ? next + period : next;
}

// on_next_frame callbacks. One asked for by a callback waits for the frame
// after this one.
static void WindowRunNextFrame(Window* win) {
    Vec<Listener> due = win->nextFrame;
    win->nextFrame.len = 0;
    for (int i = 0; i < len(due) && !win->closed; i++) {
        ListenerCall(win->app, win, due[i], nullptr);
    }
}

double TimerNextDue(double now, int ms, bool repeat) {
    double period = (double)ms / 1000.0;
    if (!repeat || ms < kTimerGridMinMs) {
        return now + period;
    }
    return (floor((now + period * 0.5) / period) + 1) * period;
}

static void WindowTick(Window* win, bool displayFrame) {
    if (!win) {
        return;
    }
    double now = TimeNow();
    WindowTouchPoll(win, now);

    if (win->scrollDragNotifyPending && win->scrollDragNotifyDue > 0 &&
        win->scrollDragNotifyDue <= now) {
        ScrollbarFlush(win, now);
    }

    // A snapshot of the count, so a timer armed by a handler runs next pass
    // rather than inside this one.
    int n = len(win->timers);
    win->timersTicking = true;
    for (int i = 0; i < n && i < len(win->timers); i++) {
        TimerSub& t = win->timers[i];
        // id 0: cancelled by an earlier handler in this pass.
        if (t.id == 0 || t.dueAt > now) {
            continue;
        }
        Listener l = t.l;
        int ms = t.ms;
        if (t.repeat) {
            t.dueAt = TimerNextDue(now, ms, true);
        } else {
            t.dueAt = 0; // swept below
        }
        TickEvent ev = {ms};
        ListenerCall(win->app, win, l, &ev);
    }
    win->timersTicking = false;

    // Drop the one-shots that fired, and any timer whose view is gone — the
    // lifetime Rust gets from Task being dropped with its entity.
    int keep = 0;
    for (int i = 0; i < len(win->timers); i++) {
        const TimerSub& t = win->timers[i];
        bool dead = t.id == 0 || t.dueAt <= 0 ||
                    (t.l.view.IsValid() && !EntityGet(win->app, t.l.view));
        if (dead) {
            continue;
        }
        win->timers[keep++] = win->timers[i];
    }
    win->timers.len = keep;

    // PlatSetTimer may wake before the requested deadline (on Windows this is
    // deliberate, to avoid missing a display interval). A resource timer can
    // also be sooner than the next animation frame. Neither is permission to
    // draw early; the remaining deadline is re-armed below.
    double frameDue = WindowFrameDue(win);
    bool frameStarts = frameDue >= 0 && (displayFrame || frameDue <= now);
    bool continuousAnimationDue = frameStarts && WindowAnimates(win);
    if (frameStarts) {
        win->lastFrameAt = now;
        WindowRunNextFrame(win);
    }
    if (continuousAnimationDue) {
        WindowSelectionAutoScrollTick(win);
    }
    bool sceneAnimationDue =
        win->sceneAnimationDeadline > 0 && win->sceneAnimationDeadline <= now;
    if (sceneAnimationDue) {
        win->sceneAnimationDeadline = 0;
        win->sceneAnimationPending = true;
    }
    if (sceneAnimationDue || continuousAnimationDue ||
        (win->animationDeadline > 0 && win->animationDeadline <= now)) {
        AppInvalidate(win);
    }
    PlatSetTimer(win, WindowTimerMs(win));
}

void WindowTimerTick(Window* win) {
    WindowTick(win, false);
}

void WindowFrameTick(Window* win) {
    WindowTick(win, true);
}

int WindowChromeHit(Window* win, float x, float y) {
    if (!win) {
        return 0;
    }
    int id = HitTest(&win->paint, x, y);
    // A scrollbar drawn over a drag area is hit before it, as its hitbox is
    // later in paint order than the area's in Rust.
    bool horizontal = false;
    if (id == ClickWinCaption && ScrollbarAt(&win->paint, x, y, &horizontal)) {
        return 0;
    }
    if (id == ClickWinMin || id == ClickWinMax || id == ClickWinClose ||
        id == ClickWinCaption) {
        return id;
    }
    return 0;
}

double WindowTimersDue(const Window* win) {
    double soonest = win->animationDeadline > 0 ? win->animationDeadline : -1;
    double sceneDeadline = win->sceneAnimationDeadline;
    if (sceneDeadline > 0 && (soonest < 0 || sceneDeadline < soonest))
        soonest = sceneDeadline;
    for (int i = 0; i < len(win->timers); i++) {
        double due = win->timers[i].dueAt;
        if (due > 0 && (soonest < 0 || due < soonest)) {
            soonest = due;
        }
    }
    if (win->scrollDragNotifyPending && win->scrollDragNotifyDue > 0 &&
        (soonest < 0 || win->scrollDragNotifyDue < soonest)) {
        soonest = win->scrollDragNotifyDue;
    }
    // A finger still undecided: the long press it may become is due at
    // the half second. Here rather than in WindowTimerMs alone, so the
    // test platform's clock sees the same deadline.
    if (win->touchHost == TouchHostKind::Pending) {
        double due = win->touchHostStartAt + kTouchLongPressS;
        if (soonest < 0 || due < soonest) {
            soonest = due;
        }
    }
    return soonest;
}

int WindowTimerMs(Window* win) {
    if (!win) {
        return 0;
    }
    // Milliseconds until the soonest thing that wants the window back, or 0
    // if nothing does.
    double now = TimeNow();
    double soonest = -1;
    if (WindowWantsFrames(win)) {
        // WindowOptions::inactive_frame_interval is unset: GPUI then paces
        // an inactive window's animation at the same 16 ms as an active
        // one's. The story app used to ask for 500 ms between inactive
        // frames, only to hold the FPS HUD's self-driven redraws to 2 FPS in
        // the background; the HUD no longer drives frames, and the setting
        // went with it (upstream b586fad3). This only paces continuing
        // animation frames. A demand-driven frame from input or Notify is
        // invalidated immediately, as upstream does; Windows can send wheel
        // input to an inactive hovered window.
        double target = WindowFrameDue(win);
        if (target < now) {
            target = now;
        }
        if (soonest < 0 || target < soonest) {
            soonest = target;
        }
    }
    // A fetch in flight used to be a reason to come back at 20 Hz and ask the
    // table whether it had landed yet. It reports itself now: the executor
    // posts AppFetchLanded when the worker finishes and that invalidates the
    // window, so an idle window with a picture on the way sleeps like any
    // other.
    double timersDue = WindowTimersDue(win);
    if (timersDue > 0 && (soonest < 0 || timersDue < soonest)) {
        soonest = timersDue;
    }
    if (soonest < 0) {
        return 0;
    }
    int ms = (int)lround((soonest - now) * 1000.0);
    return ms > 0 ? ms : 1;
}

// ─── lifecycle ────────────────────────────────────────────────────────────

Window* WindowAlloc(App* app, WinOpts opts) {
    if (!app) {
        return nullptr;
    }
    Window* win = new Window();
    win->app = app;
    win->opts = opts;
    win->opts.appId = {};
    win->opts.iconPng = {};
    win->paint.transparent = opts.transparent && PlatWindowCanBeTransparent();
    win->anim = opts.anim;
    // The factories and the font cache live on App; each window borrows them.
    win->paint.pa = app->paint;
    VecAppend(app->windows, win);
    return win;
}

bool AppAnyWindowOpen(App* app) {
    if (!app) {
        return false;
    }
    for (int i = 0; i < len(app->windows); i++) {
        if (app->windows[i]->plat) {
            return true;
        }
    }
    return false;
}

Window* AppFirstOpenWindow(App* app) {
    if (!app) {
        return nullptr;
    }
    for (int i = 0; i < len(app->windows); i++) {
        Window* w = app->windows[i];
        if (w && !w->closed) {
            return w;
        }
    }
    return nullptr;
}

// A field and the window it is focused in point at each other, and either one
// can be destroyed first. ~InputState clears the window's half; this clears
// the field's, so neither order leaves a dangling pointer.
//
// WindowClosed does it properly, through InputBlur, for a window the platform
// closes. This is the backstop for the paths that do not go through there:
// AppShutdown deletes its windows outright, and gets away with it today only
// because EntityDropAll happens to run first — which covers a field an entity
// owns and no other. A field that is a plain member of something the app
// holds, focused when the process comes down, would reach into the freed
// window from its own destructor.
//
// The `focusWin == this` test matters: a field that has since been focused in
// another window is still listed here, and its live registration is that
// other window's to clear, not ours.
static void ReapForget(Window* w);

// The windows whose paint.inputs has listed a field. A field can be painted in
// more than one window, so it does not know which lists hold it.
static Vec<Window*> gWindowsListingInputs;

void WindowListPaintedInput(Window* win, InputState* input) {
    if (!win->listsInputs) {
        win->listsInputs = true;
        VecAppend(gWindowsListingInputs, win);
    }
    VecAppend(win->paint.inputs, input);
}

void WindowsForgetInput(InputState* input) {
    for (Window* win : gWindowsListingInputs) {
        Vec<InputState*>& painted = win->paint.inputs;
        for (int i = len(painted) - 1; i >= 0; i--) {
            if (painted[i] == input) {
                VecRemoveAt(painted, i);
            }
        }
    }
}

Window::~Window() {
    if (listsInputs) {
        for (int i = len(gWindowsListingInputs) - 1; i >= 0; i--) {
            if (gWindowsListingInputs[i] == this) {
                VecRemoveAt(gWindowsListingInputs, i);
            }
        }
    }
    if (input && input->focusWin == this) {
        input->focusWin = nullptr;
        input->focused = false;
    }
    if (prevInput && prevInput->focusWin == this) {
        prevInput->focusWin = nullptr;
        prevInput->focused = false;
    }
    input = nullptr;
    prevInput = nullptr;
    scene::Free(&paint);
    ArenaDelete(dragPathStorage);
    StrFree(fileDropPaths);
    fileDropPaths = {};
    StrFree(fileDropText);
    fileDropText = {};
    StrFree(fileDropUrl);
    fileDropUrl = {};
    // A test that builds a Window by hand and deletes it never reaches the
    // teardown that frees these; a window that did, freed them already.
    LayoutRowCachesFree(this);
    WindowScrollFadeFree(this);
    if (closeReapPending) {
        ReapForget(this);
    }
}

// What a window holds for drawing: its frame arena and everything cached
// across frames. Idempotent, so a window released when it closed is
// released again by AppRelease harmlessly.
static void WindowReleaseResources(Window* w) {
    StrFree(w->driverTitle);
    w->driverTitle = {};
    if (w->frameArena) {
        ArenaDelete(w->frameArena);
        w->frameArena = nullptr;
    }
    TextMeasClear(&w->paint);
    LayoutCacheFree(w->layout);
    w->layout = nullptr;
    LayoutRowCachesFree(w);
    WindowSelectionFree(w);
    PaintTargetFree(&w->paint);
    VecReset(w->timers);
    VecReset(w->rendered);
    for (auto& identities : w->accessibilityIdentities) VecReset(identities);
    VecReset(w->paintedNativeSurfaces);
    VecReset(w->imageCacheStack);
    VecReset(w->plotAppearScopes);
    VecReset(w->debugViewRoots);
    VecReset(w->debugHoveredPaths);
    VecReset(w->scrollbarOccluded);
    WindowKeyedFree(w);
    WindowMotionFree(w);
    WindowScrollFadeFree(w);
}

// A closed window's resources, released once the close has unwound: on
// Windows WM_DESTROY arrives inside the click handler that closed it, with
// that window's element tree (in its frame arena) still on the stack. The
// Window itself stays in app->windows, small and inert, since platform code
// can still hold the pointer. The queue holds windows rather than the post
// holding one: a Window deleted first (AppRelease, a test's own) takes itself
// out in ~Window, so the post never reaches freed memory.
static Vec<Window*> gWindowsToReap;

static void ReapClosedWindows() {
    while (len(gWindowsToReap) > 0) {
        Window* w = gWindowsToReap[len(gWindowsToReap) - 1];
        gWindowsToReap.len--;
        w->closeReapPending = false;
        WindowReleaseResources(w);
    }
    VecReset(gWindowsToReap);
}

static void ReapForget(Window* w) {
    for (int i = 0; i < len(gWindowsToReap); i++) {
        if (gWindowsToReap[i] == w) {
            VecRemoveAt(gWindowsToReap, i);
            return;
        }
    }
}

static void DragOutWindowClosed(Window* win);

void WindowClosed(Window* win) {
    if (!win) {
        return;
    }
    // Before anything is torn down: the answers run listeners.
    PromptsWindowClosed(win);
    DragOutWindowClosed(win);
    if (win->app->onWindowClosed) {
        win->app->onWindowClosed(win->app->onWindowClosedData, win);
    }
    // A dialog gives its parent back; windows that named this one as their
    // parent no longer have one.
    WindowModalRelease(win);
    for (int i = 0; i < len(win->app->windows); i++) {
        Window* other = win->app->windows[i];
        if (other->opts.parent == win) {
            other->opts.parent = nullptr;
        }
        if (other->modalParent == win) {
            other->modalParent = nullptr;
        }
    }
    // The focused field outlives the window it was focused in — it belongs to
    // a view, and the app may still hold that view — so the two let go of
    // each other here rather than leaving a pointer either way.
    if (win->input) {
        InputBlur(win->input, win->app, win);
    }
    win->input = nullptr;
    win->prevInput = nullptr;
    // text_selection.rs drops a window's WindowSelectionState from its
    // registry when the window goes, clearing what it held; a participant in
    // another window keeps its own.
    WindowSelectionFree(win);
    // Rust's element state goes with its window, and with it every keyed
    // entity only the window's elements held: an open popover's state, the
    // dropdown's PopupMenu. Here the app owns those entities, so the window
    // lets them go by hand. Left alive, an open popover of a closed window
    // kept its deferred-popover registration, and every later right-click
    // menu stepped aside as if a popup were still showing (upstream
    // f180d29d, `open_without_dismiss_releases_the_menu`).
    for (int i = 0; i < len(win->keyed); i++) {
        if (win->keyed[i].entity.IsValid()) {
            EntityDrop(win->app, win->keyed[i].entity);
            win->keyed[i].entity = {};
        }
    }
    PaintTargetFree(&win->paint);
    win->plat = nullptr;
    win->running = false;
    // No OS window is active any more; a menu choice looking for the active
    // window must not land on this one.
    win->active = false;
    // A notify must not count this window as one that shows the entity, and
    // no timer of its fires again. len, not VecReset: a timer handler that
    // closed the window may be inside WindowTimerTick's walk.
    win->closed = true;
    win->rendered.len = 0;
    win->timers.len = 0;
    win->nextFrame.len = 0;
    if (!win->closeReapPending) {
        win->closeReapPending = true;
        if (len(gWindowsToReap) == 0) {
            ExecPost(MkFunc0Void(ReapClosedWindows));
        }
        VecAppend(gWindowsToReap, win);
    }
}

bool WindowShouldClose(Window* win) {
    return !win || !win->shouldClose ||
           win->shouldClose(win->shouldCloseData, win);
}

void WindowOnShouldClose(Window* win, WindowShouldCloseFn fn, void* data) {
    if (!win) {
        return;
    }
    win->shouldClose = fn;
    win->shouldCloseData = data;
}

// ─── window frame: the shared half ────────────────────────────────────────

// ng's (and SumatraPDF's) ShiftRectToWorkArea, which is what Windows does
// with a window restored onto a monitor that is not there any more.
ScreenBounds ScreenBoundsShiftInto(ScreenBounds r, ScreenBounds area,
                                   bool fully) {
    if (area.IsEmpty()) {
        return r;
    }
    int areaRight = area.x + area.w;
    int areaBottom = area.y + area.h;
    if (r.y + r.h <= area.y || (fully && r.y < area.y)) {
        r.y = area.y;
    } else if (r.y >= areaBottom || (fully && r.y + r.h > areaBottom)) {
        r.y = areaBottom - r.h;
    }
    if (r.x + r.w <= area.x || (fully && r.x < area.x)) {
        r.x = area.x;
    } else if (r.x >= areaRight || (fully && r.x + r.w > areaRight)) {
        r.x = areaRight - r.w;
    }
    return r;
}

ScreenBounds ScreenBoundsCentered(ScreenBounds size, ScreenBounds over) {
    return {over.x + (over.w - size.w) / 2, over.y + (over.h - size.h) / 2,
            size.w, size.h};
}

void WindowSetVisible(Window* win, bool visible, bool activate) {
    if (!win || !win->plat) {
        return;
    }
    if (visible) {
        WindowModalTake(win);
    } else {
        WindowModalRelease(win);
    }
    PlatWindowShow(win, visible, activate);
}

static bool WindowKeepsParent(const Window* win) {
    return win->opts.kind == WindowKind::Floating ||
           win->opts.kind == WindowKind::Dialog;
}

void WindowSetParent(Window* win, Window* parent) {
    if (!win || win->opts.parent == parent) {
        return;
    }
    // A shown dialog moves its hold to the new parent.
    bool held = win->modalParent != nullptr;
    WindowModalRelease(win);
    win->opts.parent = parent;
    if (win->plat && WindowKeepsParent(win)) {
        PlatWindowSetParent(win, parent);
    }
    if (held) {
        WindowModalTake(win);
    }
}

bool WindowIsEnabled(Window* win) {
    if (!win) {
        return false;
    }
    for (int i = 0; i < len(win->app->windows); i++) {
        if (win->app->windows[i]->modalParent == win) {
            return false;
        }
    }
    return true;
}

void WindowModalTake(Window* dlg) {
    if (!dlg || dlg->opts.kind != WindowKind::Dialog || dlg->modalParent) {
        return;
    }
    Window* parent = dlg->opts.parent;
    if (!parent || !parent->plat) {
        return;
    }
    dlg->modalParent = parent;
    PlatWindowSetModal(dlg, parent, true);
}

void WindowModalRelease(Window* dlg) {
    Window* parent = dlg ? dlg->modalParent : nullptr;
    if (!parent) {
        return;
    }
    dlg->modalParent = nullptr;
    // Another dialog still holds it.
    if (!WindowIsEnabled(parent) || !parent->plat) {
        return;
    }
    // Read before the parent is enabled: enabling it can move the activation.
    bool wasActive = dlg->plat && WindowIsActive(dlg);
    PlatWindowSetModal(dlg, parent, false);
    if (wasActive) {
        WindowActivateInApp(parent);
    }
}

void WindowOnBoundsChanged(Window* win, WindowBoundsFn fn, void* data) {
    if (!win) {
        return;
    }
    win->onBounds = fn;
    win->onBoundsData = data;
}

void WindowOnActivationChanged(Window* win, WindowActivationFn fn, void* data) {
    if (!win) {
        return;
    }
    win->onActivation = fn;
    win->onActivationData = data;
}

void AppOnWindowClosed(App* app, void (*fn)(void* data, Window* win),
                       void* data) {
    if (!app) {
        return;
    }
    app->onWindowClosed = fn;
    app->onWindowClosedData = data;
}

void WindowBoundsNotify(Window* win, WindowBoundsEvent ev) {
    if (win && win->onBounds) {
        win->onBounds(win->onBoundsData, win, ev);
    }
}

// A picture arrived. image.h answered nothing for it while it was on its way,
// so every window draws once more and asks the table again. Runs on the main
// thread: sys/http.cpp hands this to the executor as a fetch's completion.
static void AppFetchLanded(App* app) {
    if (!app) {
        return;
    }
    for (int i = 0; i < len(app->windows); i++) {
        AppInvalidate(app->windows[i]);
    }
}

// `platform` is false for the test platform's app (gpui/test_app.h), which
// has no OS window to initialise and nothing for a worker to wake.
static App* AppMake(bool platform) {
    App* app = new App();
    // Somewhere to read icons and images from, unless the caller has
    // already said. Without a root the icon set falls back to the
    // built-in strokes, which cover only part of it, so an app that
    // never mentioned assets drew nothing where the rest should be.
    // A caller that wants an example's own subfolder still asks for it,
    // and AssetsClear + AssetsAddRoot still replaces what this found.
    if (AssetsRootCount() == 0) {
        AssetsAddDefaultRoots(Str{});
    }
    app->paint = PaintAppNew();
    if (!app->paint) {
        delete app;
        return nullptr;
    }
    app->images = ImageStoreNew();
    if (platform && !PlatInit(app)) {
        ImageStoreFree(app->images);
        app->images = nullptr;
        PaintAppFree(app->paint);
        delete app;
        return nullptr;
    }
    // This thread is the one everything the UI owns is touched on, and the
    // platform loop is what a worker nudges to get a task looked at. GPUI
    // says the same thing by handing its foreground executor the platform
    // dispatcher at startup.
    ExecInit();
    app->ownsExecutor = true;
    // Without a platform loop there is nothing to wake, and the wake an
    // earlier app installed names an app that is gone.
    ExecSetWake(platform ? MkFunc0(PlatWake, app) : Func0{});
    HttpSetOnFetchDone(MkFunc0(AppFetchLanded, app));
    return app;
}

App* AppNew() {
    return AppMake(true);
}

App* AppNewHeadless() {
    return AppMake(false);
}

// Defined with AppOnShutdown below, and called from here.
static void AppRunShutdownFns();

static void AppRelease(App* app, bool platform) {
    if (!app) {
        return;
    }
    DriverStop(app);
    // Cancel queued image fetches and tell running ones to discard their
    // results while their App callback is still valid. Then stop the executor;
    // a request still inside the OS client owns only its job and static slot.
    ImageCacheClear();
    ExecShutdown();
    TaskCancelAll(); // the frames whose continuations ExecShutdown dropped
    // A fetch that lands from here on has no App to tell.
    HttpSetOnFetchDone(Func0{});
    EntityDropAll(app);
    for (int i = 0; i < len(app->windows); i++) {
        Window* w = app->windows[i];
        WindowReleaseResources(w);
        delete w;
    }
    VecReset(app->windows);
    ImageStoreFree(app->images);
    app->images = nullptr;
    LayoutScratchFree();
    StyleOverrideClearAll();
    AppMenuClear(app);
    AppRunShutdownFns();
    AppGlobalClear(app);
    VecReset(app->keystrokeInterceptors);
    PaintAppFree(app->paint);
    app->paint = nullptr;
    if (platform) {
        PlatShutdown(app);
    }
    delete app;
    DestroyTempArena();
}

void AppFree(App* app) {
    AppRelease(app, true);
}

void AppFreeHeadless(App* app) {
    AppRelease(app, false);
}

// window.request_animation_frame(). The flag is cleared as the next frame
// starts, so a caller that still has somewhere to go asks again while it
// renders, and one that has arrived stops.
// window.request_virtual_keyboard(). Desktop has no soft keyboard, and
// the Android host does not implement show_soft_keyboard yet, so the
// request is recorded and otherwise ignored.
void WindowRequestVirtualKeyboard(Window* win) {
    if (!win) {
        return;
    }
    win->virtualKeyboardRequests++;
}

void WindowRequestAnimationFrame(Window* win) {
    if (!win || win->animFrame) {
        return;
    }
    win->animFrame = true;
    // Nothing else may be keeping the window awake: arm the clock now, the
    // way AppRequestAnim does.
    PlatSetTimer(win, WindowTimerMs(win));
}

void WindowOnNextFrame(Window* win, Listener l) {
    if (!win || !l.IsValid()) {
        return;
    }
    VecAppend(win->nextFrame, l);
    PlatSetTimer(win, WindowTimerMs(win));
}

void WindowRequestAnimationFrameAt(Window* win, double deadline) {
    if (!win || !(deadline > 0) ||
        (win->animationDeadline > 0 && win->animationDeadline <= deadline)) {
        return;
    }
    win->animationDeadline = deadline;
    PlatSetTimer(win, WindowTimerMs(win));
}

void WindowRequestSceneAnimationFrameAt(Window* win, double deadline) {
    if (!win || !(deadline > 0) ||
        (win->sceneAnimationDeadline > 0 &&
         win->sceneAnimationDeadline <= deadline)) {
        return;
    }
    win->sceneAnimationDeadline = deadline;
    PlatSetTimer(win, WindowTimerMs(win));
}

float WindowRemSize(const Window* win) {
    return win && win->remSize > 0 ? win->remSize : 16.f;
}

void WindowSetRemSize(Window* win, float size) {
    if (!win || !(size > 0) || win->remSize == size) {
        return;
    }
    win->remSize = size;
    AppInvalidate(win);
}

void WindowTrackPaintedNativeSurface(Window* win, Listener onOmitted,
                                     Listener onMouseDown) {
    if (!win || !onOmitted.IsValid()) return;
    Window::PaintedNativeSurface current{onOmitted, onMouseDown, win->frameSeq};
    for (auto& surface : win->paintedNativeSurfaces) {
        if (surface.onOmitted.view == onOmitted.view) {
            surface = current;
            return;
        }
    }
    VecAppend(win->paintedNativeSurfaces, current);
}

void WindowRequestAutoscroll(Window* win, Bounds bounds) {
    if (win) {
        win->hasAutoscroll = true;
        win->autoscroll = bounds;
    }
}

bool WindowTakeAutoscroll(Window* win, Bounds* out) {
    if (!win || !win->hasAutoscroll) {
        return false;
    }
    win->hasAutoscroll = false;
    if (out) {
        *out = win->autoscroll;
    }
    return true;
}

// The teardowns src/base and src/ui have registered, in the order they came.
static const int kMaxShutdownFns = 16;
static void (*gShutdownFns[kMaxShutdownFns])() = {};
static int gShutdownFnN = 0;

void AppOnShutdown(void (*fn)()) {
    if (!fn || gShutdownFnN >= kMaxShutdownFns) {
        return;
    }
    for (int i = 0; i < gShutdownFnN; i++) {
        if (gShutdownFns[i] == fn) {
            return;
        }
    }
    gShutdownFns[gShutdownFnN++] = fn;
}

static void AppRunShutdownFns() {
    for (int i = 0; i < gShutdownFnN; i++) {
        gShutdownFns[i]();
    }
    gShutdownFnN = 0;
}

void AppRefreshWindows(App* app) {
    if (!app) {
        return;
    }
    for (int i = 0; i < len(app->windows); i++) {
        AppInvalidate(app->windows[i]);
    }
}

void AppSetHostThemeHandler(App* app, void (*handler)(App*, bool dark)) {
    if (app) {
        app->hostThemeHandler = handler;
    }
}

void AppHostSetTheme(App* app, bool dark) {
    if (app && app->hostThemeHandler) {
        app->hostThemeHandler(app, dark);
    }
}

void AppOnOpenUrls(App* app, OpenUrlsFn fn) {
    if (app) {
        app->onOpenUrls = fn;
    }
}

void AppOpenUrls(App* app, const Str* urls, int n) {
    if (app && app->onOpenUrls && n > 0) {
        app->onOpenUrls(app, urls, n);
    }
}

void AppRequestAnim(Window* win, bool on) {
    if (!win) {
        return;
    }
    win->anim = on;
    win->opts.anim = on;
    // WindowTimerMs answers 0 when nothing is left wanting the window back.
    PlatSetTimer(win, WindowTimerMs(win));
}

// ─── runtime command line ────────────────────────────────────────────────

static bool gGeomAsked = false;
static int gGeom[4] = {0, 0, 0, 0};

// "12,-3,960,921" -> four ints. Anything else leaves the request unset rather
// than opening a window somewhere surprising.
static bool ParseGeom(Str value, int out[4]) {
    int at = 0;
    for (int i = 0; i < 4; i++) {
        if (i > 0) {
            if (at >= len(value) || value.s[at] != ',') {
                return false;
            }
            at++;
        }
        bool neg = false;
        if (at < len(value) && value.s[at] == '-') {
            neg = true;
            at++;
        }
        int digits = 0;
        int v = 0;
        while (at < len(value) && value.s[at] >= '0' && value.s[at] <= '9') {
            v = v * 10 + (value.s[at] - '0');
            at++;
            digits++;
            if (digits > 6) {
                return false;
            }
        }
        if (digits == 0) {
            return false;
        }
        out[i] = neg ? -v : v;
    }
    return at == len(value) && out[2] > 0 && out[3] > 0;
}

bool WindowGeomRequested(int* x, int* y, int* w, int* h) {
    if (!gGeomAsked) {
        return false;
    }
    *x = gGeom[0];
    *y = gGeom[1];
    *w = gGeom[2];
    *h = gGeom[3];
    return true;
}

// -gpui-inspector: open the inspector on the first frame. The panel is
// otherwise only reachable through ctrl-shift-i, which a screenshot harness
// cannot send — it reads the real keyboard state.
static bool gInspectorAsked = false;

int GpuiTakeRuntimeArgs(int argc, char** argv) {
    Str geomPrefix = StrL("-gpui-window=");
    int keep = 0;
    for (int i = 0; i < argc; i++) {
        Str argument = Str(argv[i]);
        if (i > 0 && argument && SceneTakeArg(argument)) {
            continue;
        }
        if (i > 0 && argument && LayoutReuseTakeArg(argument)) {
            continue;
        }
        if (i > 0 && StrEq(argument, StrL("-gpui-inspector"))) {
            gInspectorAsked = true;
            continue;
        }
        if (i > 0 && StrStartsWith(argument, geomPrefix)) {
            int g[4];
            if (ParseGeom(Str(argument.s + len(geomPrefix),
                              len(argument) - len(geomPrefix)),
                          g)) {
                gGeomAsked = true;
                for (int k = 0; k < 4; k++) {
                    gGeom[k] = g[k];
                }
            }
            continue;
        }
        argv[keep++] = argv[i];
    }
    for (int i = keep; i <= argc; i++) {
        argv[i] = nullptr;
    }
    return keep;
}

// crates/story/src/lib.rs create_new_window_with_size: a window never asks
// for more than 85% of the display, however big the caller's default is.
void WindowClampToDisplay(int* dipW, int* dipH, int screenW, int screenH) {
    if (screenW > 0 && *dipW > (int)((float)screenW * 0.85f)) {
        *dipW = (int)((float)screenW * 0.85f);
    }
    if (screenH > 0 && *dipH > (int)((float)screenH * 0.85f)) {
        *dipH = (int)((float)screenH * 0.85f);
    }
}

Window* WindowOpenView(App* app, Str title, int dipW, int dipH, EntityId root,
                       WinOpts opts) {
    DriverPrepareWindow(&dipW, &dipH, &opts);
    Window* win = WindowOpen(app, title, dipW, dipH, opts);
    if (win) {
        win->root = root;
        DriverWindowReady(win, title, dipW, dipH);
        if (gInspectorAsked) {
            WindowToggleInspector(win);
        }
        AppInvalidate(win);
    }
    return win;
}

int AppRunView(Str title, int dipW, int dipH, EntityId root, App* app,
               WinOpts opts) {
    if (!WindowOpenView(app, title, dipW, dipH, root, opts)) {
        return 1;
    }
    int rc = AppRun(app);
    AppFree(app);
    return rc;
}

void AppClose(Window* win) {
    if (WindowShouldClose(win)) {
        AppQuit(win);
    }
}

void AppQuitAll(App* app) {
    if (!app) {
        return;
    }
    // Closing a window takes it out of the list, so the list is copied first
    // and each entry checked against what is left — a window that closed
    // another one on its way out is not visited twice.
    Vec<Window*> windows;
    for (int i = 0; i < len(app->windows); i++) {
        VecAppend(windows, app->windows[i]);
    }
    for (int i = 0; i < len(windows); i++) {
        Window* win = windows[i];
        bool live = false;
        for (int j = 0; j < len(app->windows); j++) {
            live = live || app->windows[j] == win;
        }
        if (live) {
            AppQuit(win);
        }
    }
    VecReset(windows);
}

bool AppIsMaximized(Window* win) {
    return win && win->maximized;
}

bool AppIsMinimized(Window* win) {
    return win && win->minimized;
}

void WindowSetCursorVisible(Window* win, bool visible) {
    if (!win || win->cursorHidden == !visible) {
        return;
    }
    win->cursorHidden = !visible;
    PlatSetCursor(win, win->cursor);
}

CursorImage* CursorImageNew(App* app, const uint8_t* rgba, int w, int h,
                            int hotX, int hotY) {
    if (!app || !rgba || w <= 0 || h <= 0) {
        return nullptr;
    }
    size_t size = (size_t)w * (size_t)h * 4;
    CursorImage* img = new CursorImage();
    img->app = app;
    img->rgba = (uint8_t*)malloc(size);
    if (!img->rgba) {
        delete img;
        return nullptr;
    }
    memcpy(img->rgba, rgba, size);
    img->w = w;
    img->h = h;
    img->hotX = std::max(0, std::min(hotX, w - 1));
    img->hotY = std::max(0, std::min(hotY, h - 1));
    return img;
}

// No window may keep showing or hit-testing a freed image: each one showing
// it goes back to its CursorKind before the OS cursor is destroyed.
void CursorImageFree(CursorImage* img) {
    if (!img) {
        return;
    }
    App* app = img->app;
    for (int i = 0; i < len(app->windows); i++) {
        Window* win = app->windows[i];
        for (int j = 0; j < len(win->paint.hits); j++) {
            if (win->paint.hits[j].cursorImage == img) {
                win->paint.hits[j].cursorImage = nullptr;
            }
        }
        if (win->cursorImage == img) {
            win->cursorImage = nullptr;
            PlatSetCursor(win, win->cursor);
        }
    }
    if (img->plat && img->platFree) {
        img->platFree(img->plat);
    }
    free(img->rgba);
    delete img;
}

// ─── the application menu bar ──────────────────────────────────────────────
//
// cx.set_menus(): the menus turned into what the platform takes, and the
// table that turns the id a chosen row reports back into its action. GPUI
// keeps a `Vec<OwnedMenuItem>` for the same reason — the OS answers with a
// number, and something has to remember what the number meant.

struct AppMenuBinding {
    uint32_t action = 0;
    int64_t arg = 0;
};

struct AppMenuState {
    Arena* arena = nullptr;
    Vec<AppMenuBinding> rows;

    ~AppMenuState() {
        VecReset(rows);
        if (arena) {
            ArenaDelete(arena);
        }
    }
};

// Whose menus these are, so a row chosen later can be dispatched into it.
// An OS application menu is process-wide even when the model behind it is an
// App global; this is only the currently installed platform target.
static App* gAppMenuApp = nullptr;

// The rows as the platform takes them, numbering every row that can be
// chosen in preorder — the same rule NativeMenu::Show numbers by, so the two
// halves agree without either spelling the order out to the other.
static PlatMenuItem* AppMenuToPlat(AppMenuState* state, Arena* a,
                                   const MenuRow* rows, int n) {
    if (!rows || n <= 0) {
        return nullptr;
    }
    auto* out = (PlatMenuItem*)a->Push((uint64_t)n * sizeof(PlatMenuItem),
                                       alignof(PlatMenuItem), true);
    for (int i = 0; i < n; i++) {
        const MenuRow& r = rows[i];
        PlatMenuItem& p = out[i];
        if (r.role != MenuRole::None) {
            p.role = r.role;
            p.label = StrDup(a, r.label).s;
            continue;
        }
        if (r.separator || len(r.label) <= 0) {
            p.separator = true;
            continue;
        }
        p.label = StrDup(a, r.label).s;
        p.disabled = r.disabled;
        p.checked = r.checked;
        if (r.submenu && r.submenuN > 0) {
            p.submenu = AppMenuToPlat(state, a, r.submenu, r.submenuN);
            p.submenuN = r.submenuN;
            continue;
        }
        // The shortcut beside the label. A row may name it; otherwise it is
        // the binding of this action and argument. The menu bar matches the
        // chord itself, and what it fires is the row. A disabled row shows
        // it too, greyed, as a Mac menu does.
        KeyChord chord = {};
        bool haveKey = false;
        if (r.stroke && r.stroke[0]) {
            haveKey = KeyChordParse(Str(r.stroke), &chord);
        }
        if (!haveKey && r.action) {
            haveKey = KeymapAnyBindingForActionArg(r.action, r.arg, &chord);
        }
        if (haveKey) {
            Str key = KeyName(chord.vk);
            if (len(key) > 0) {
                p.key = StrDup(a, key).s;
                p.keyMods.control = chord.ctrl;
                p.keyMods.alt = chord.alt;
                p.keyMods.shift = chord.shift;
                p.keyMods.platform = chord.platform;
                p.keyMods.function = chord.function;
            }
        }
        // A row that cannot be chosen is not numbered, so it cannot be
        // reported either — which is what leaving its id at zero says.
        if (r.disabled) {
            continue;
        }
        VecAppend(state->rows, AppMenuBinding{r.action, r.arg});
        p.id = len(state->rows);
    }
    return out;
}

bool AppHasMenuBar() {
    return PlatHasAppMenu();
}

static bool gAppActivates = true;

void AppSetActivates(bool activates) {
    gAppActivates = activates;
}

bool AppActivates() {
    return gAppActivates;
}

void AppSetOsFullScreenMenuItem(bool shown) {
    PlatSetOsFullScreenMenuItem(shown);
}

void AppSetMenus(App* app, const MenuDef* menus, int n) {
    if (!app) {
        return;
    }
    AppMenuState* state = AppGlobalEnsure<AppMenuState>(app);
    if (!state) {
        return;
    }
    if (!state->arena) {
        state->arena = ArenaNew();
    }
    if (!state->arena) {
        return;
    }
    gAppMenuApp = app;
    VecReset(state->rows);
    state->arena->Reset();
    if (!menus || n <= 0) {
        PlatSetAppMenu(app, nullptr, 0);
        return;
    }
    Arena* a = state->arena;
    auto* bar = (PlatMenuItem*)a->Push((uint64_t)n * sizeof(PlatMenuItem),
                                       alignof(PlatMenuItem), true);
    for (int i = 0; i < n; i++) {
        bar[i].label = StrDup(a, menus[i].name).s;
        bar[i].submenu = AppMenuToPlat(state, a, menus[i].items, menus[i].n);
        bar[i].submenuN = menus[i].n;
        bar[i].disabled = menus[i].disabled;
    }
    // The table is built whether or not anything shows it: a platform with no
    // menu bar still has the rows, and the numbering is what the tests read.
    PlatSetAppMenu(app, bar, n);
}

bool AppMenuRowForId(int id, uint32_t* action, int64_t* arg) {
    return AppMenuRowForId(gAppMenuApp, id, action, arg);
}

bool AppMenuRowForId(const App* app, int id, uint32_t* action, int64_t* arg) {
    AppMenuState* state = AppGlobalGet<AppMenuState>(app);
    if (!state || id <= 0 || id > len(state->rows)) {
        return false;
    }
    if (action) {
        *action = state->rows[id - 1].action;
    }
    if (arg) {
        *arg = state->rows[id - 1].arg;
    }
    return true;
}

void AppSetMenuBarVisible(bool visible) {
    PlatSetMenuBarVisible(visible);
}

void AppMenuClear(App* app) {
    if (!app) {
        return;
    }
    if (gAppMenuApp == app) {
        PlatSetAppMenu(app, nullptr, 0);
        gAppMenuApp = nullptr;
    }
    AppGlobalRemove<AppMenuState>(app);
}

static Window* AppMenuWindow() {
    if (!gAppMenuApp) return nullptr;
    for (int i = 0; i < len(gAppMenuApp->windows); i++) {
        Window* w = gAppMenuApp->windows[i];
        if (w && w->active) {
            return w;
        }
    }
    return AppFirstOpenWindow(gAppMenuApp);
}

bool AppMenuActionAvailable(int id) {
    uint32_t action = 0;
    return AppMenuRowForId(id, &action, nullptr) &&
           WindowIsActionAvailable(AppMenuWindow(), action);
}

void AppMenuChosen(int id) {
    uint32_t action = 0;
    int64_t arg = 0;
    Window* win = AppMenuWindow();
    if (!win || !AppMenuRowForId(id, &action, &arg) || !action) {
        return;
    }
    WindowDispatchAction(win, action, arg);
    // The choice arrives between frames, so nothing else would repaint what
    // the handler changed.
    AppInvalidate(win);
}

float WheelNotchPixels(const App* app) {
    return kWheelScrollLines * RuntimeStyleNow(app).fontSize * kLineHeight;
}

// Webview snapshots arrive after the call returns, so any webview means the
// PNG is still pending.
TempStr WindowCaptureOkTemp(int pxW, int pxH, float scale, int windows,
                            int webviews) {
    return fmt("OK w=%d h=%d scale=%g windows=%d webviews=%d pending=%d", pxW,
               pxH, (double)scale, windows, webviews, webviews > 0 ? 1 : 0);
}

// ─── prompts (window/prompts.rs, Window::prompt) ────────────────────────────

PromptButton PromptButton::From(Str value) {
    if (StrEqI(value, StrL("ok"))) {
        return Ok(StrL("OK"));
    }
    if (StrEqI(value, StrL("cancel"))) {
        return Cancel(StrL("Cancel"));
    }
    return New(value);
}

static void PromptRequestFree(PromptRequest* req) {
    if (!req) {
        return;
    }
    StrFree(req->message);
    StrFree(req->detail);
    StrFree(req->opts.title);
    for (int i = 0; i < req->n; i++) {
        StrFree(req->answers[i].label);
    }
    delete[] req->answers;
    delete req;
}

// The listener hears once: from the button, or -1 from the window's close.
static void PromptAnswer(PromptRequest* req, int ix) {
    if (req->answered) {
        return;
    }
    req->answered = true;
    bool live = false;
    for (int i = 0; req->app && i < len(req->app->windows); i++) {
        live = live || req->app->windows[i] == req->win;
    }
    if (!live) {
        return;
    }
    PromptResponse resp;
    resp.ix = ix >= 0 && ix < req->n ? ix : -1;
    ListenerCall(req->app, req->win, req->onAnswer, &resp);
    if (req->win->running) {
        AppInvalidate(req->win);
    }
}

static void PromptForget(PromptRequest* req) {
    Window* win = req->win;
    for (int i = 0; win && i < len(win->nativePrompts); i++) {
        if (win->nativePrompts[i] == req) {
            VecRemoveAt(win->nativePrompts, i);
            break;
        }
    }
}

void PromptFinish(PromptRequest* req, int ix) {
    if (!req) {
        return;
    }
    PromptForget(req);
    PromptAnswer(req, ix);
    PromptRequestFree(req);
}

// FallbackPromptRenderer: drawn over the window when the platform has no
// dialog of its own. Owns its request until a button answers it.
struct FallbackPrompt {
    PromptRequest* req = nullptr;
    FocusHandle focus = {};
    FocusHandle previousFocus = {};

    ~FallbackPrompt() { PromptRequestFree(req); }

    static El* Render(FallbackPrompt* self, Ctx* cx);
    static void OnPick(FallbackPrompt* self, Ctx* cx, const ClickEvent*,
                       int64_t ix);
};

// opaque_grey(0.5, 0.6) behind the prompt, opaque_grey(0.2, 0.5) button
// borders, white() surface; Rust's default text color is black.
static const Rgba kPromptBackdrop = {128, 128, 128, 153};
static const Rgba kPromptButtonBorder = {51, 51, 51, 128};
static const Rgba kPromptSurface = {255, 255, 255, 255};
static const Rgba kPromptText = {0, 0, 0, 255};

El* FallbackPrompt::Render(FallbackPrompt* self, Ctx* cx) {
    PromptRequest* req = self->req;
    if (!req) {
        return nullptr;
    }
    Arena* a = cx->a;
    // text_sm, w_72, p_3, rounded_lg, mb_2, mt_1, rounded_xs in rems
    float rem = WindowRemSize(cx->win);
    float textSm = rem * 0.875f;

    El* prompt = Div(a)
                     ->TrackFocus(self->focus)
                     ->W(rem * 18)
                     ->Bg(kPromptSurface)
                     ->Radius(rem * 0.5f)
                     ->Pad(rem * 0.75f)
                     ->Fg(kPromptText)
                     ->FlexCol();
    prompt->Child(Div(a)->FlexRow()->JustifyAround()->Child(
        TextEl(a, req->message)->Wrap()));
    if (len(req->detail) > 0) {
        prompt
            ->Child(Div(a)
                        ->FlexRow()
                        ->JustifyAround()
                        ->MarginB(rem * 0.5f)
                        ->Child(TextEl(a, req->detail)->Font(textSm)->Wrap()));
    }
    for (int i = 0; i < req->n; i++) {
        prompt->Child(
            Div(a)
                ->FlexRow()
                ->JustifyAround()
                ->Border(1, kPromptButtonBorder)
                ->MarginT(rem * 0.25f)
                ->Radius(rem * 0.125f)
                ->Cursor(CursorKind::Pointer)
                ->Click(i + 1)
                ->OnClick(Listen(cx, &FallbackPrompt::OnPick, i))
                ->Child(TextEl(a, req->answers[i].label)->Font(textSm)));
    }

    WinSize sz = WindowSize(cx->win);
    El* centered =
        Div(a)->Absolute()->Inset0()->FlexCol()->JustifyAround()->Child(
            Div(a)->FlexRow()->JustifyAround()->Child(prompt));
    return Div(a)
        ->Fixed()
        ->Top(0)
        ->Left(0)
        ->W(sz.dipW)
        ->H(sz.dipH)
        ->DeferredLayer(kPaintLayerTooltip)
        ->Child(Div(a)->Absolute()->Inset0()->Bg(kPromptBackdrop))
        ->Child(centered);
}

void FallbackPrompt::OnPick(FallbackPrompt* self, Ctx* cx, const ClickEvent*,
                            int64_t ix) {
    Window* win = cx->win;
    PromptRequest* req = self->req;
    FocusHandle previous = self->previousFocus;
    self->req = nullptr;
    // window.prompt.take(); the view goes with it
    if (win && win->prompt == cx->self) {
        win->prompt = {};
    }
    EntityDrop(cx->app, cx->self);
    if (win) {
        FocusHandleRestore(win, previous);
        AppInvalidate(win);
    }
    PromptFinish(req, (int)ix);
}

static void PromptShowFallback(Window* win, PromptRequest* req) {
    // A newer prompt drops the one before it, and its receiver is canceled.
    if (FallbackPrompt* old =
            (FallbackPrompt*)EntityGet(win->app, win->prompt)) {
        PromptRequest* oldReq = old->req;
        old->req = nullptr;
        EntityDrop(win->app, win->prompt);
        win->prompt = {};
        PromptFinish(oldReq, -1);
    }
    Entity<FallbackPrompt> view = EntityNew<FallbackPrompt>(win->app);
    FallbackPrompt* p = view.Get(win->app);
    p->req = req;
    p->focus = FocusHandleNew(win->app);
    p->previousFocus = WindowFocused(win);
    win->prompt = view.id;
    FocusHandleFocus(win, p->focus);
    AppInvalidate(win);
}

void WindowPrompt(Window* win, PromptLevel level, Str message, Str detail,
                  const PromptButton* answers, int n, Listener onAnswer,
                  const PromptOptions* opts) {
    if (!win || !win->app) {
        return;
    }
    auto* req = new PromptRequest();
    req->app = win->app;
    req->win = win;
    req->onAnswer = onAnswer;
    req->level = level;
    req->message = StrDup(message);
    req->detail = len(detail) > 0 ? StrDup(detail) : Str{};
    req->n = n > 0 ? n : 0;
    req->answers = new PromptButton[req->n > 0 ? req->n : 1];
    for (int i = 0; i < req->n; i++) {
        req->answers[i].kind = answers[i].kind;
        req->answers[i].label = StrDup(answers[i].label);
    }
    if (opts) {
        req->opts = *opts;
        req->opts.title = len(opts->title) > 0 ? StrDup(opts->title) : Str{};
    }

    // PromptBuilder::Default asks the platform first; Custom always draws.
    if (!win->app->fallbackPrompts) {
        if (TestPlatformPrompt(req) || PlatWindowPrompt(win, req)) {
            VecAppend(win->nativePrompts, req);
            return;
        }
    }
    PromptShowFallback(win, req);
}

void PromptsWindowClosed(Window* win) {
    if (!win || !win->app) {
        return;
    }
    if (FallbackPrompt* p = (FallbackPrompt*)EntityGet(win->app, win->prompt)) {
        PromptRequest* req = p->req;
        p->req = nullptr;
        EntityDrop(win->app, win->prompt);
        win->prompt = {};
        PromptFinish(req, -1);
    }
    // The platform frees each one when its dialog comes down; by then it
    // has answered and is no longer this window's.
    while (len(win->nativePrompts) > 0) {
        PromptRequest* req = win->nativePrompts[len(win->nativePrompts) - 1];
        VecRemoveAt(win->nativePrompts, len(win->nativePrompts) - 1);
        PromptAnswer(req, -1);
        req->win = nullptr;
        PlatPromptAbort(win, req);
    }
}

bool WindowHasActivePrompt(const Window* win) {
    return win && win->prompt.IsValid();
}

void AppSetFallbackPrompts(App* app, bool always) {
    if (app) {
        app->fallbackPrompts = always;
    }
}

// ─── path prompts ───────────────────────────────────────────────────────────

bool PathPatternExts(Str patterns, Vec<Str>* exts) {
    int start = len(exts);
    int n = len(patterns);
    for (int i = 0; i <= n;) {
        int end = i;
        while (end < n && patterns.s[end] != ';') {
            end++;
        }
        Str pat = StrTrimAscii(Str(patterns.s + i, end - i));
        i = end + 1;
        if (StrEq(pat, "*") || StrEq(pat, "*.*")) {
            VecResize(*exts, start);
            return false;
        }
        if (len(pat) > 2 && StrStartsWith(pat, "*.")) {
            VecAppend(*exts, Str(pat.s + 2, len(pat) - 2));
        }
    }
    return true;
}

// The file name part: after the last '/' (or '\\', a Windows path).
Str PathFileName(Str path) {
    int i = len(path);
    while (i > 0 && path.s[i - 1] != '/' && path.s[i - 1] != '\\') {
        i--;
    }
    return Str(path.s + i, len(path) - i);
}

TempStr PathWithDefaultExtTemp(Str path, Str ext) {
    if (len(ext) > 0 && ext.s[0] == '.') {
        ext = Str(ext.s + 1, len(ext) - 1);
    }
    Str name = PathFileName(path);
    // a leading dot is a hidden file's name, not an extension
    bool hasExt =
        len(name) > 1 && StrFind(Str(name.s + 1, len(name) - 1), ".") >= 0;
    if (len(ext) == 0 || len(name) == 0 || hasExt) {
        return StrDupTemp(path);
    }
    return fmt("%s.%s", path, ext);
}

TempStr PathDropRepeatedExtTemp(Str path) {
    Str name = PathFileName(path);
    int dots[2] = {};
    int n = 0;
    for (int i = 0; i < len(name); i++) {
        if (name.s[i] != '.') {
            continue;
        }
        if (n == 2) {
            return StrDupTemp(path);
        }
        dots[n++] = i;
    }
    if (n != 2) {
        return StrDupTemp(path);
    }
    Str second(name.s + dots[0] + 1, dots[1] - dots[0] - 1);
    Str third(name.s + dots[1] + 1, len(name) - dots[1] - 1);
    if (!StrStartsWith(second, third)) {
        return StrDupTemp(path);
    }
    return StrDupTemp(Str(path.s, len(path) - len(third) - 1));
}

} // namespace gpui

// ─── drag out of the window (no Rust twin) ──────────────────────────────────

namespace gpui {

int DragOutFormats(const DragOutData& data, DragOutFormat* out) {
    int n = 0;
    if (len(data.text) > 0) {
        out[n++] = DragOutFormat::Text;
    }
    if (len(data.paths) > 0) {
        out[n++] = DragOutFormat::Paths;
    }
    if (data.imageBytes && data.imageBytesLen > 0) {
        out[n++] = DragOutFormat::ImageFile;
    }
    return n;
}

Str DragOutImageName(const DragOutData& data) {
    return len(data.imageName) > 0 ? data.imageName : StrL("image.png");
}

// The image as it is when it fits, else scaled down to the longest edge.
DragOutPreview DragOutPreviewSize(const DragOutData& data, int imgW, int imgH,
                                  float scale) {
    DragOutPreview p;
    int maxEdge = (int)lroundf(data.previewMaxEdge * (scale > 0 ? scale : 1));
    // Smaller than this is a speck, not a preview.
    const int kMinPreviewEdge = 16;
    if (maxEdge < kMinPreviewEdge || imgW <= 0 || imgH <= 0) {
        return p;
    }
    p.w = imgW;
    p.h = imgH;
    int longest = std::max(imgW, imgH);
    if (longest > maxEdge) {
        p.w = std::max(1, (int)((int64_t)imgW * maxEdge / longest));
        p.h = std::max(1, (int)((int64_t)imgH * maxEdge / longest));
    }
    float hx = ClampF(data.previewHotX, 0, 1);
    float hy = ClampF(data.previewHotY, 0, 1);
    p.hotX = std::min(p.w - 1, (int)((float)p.w * hx));
    p.hotY = std::min(p.h - 1, (int)((float)p.h * hy));
    return p;
}

void DragOutPreviewFrame(uint8_t* px, int w, int h, int stride) {
    // A dark grey frame keeps a light image visible over a light window.
    const uint8_t kBorder = 60;
    for (int y = 0; y < h; y++) {
        uint8_t* row = px + (size_t)y * (size_t)stride;
        for (int x = 0; x < w; x++) {
            uint8_t* c = row + (size_t)x * 4;
            bool edge = x == 0 || y == 0 || x == w - 1 || y == h - 1;
            if (edge) {
                c[0] = c[1] = c[2] = kBorder;
                c[3] = 255;
                continue;
            }
            // premultiplied over white: c + (255 - a)
            int under = 255 - c[3];
            c[0] = (uint8_t)std::min(255, c[0] + under);
            c[1] = (uint8_t)std::min(255, c[1] + under);
            c[2] = (uint8_t)std::min(255, c[2] + under);
            c[3] = 255;
        }
    }
}

static void DragOutRequestFree(DragOutRequest* req) {
    StrFree(req->data.text);
    StrFree(req->data.paths);
    StrFree(req->data.imageName);
    delete[] req->data.imageBytes;
    delete req;
}

static void DragOutEnd(App* app, Window* win, Listener onEnd,
                       DragOutResult result) {
    DragOutEndEvent ev;
    ev.result = result;
    if (onEnd.IsValid()) {
        ListenerCall(app, win, onEnd, &ev);
    }
}

void DragOutFinish(DragOutRequest* req, DragOutResult result) {
    if (!req) {
        return;
    }
    Window* win = req->win;
    if (win && win->dragOut == req) {
        win->dragOut = nullptr;
    }
    // The release went to the drop target: the press this window saw begin
    // ends here.
    if (win && win->mouseDown) {
        PlatformInput up =
            InputMouseUp(MouseButton::Left, win->mouseX, win->mouseY, {},
                         WindowCurrentClickCount(win));
        WindowDispatchInput(win, &up);
    }
    if (win) {
        DragOutEnd(req->app, win, req->onEnd, result);
        AppInvalidate(win);
    }
    DragOutRequestFree(req);
}

static void DragOutWindowClosed(Window* win) {
    DragOutRequest* req = win ? win->dragOut : nullptr;
    if (!req) {
        return;
    }
    win->dragOut = nullptr;
    req->win = nullptr;
}

static Str DragOutDup(Str s) {
    return len(s) > 0 ? StrDup(s) : Str{};
}

bool AppCanDragOut(App* app) {
    return app && (TestPlatformOn() || PlatCanDragOut());
}

bool WindowStartDragOut(Window* win, const DragOutData& data, Listener onEnd) {
    if (!win || !win->app) {
        return false;
    }
    DragOutFormat formats[3];
    if (DragOutFormats(data, formats) == 0 || win->dragOut) {
        DragOutEnd(win->app, win, onEnd, DragOutResult::Unsupported);
        return false;
    }
    auto* req = new DragOutRequest();
    req->app = win->app;
    req->win = win;
    req->onEnd = onEnd;
    req->data = data;
    req->data.text = DragOutDup(data.text);
    req->data.paths = DragOutDup(data.paths);
    req->data.imageName = DragOutDup(data.imageName);
    req->data.imageBytes = nullptr;
    req->data.imageBytesLen = 0;
    if (data.imageBytes && data.imageBytesLen > 0) {
        auto* bytes = new uint8_t[data.imageBytesLen];
        memcpy(bytes, data.imageBytes, (size_t)data.imageBytesLen);
        req->data.imageBytes = bytes;
        req->data.imageBytesLen = data.imageBytesLen;
    }
    win->dragOut = req;
    if (TestPlatformDragOut(req) || PlatStartDragOut(win, req)) {
        return true;
    }
    win->dragOut = nullptr;
    DragOutRequestFree(req);
    DragOutEnd(win->app, win, onEnd, DragOutResult::Unsupported);
    return false;
}

Edges WindowBorderInsets(float shadowSize, Tiling tiling) {
    Edges e = {shadowSize, shadowSize, shadowSize, shadowSize};
    if (tiling.top) {
        e.top = 0;
    }
    if (tiling.bottom) {
        e.bottom = 0;
    }
    if (tiling.left) {
        e.left = 0;
    }
    if (tiling.right) {
        e.right = 0;
    }
    return e;
}

WindowEdge WindowResizeEdge(float x, float y, float w, float h, Edges insets,
                            Tiling tiling, float hitSize) {
    float innerLeft = insets.left;
    float innerRight = w - insets.right;
    float innerTop = insets.top;
    float innerBottom = h - insets.bottom;

    // Each edge only counts along its own segment of the inner frame: it does
    // not run on down the extension lines of the shadow padding.
    bool onLeft = x >= innerLeft - hitSize && x <= innerLeft + hitSize &&
                  y >= innerTop - hitSize && y <= innerBottom + hitSize;
    bool onRight = x >= innerRight - hitSize && x <= innerRight + hitSize &&
                   y >= innerTop - hitSize && y <= innerBottom + hitSize;
    bool onTop = y >= innerTop - hitSize && y <= innerTop + hitSize &&
                 x >= innerLeft - hitSize && x <= innerRight + hitSize;
    bool onBottom = y >= innerBottom - hitSize && y <= innerBottom + hitSize &&
                    x >= innerLeft - hitSize && x <= innerRight + hitSize;

    if (!tiling.top && !tiling.left && onTop && onLeft) {
        return WindowEdge::TopLeft;
    }
    if (!tiling.top && !tiling.right && onTop && onRight) {
        return WindowEdge::TopRight;
    }
    if (!tiling.bottom && !tiling.left && onBottom && onLeft) {
        return WindowEdge::BottomLeft;
    }
    if (!tiling.bottom && !tiling.right && onBottom && onRight) {
        return WindowEdge::BottomRight;
    }
    if (!tiling.top && onTop) {
        return WindowEdge::Top;
    }
    if (!tiling.bottom && onBottom) {
        return WindowEdge::Bottom;
    }
    if (!tiling.left && onLeft) {
        return WindowEdge::Left;
    }
    if (!tiling.right && onRight) {
        return WindowEdge::Right;
    }
    return WindowEdge::None;
}

} // namespace gpui
