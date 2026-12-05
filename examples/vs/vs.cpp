/* examples/vs — a Visual Studio shaped workspace, built out of this tree's
   own components.

   The window is the shape Visual Studio has: a client-drawn title bar with
   the application menu, a tool bar of command groups, a docked workspace
   (Solution Explorer on the left, documents in the middle, Output and Error
   List along the bottom, Properties on the right) and a status bar.

   Everything here is a component the tree already ports, so what the example
   demonstrates is the components rather than a private skin:

     component::TitleBar     the client title bar the runtime fills with the
                             window's minimize / maximize / close buttons
     component::AppMenuBar   the menu row: one open at a time, the arrows walk
                             it, moving the pointer to a neighbour switches
     component::DropdownMenu the application icon's system menu
     component::PopupMenu    every menu, including File ▸ Recent
     component::Toolbar      the command groups, each a ToolbarGroup
     component::DockArea     the workspace: the dock, its tabs, its drag and
                             drop, its split handles and its resize strips
     component::StatusBar    the bar at the bottom
     component::Highlighter   the code document, which is a real editor and
                             takes an IME
     component::TextView      the Markdown and HTML documents

   Clicking a file in the Solution Explorer opens it: a .md or .css file
   brings its document tab forward, anything else loads into the code editor,
   and every command lands in the Output pane and as a notification.

   Built by the repository's own build (`bun cmd/build.ts -clang -rel vs`) and
   by the CMake project in the repository root, which find this file as the
   directory example `vs`. See docs/vs_simulator_and_cmake_cn.md for the guide
   and docs/vs_demo_changelog_cn.md for what this pass changed. */

#include "gpui.h"
// PlatPreferredLocaleTemp is already in the amalgamated header; the source
// build keeps it in its own platform header.
#ifndef GPUI_AMALGAM
#include "gpui/platform.h"
#endif

using namespace gpui;

// ─── language ─────────────────────────────────────────────────────────────
// All display strings live in examples/vs/locales/<locale>.txt as UTF-8
// `key=value` lines. They are registered with the tree's own i18n catalogue,
// so Tr() and LocaleSet() are the same calls a component makes; only the
// source of the rows differs (resource files instead of generated C++).
enum { kVsMaxLangs = 16, kVsMaxRows = 256 };

struct VsResRow {
    const char* key;
    const char* values[kVsMaxLangs];
};

static VsResRow gVsRows[kVsMaxRows];
// LocaleRow is the i18n module's public shape; the pointer table above is
// filled once per row and handed to it after the last file is read.
static component::LocaleRow gVsCatalogue[kVsMaxRows];
static int gVsRowCount = 0;
static char gVsLocaleDir[600] = {};

static Str VsTrS(const char* key) {
    return component::Tr(key);
}

static const char* VsTrC(const char* key) {
    return component::Tr(key).s;
}

// Unescape \n and \t into a copy that lives as long as the process. Keys and
// values both point into storage that is never freed: the catalogue is
// installed once and read for the rest of the run.
static const char* VsResValue(const char* s, int n) {
    char buf[8192];
    int k = 0;
    for (int i = 0; i < n && k < (int)sizeof(buf) - 1; i++) {
        char c = s[i];
        if (c == '\\' && i + 1 < n) {
            char d = s[++i];
            c = d == 'n' ? '\n' : d == 't' ? '\t' : d;
        }
        buf[k++] = c;
    }
    buf[k] = 0;
    return StrDup(Str(buf, k)).s;
}

static bool VsReadText(const char* path, char** bufOut, int* lenOut) {
    FILE* f = PlatFileOpen(Str(path), "rb");
    if (!f) {
        return false;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return false;
    }
    long n = ftell(f);
    if (n <= 0 || n > (1 << 22) || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return false;
    }
    char* buf = (char*)Alloc(nullptr, (int)n + 1);
    if (!buf) {
        fclose(f);
        return false;
    }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    buf[got] = 0;
    *bufOut = buf;
    *lenOut = (int)got;
    return true;
}

static bool VsHasLocale(Str locale) {
    char path[600];
    if (len(locale) <= 0 || len(locale) > 64) {
        return false;
    }
    snprintf(path, sizeof(path), "%s%c%s.txt", gVsLocaleDir, PlatPathSep(),
             locale.s);
    return PlatFileExists(path);
}

static bool VsLoadLocale(Str locale) {
    int ix = component::LocaleIndex(locale);
    if (ix < 0 || ix >= kVsMaxLangs || !VsHasLocale(locale)) {
        return false;
    }
    char path[600];
    snprintf(path, sizeof(path), "%s%c%s.txt", gVsLocaleDir, PlatPathSep(),
             locale.s);
    char* buf = nullptr;
    int len = 0;
    if (!VsReadText(path, &buf, &len)) {
        return false;
    }
    char* p = buf;
    char* end = buf + len;
    while (p < end) {
        char* line = p;
        char* nl = (char*)memchr(p, '\n', (size_t)(end - p));
        p = nl ? nl + 1 : end;
        int lineLen = (int)((nl ? nl : end) - line);
        if (lineLen > 0 && line[lineLen - 1] == '\r') {
            lineLen--;
        }
        char* s = line;
        while (s < line + lineLen && (*s == ' ' || *s == '\t')) {
            s++;
        }
        if (s >= line + lineLen || *s == '#') {
            continue;
        }
        char* e = line + lineLen;
        while (e > s && (e[-1] == ' ' || e[-1] == '\t')) {
            e--;
        }
        char* eq = (char*)memchr(s, '=', (size_t)(e - s));
        if (!eq) {
            continue;
        }
        char* ke = eq;
        while (ke > s && (ke[-1] == ' ' || ke[-1] == '\t')) {
            ke--;
        }
        char* vs = eq + 1;
        while (vs < e && (*vs == ' ' || *vs == '\t')) {
            vs++;
        }
        if (ke == s || vs == e) {
            continue;
        }
        int row = -1;
        for (int i = 0; i < gVsRowCount; i++) {
            if (StrEq(Str(gVsRows[i].key, (int)strlen(gVsRows[i].key)),
                      Str(s, (int)(ke - s)))) {
                row = i;
                break;
            }
        }
        if (row < 0) {
            if (gVsRowCount >= kVsMaxRows) {
                break;
            }
            row = gVsRowCount++;
            gVsRows[row].key = StrDup(Str(s, (int)(ke - s))).s;
            for (int i = 0; i < kVsMaxLangs; i++) {
                gVsRows[row].values[i] = nullptr;
            }
            gVsCatalogue[row].key = gVsRows[row].key;
            gVsCatalogue[row].values = gVsRows[row].values;
        }
        gVsRows[row].values[ix] = VsResValue(vs, (int)(e - vs));
    }
    return true;
}

// The bundle may sit beside the exe, in a cwd `locales`, or in the source
// tree when the example is run from the repository root. English is the
// required fallback: without it there is nothing to show for unknown keys.
static bool VsFindLocaleDir() {
    char exe[600] = {};
    char cwd[600] = {};
    PlatGetExeDir(exe, (int)sizeof(exe));
    PlatGetCwd(cwd, (int)sizeof(cwd));
    const char* bases[] = {exe, cwd};
    for (int i = 0; i < (int)dimof(bases); i++) {
        char path[600];
        snprintf(path, sizeof(path), "%s%clocales", bases[i], PlatPathSep());
        snprintf(gVsLocaleDir, sizeof(gVsLocaleDir), "%s", path);
        if (VsHasLocale(StrL("en"))) {
            return true;
        }
    }
    snprintf(gVsLocaleDir, sizeof(gVsLocaleDir), "%s%cexamples%cvs%clocales",
             cwd, PlatPathSep(), PlatPathSep(), PlatPathSep());
    return VsHasLocale(StrL("en"));
}

static bool VsLocaleInit() {
    if (!VsFindLocaleDir()) {
        return false;
    }
    // Load every shipped locale up front: switching only has to set the
    // locale, and a key absent from one file falls back to English in Tr().
    for (int i = 0; i < component::LocaleCount(); i++) {
        VsLoadLocale(component::LocaleAt(i));
    }
    Str sys = PlatPreferredLocaleTemp();
    Str chosen = base::StrStartsWith(sys, StrL("zh")) ? StrL("zh-CN")
                                                      : StrL("en");
    if (!VsHasLocale(chosen)) {
        chosen = StrL("en");
    }
    component::LocaleSet(chosen);
    component::LocaleCatalogueSet(gVsCatalogue, gVsRowCount);
    return true;
}

// Only a locale with a resource file can be selected. The generated catalogue
// supplies the candidate order, so an unshipped language is skipped.
static bool VsNextLocale() {
    int cur = component::LocaleIndex(component::LocaleNow());
    int n = component::LocaleCount();
    for (int step = 1; step <= n; step++) {
        Str loc = component::LocaleAt((cur + step) % n);
        if (VsHasLocale(loc)) {
            return component::LocaleSet(loc);
        }
    }
    return false;
}

// ─── actions ───────────────────────────────────────────────────────────────
// One number per menu row, dispatched from the root element's OnAction.
enum : uint32_t {
    VsActNew = 1,
    VsActOpen,
    VsActSave,
    VsActSaveAs,
    VsActRecentMain,
    VsActRecentReadme,
    VsActExit,

    VsActUndo = 20,
    VsActRedo,
    VsActCut,
    VsActCopy,
    VsActPaste,
    VsActSelectAll,
    VsActFind,

    VsActExplorer = 40,
    VsActOutput,
    VsActProperties,
    VsActTheme,
    VsActCloseAllDocs,
    VsActFloatDoc,
    VsActDockAll,
    VsActRefresh,
    VsActCollapseAll,
    VsActRounded,
    VsActLang,

    VsActBuild = 60,
    VsActRebuild,
    VsActClean,
    VsActRun,
    VsActDebug,

    VsActAbout = 80,
    VsActDocs,

    VsActMinimize = 90,
    VsActMaximize,
    VsActCloseWindow,
};

// ─── the sample solution the Explorer lists ────────────────────────────────
// `parent` is the row this one hangs under, which is what makes collapsing a
// folder hide its whole subtree; -1 is a root. `depth` is only for the
// indent. A file names the document its contents belong to.

enum VsDocKind : uint8_t {
    VsDocMarkdown,
    VsDocHtml,
    VsDocCode,
};

struct VsRow {
    const char* name;
    IconName icon;
    int8_t depth;
    bool folder;
    int8_t parent;
    uint8_t doc;
    const char* bodyKey;
};

























static const VsRow kRows[] = {
    {"gpui-kit", IconName::FolderOpen, 0, true, -1, VsDocCode, nullptr},
    {"src", IconName::FolderClosed, 1, true, 0, VsDocCode, nullptr},
    {"main.cpp", IconName::File, 2, false, 1, VsDocCode, "vs.doc.maincpp"},
    {"app.h", IconName::File, 2, false, 1, VsDocCode, "vs.doc.apph"},
    {"ui.cpp", IconName::File, 2, false, 1, VsDocCode, "vs.doc.uicpp"},
    {"assets", IconName::FolderClosed, 1, true, 0, VsDocCode, nullptr},
    {"style.css", IconName::FileText, 2, false, 5, VsDocHtml, "vs.doc.css"},
    {"README.md", IconName::FileText, 1, false, 0, VsDocMarkdown, "vs.doc.readme"},
    {"CMakeLists.txt", IconName::File, 1, false, 0, VsDocCode, "vs.doc.cmake"},
};
static const int kRowCount = (int)dimof(kRows);

// A document body is just another resource key. File names stay the same in
// both languages, and a row without a document has no key.
static const char* VsBody(const VsRow& row) {
    return row.bodyKey ? VsTrC(row.bodyKey) : "";
}

// The folders open on the first frame: rows 0, 1 and 5.
static const uint32_t kOpenFolders = (1u << 0) | (1u << 1) | (1u << 5);

// ─── state ─────────────────────────────────────────────────────────────────
static const int kLogLines = 64;
static const int kLogLineMax = 256;
// The Output pane's rows, in DIPs. The pane computes its own follow offset
// from these, because nothing in the frame tells a view how tall its scroll
// box came out.
static const float kOutLineH = 17.f;
static const float kOutGap = 2.f;

struct VsApp {
    // ── the workspace ──
    Entity<DockState> dock = {};
    bool seeded = false;
    // Panel indices, so a file click can bring the right document forward.
    int pExplorer = -1;
    int pOutput = -1;
    int pErrors = -1;
    int pProperties = -1;
    int pMd = -1;
    int pHtml = -1;
    int pCode = -1;
    // The rendered README, a tab beside the one it renders from.
    int pPreview = -1;
    // Which document last had focus handed to it, so switching tabs focuses
    // the new one once instead of every frame.
    int lastDoc = -1;

    // ── documents ──
    Entity<TextViewState> mdView = {};
    // Kept because a TextViewState is built once and then never re-parsed.
    Str mdText = {};
    Str htmlText = {};
    InputState code;
    char codeTitle[64] = "main.cpp";
    // The box the code editor's rows scroll in, measured by BoundsOut and so
    // one frame stale. Highlighter needs a height: with none it skips both
    // the scroller that binds the input (so the document cannot be typed
    // into) and the `viewH` the rows are virtualized against (so wheeling
    // scrolls rows that are never drawn).
    Bounds codeBox = {};
    // README.md and style.css are documents in the same well, so they are
    // editors too and not renderings — a document well holds editors. Each
    // keeps its own state, so switching tabs does not move another
    // document's caret or undo stack.
    InputState md;
    InputState css;
    Bounds mdBox = {};
    Bounds cssBox = {};

    // ── the explorer ──
    uint32_t openFolders = kOpenFolders;
    int selected = 7; // README.md

    // ── chrome ──
    bool dark = false;
    // Window corner mode: false = square corners (the default), true = the
    // rounded corners a client-decorated VS window draws. Toggled from the
    // View menu via ThemeSetWindowRadius.
    bool rounded = false;
    // The title bar's search box: VS 2022 keeps one there, and it is the one
    // piece of that bar a client-drawn title bar has to draw itself.
    InputState search;
    // One offset per document, so scrolling one does not move another.
    float mdScroll = 0;
    float htmlScroll = 0;
    // The Output pane's own offset, and whether it is still following the
    // newest line.
    bool outputFollow = true;
    float outputScroll = 0;

    // ── the Output pane ──
    char log[kLogLines][kLogLineMax] = {};
    int logCount = 0;
    int logTail = 0;

    // ── the status bar ──
    char status[192] = {};

    static El* Render(VsApp* self, Ctx* cx);
};

// Defined next to GpuiMain. The language action needs it before that point.
static void VsInitState(App* app, VsApp* self);

// ─── Output ────────────────────────────────────────────────────────────────
static void VsWrite(VsApp* self, Str line) {
    char* dst = self->log[self->logTail];
    int n = len(line);
    if (n > kLogLineMax - 1) {
        n = kLogLineMax - 1;
    }
    memcpy(dst, line.s, (size_t)n);
    dst[n] = 0;
    self->logTail = (self->logTail + 1) % kLogLines;
    if (self->logCount < kLogLines) {
        self->logCount++;
    }
    // A new line means the pane follows its tail again, the way the real
    // Output window does.
    self->outputFollow = true;
}

// VsSay: the status bar's left half, and one line of Output.
static void VsSay(VsApp* self, Ctx* cx, Str what,
                  component::NotificationType kind, bool notify) {
    int n = len(what);
    if (n > (int)sizeof(self->status) - 1) {
        n = (int)sizeof(self->status) - 1;
    }
    memcpy(self->status, what.s, (size_t)n);
    self->status[n] = 0;
    VsWrite(self, what);
    if (notify) {
        WindowPushNotification(cx, kind, what);
    }
}

static void VsInfo(VsApp* self, Ctx* cx, Str what) {
    VsSay(self, cx, what, component::NotificationType::Info, true);
}

// ─── the workspace tree ────────────────────────────────────────────────────
static bool VsRowVisible(VsApp* self, int i) {
    for (int p = kRows[i].parent; p >= 0; p = kRows[p].parent) {
        if (!(self->openFolders & (1u << p))) {
            return false;
        }
    }
    return true;
}

static void VsSelectPanel(VsApp* self, Ctx* cx, int panelIx) {
    if (panelIx < 0) {
        return;
    }
    DockState* s = self->dock.Get(cx);
    if (s && panelIx < len(s->panels)) {
        DockSelectPanel(s, cx, s->panels[panelIx].id);
    }
}

// Opening a file is: remember it, bring its document forward, and load it.
static void VsOpenRow(VsApp* self, Ctx* cx, int i) {
    const VsRow& row = kRows[i];
    if (row.folder) {
        self->openFolders ^= 1u << i;
        char buf[128];
        snprintf(buf, sizeof(buf), "%s %s",
                 self->openFolders & (1u << i) ? VsTrC("vs.expanded")
                                              : VsTrC("vs.collapsed"),
                 row.name);
        VsInfo(self, cx, Str(buf));
        return;
    }
    self->selected = i;
    switch (row.doc) {
        case VsDocMarkdown:
            VsSelectPanel(self, cx, self->pMd);
            break;
        case VsDocHtml:
            VsSelectPanel(self, cx, self->pHtml);
            break;
        default:
            InputSetValue(&self->code, Str(VsBody(row)));
            VsSelectPanel(self, cx, self->pCode);
            break;
    }
    snprintf(self->codeTitle, sizeof(self->codeTitle), "%s", row.name);
    char buf[160];
    snprintf(buf, sizeof(buf), VsTrC("vs.opened"), row.name);
    VsInfo(self, cx, Str(buf));
}

static void OnVsRow(VsApp* self, Ctx* cx, const ClickEvent*, int64_t ix) {
    VsOpenRow(self, cx, (int)ix);
    Notify(cx);
}

// ─── commands ──────────────────────────────────────────────────────────────
static void VsDispatch(VsApp* self, Ctx* cx, uint32_t action) {
    DockState* s = self->dock.Get(cx);
    char buf[192];
    switch (action) {
        case VsActNew:
            VsInfo(self, cx,
                   VsTrS("vs.new_file_this_example_has_no_file_system"));
            break;
        case VsActOpen:
            VsInfo(self, cx,
                   VsTrS("vs.open_file_click_a_file_in_solution_explorer"));
            break;
        case VsActSave:
            snprintf(buf, sizeof(buf), VsTrC("vs.saved"),
                     self->codeTitle);
            VsSay(self, cx, Str(buf), component::NotificationType::Success,
                  true);
            break;
        case VsActSaveAs:
            VsInfo(self, cx, VsTrS("vs.save_as"));
            break;
        case VsActRecentMain:
            VsOpenRow(self, cx, 2);
            break;
        case VsActRecentReadme:
            VsOpenRow(self, cx, 7);
            break;
        case VsActExit:
            VsInfo(self, cx, VsTrS("vs.exit_close_the_window"));
            AppClose(cx->win);
            return;
        case VsActUndo:
            VsInfo(self, cx, VsTrS("vs.undo"));
            break;
        case VsActRedo:
            VsInfo(self, cx, VsTrS("vs.redo"));
            break;
        case VsActCut:
            VsInfo(self, cx, VsTrS("vs.cut"));
            break;
        case VsActCopy:
            VsInfo(self, cx, VsTrS("vs.copy"));
            break;
        case VsActPaste:
            VsInfo(self, cx, VsTrS("vs.paste"));
            break;
        case VsActSelectAll:
            VsInfo(self, cx, VsTrS("vs.select_all"));
            break;
        case VsActFind:
            VsInfo(self, cx, VsTrS("vs.find"));
            break;
        case VsActExplorer:
            if (s) {
                DockToggleSide(s, cx, DockPlacement::Left);
            }
            VsInfo(self, cx,
                   VsTrS("vs.show_hide_solution_explorer"));
            break;
        case VsActOutput:
            if (s) {
                DockToggleSide(s, cx, DockPlacement::Bottom);
            }
            VsInfo(self, cx,
                   VsTrS("vs.show_hide_output"));
            break;
        case VsActProperties:
            if (s) {
                DockToggleSide(s, cx, DockPlacement::Right);
            }
            VsInfo(self, cx,
                   VsTrS("vs.show_hide_properties"));
            break;
        case VsActTheme:
            self->dark = !self->dark;
            ThemeSet(cx->app, self->dark ? ThemeMode::Dark : ThemeMode::Light);
            VsInfo(self, cx,
                   self->dark ? VsTrS("vs.switched_to_dark_theme")
                              : VsTrS("vs.switched_to_light_theme"));
            break;
        case VsActRounded: {
            self->rounded = !self->rounded;
            // A rounded window needs a real radius on the theme: the border,
            // the root surface and the title bar all read windowRadius every
            // frame. 0 squares them all again.
            ThemeSetWindowRadius(cx->app, self->rounded ? 10.f : 0.f);
            VsInfo(self, cx,
                   self->rounded ? VsTrS("vs.rounded_window_enabled")
                                 : VsTrS("vs.switched_to_square_corners"));
            break;
        }
        case VsActLang: {
            // Chrome and document bodies are chosen when a window is built,
            // so switching languages rebuilds the window. Open the new one
            // first: closing the last window would quit the app.
            if (!VsNextLocale()) {
                VsInfo(self, cx,
                       VsTrS("vs.no_other_language_resource_available"));
                break;
            }
            App* app = cx->app;
            bool dark = self->dark;
            bool rounded = self->rounded;
            Entity<VsApp> nextView = EntityNew<VsApp>(app);
            VsApp* next = nextView.Get(app);
            VsInitState(app, next);
            next->dark = dark;
            next->rounded = rounded;
            WinOpts opts = {};
            opts.clientTitleBar = true;
            KitOpenWindow(app,
                          VsTrS("vs.gpui_kit_vs_simulator"),
                          1360, 880, nextView.id, opts);
            AppClose(cx->win);
            return;
        }
        case VsActCloseAllDocs:
            VsInfo(self, cx,
                   VsTrS("vs.close_all_documents_tabs_are_fixed_in_this_example"));
            break;
        case VsActFloatDoc: {
            DockState* ds = self->dock.Get(cx);
            int group = ds ? DockFirstTabs(ds, ds->center) : -1;
            if (ds && group >= 0 && len(ds->nodes[group].panel) > 0) {
                int active = DockActiveIx(ds, group);
                if (active >= 0 && active < len(ds->nodes[group].panel)) {
                    int panelIx = ds->nodes[group].panel[active];
                    Bounds box;
                    box.w = kDockFloatW;
                    box.h = kDockFloatH;
                    box.x = 90.f + 26.f * (float)len(ds->floats);
                    box.y = 70.f + 26.f * (float)len(ds->floats);
                    if (DockFloatPanel(ds, cx, panelIx, box) >= 0) {
                        VsInfo(self, cx,
                               VsTrS("vs.document_floated_drag_its_title_bar_to_move_it"));
                    }
                }
            }
            break;
        }
        case VsActDockAll: {
            DockState* ds = self->dock.Get(cx);
            int n = 0;
            for (int i = ds ? len(ds->floats) - 1 : -1; i >= 0; i--) {
                if (ds->floats[i].used) {
                    DockUnfloat(ds, cx, i, DockPlacement::Center);
                    n++;
                }
            }
            char buf[96];
            snprintf(buf, sizeof(buf), VsTrC("vs.docked_floating_panel_s"), n);
            VsInfo(self, cx, Str(buf));
            break;
        }
        case VsActRefresh:
            VsInfo(self, cx,
                   VsTrS("vs.solution_explorer_refreshed"));
            break;
        case VsActCollapseAll:
            self->openFolders = 0;
            VsInfo(self, cx, VsTrS("vs.all_nodes_collapsed"));
            break;
        case VsActBuild:
            VsInfo(self, cx,
                   VsTrS("vs.build_started_gpui_kit"));
            break;
        case VsActRebuild:
            VsInfo(self, cx,
                   VsTrS("vs.rebuild_all"));
            break;
        case VsActClean:
            VsInfo(self, cx,
                   VsTrS("vs.clean_solution"));
            break;
        case VsActRun:
            VsInfo(self, cx,
                   VsTrS("vs.running_gpui_kit_no_child_process_in_this_example"));
            break;
        case VsActDebug:
            VsInfo(self, cx,
                   VsTrS("vs.debugging_gpui_kit_no_debugger_attached_in_this_example"));
            break;
        case VsActAbout:
            VsInfo(self, cx,
                   VsTrS("vs.gpui_kit_vs_simulator_a_c_port_of_rust_gpui"));
            break;
        case VsActDocs:
            VsInfo(self, cx,
                   VsTrS("vs.docs_see_the_md_files_under_docs"));
            break;
        case VsActMinimize:
            AppMinimize(cx->win);
            return;
        case VsActMaximize:
            AppToggleMaximize(cx->win);
            return;
        case VsActCloseWindow:
            AppClose(cx->win);
            return;
        default:
            return;
    }
    Notify(cx);
}

static void OnVsAction(VsApp* self, Ctx* cx, const ActionEvent* ev) {
    VsDispatch(self, cx, ev->action);
}

static void OnVsTool(VsApp* self, Ctx* cx, const ClickEvent*, int64_t action) {
    VsDispatch(self, cx, (uint32_t)action);
}

static void OnVsLink(VsApp* self, Ctx* cx, const ClickEvent*, int64_t href) {
    char buf[256];
    snprintf(buf, sizeof(buf), VsTrC("vs.clicked_link"),
             href ? (const char*)href : "");
    VsInfo(self, cx, Str(buf));
}

static void OnOutputScroll(VsApp* self, Ctx* cx, const ScrollEvent* ev) {
    self->outputScroll = ev->offsetY;
    // Scrolling up releases tail following, which is what the real pane does;
    // a line that arrives starts it again.
    self->outputFollow = false;
    Notify(cx);
}

static void OnDocScroll(VsApp* self, Ctx* cx, const ScrollEvent* ev,
                        int64_t which) {
    if (which == 0) {
        self->mdScroll = ev->offsetY;
    } else {
        self->htmlScroll = ev->offsetY;
    }
    Notify(cx);
}

static void OnDockEvent(VsApp* self, Ctx* cx, const DockEvent*) {
    // A dock resize emits this on every pointer move, so it updates the status
    // line and nothing else: a toast or an Output line per pixel of drag would
    // bury both.
    snprintf(self->status, sizeof(self->status), "%s",
             VsTrC("vs.workspace_layout_changed"));
    Notify(cx);
}

// ─── the title bar ─────────────────────────────────────────────────────────
static component::PopupMenu* VsFileMenu(Ctx* cx) {
    component::PopupMenu* recent =
        component::PopupMenu::New(cx, StrL("vs-menu-recent"));
    recent->MenuWithAction(StrL("main.cpp"), VsActRecentMain);
    recent->MenuWithAction(StrL("README.md"), VsActRecentReadme);
    recent->MinW(200);

    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("vs-menu-file"));
    m->MenuWithAction(VsTrS("vs.new"), VsActNew, 0)->Kbd(StrL("Ctrl+N"));
    m->MenuWithAction(VsTrS("vs.open"), VsActOpen, 0)->Kbd(StrL("Ctrl+O"));
    m->Separator();
    m->Submenu(VsTrS("vs.recent"), recent);
    m->MenuWithAction(VsTrS("vs.save"), VsActSave, 0)->Kbd(StrL("Ctrl+S"));
    m->MenuWithAction(VsTrS("vs.save_as"), VsActSaveAs);
    m->Separator();
    m->MenuWithAction(VsTrS("vs.exit"), VsActExit);
    m->MinW(220);
    return m;
}

static component::PopupMenu* VsEditMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("vs-menu-edit"));
    m->MenuWithAction(VsTrS("vs.undo"), VsActUndo, 0)->Kbd(StrL("Ctrl+Z"));
    m->MenuWithAction(VsTrS("vs.redo"), VsActRedo, 0)->Kbd(StrL("Ctrl+Y"));
    m->Separator();
    m->MenuWithAction(VsTrS("vs.cut"), VsActCut, 0)->Kbd(StrL("Ctrl+X"));
    m->MenuWithAction(VsTrS("vs.copy"), VsActCopy, 0)->Kbd(StrL("Ctrl+C"));
    m->MenuWithAction(VsTrS("vs.paste"), VsActPaste, 0)->Kbd(StrL("Ctrl+V"));
    m->Separator();
    m->MenuWithAction(VsTrS("vs.select_all"), VsActSelectAll, 0)->Kbd(StrL("Ctrl+A"));
    m->MenuWithAction(VsTrS("vs.find_2"), VsActFind, 0)->Kbd(StrL("Ctrl+F"));
    m->MinW(220);
    return m;
}

static component::PopupMenu* VsViewMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("vs-menu-view"));
    m->MenuWithAction(VsTrS("vs.solution_explorer"), VsActExplorer);
    m->MenuWithAction(VsTrS("vs.output"), VsActOutput);
    m->MenuWithAction(VsTrS("vs.properties"), VsActProperties);
    m->Separator();
    m->MenuWithAction(VsTrS("vs.float_current_document"), VsActFloatDoc);
    m->MenuWithAction(VsTrS("vs.dock_all_floating_panels"), VsActDockAll);
    m->Separator();
    m->MenuWithAction(VsTrS("vs.toggle_theme"), VsActTheme);
    m->MenuWithAction(VsTrS("vs.toggle_rounded_square_corners"), VsActRounded);
    m->MenuWithAction(VsTrS("vs.close_all_documents"), VsActCloseAllDocs);
    m->Separator();
    m->MenuWithAction(VsTrS("vs.switch_language"), VsActLang);
    m->MinW(260);
    return m;
}

static component::PopupMenu* VsBuildMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("vs-menu-build"));
    m->MenuWithAction(VsTrS("vs.build_solution"), VsActBuild, 0)->Kbd(StrL("F7"));
    m->MenuWithAction(VsTrS("vs.rebuild_solution"), VsActRebuild);
    m->MenuWithAction(VsTrS("vs.clean_solution_2"), VsActClean);
    m->Separator();
    m->MenuWithAction(VsTrS("vs.start_without_debugging"), VsActRun, 0)->Kbd(StrL("F5"));
    m->MenuWithAction(VsTrS("vs.start_debugging"), VsActDebug, 0)->Kbd(StrL("F11"));
    m->MinW(240);
    return m;
}

static component::PopupMenu* VsHelpMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("vs-menu-help"));
    m->MenuWithAction(VsTrS("vs.about_gpui_kit"), VsActAbout);
    m->MenuWithAction(VsTrS("vs.docs"), VsActDocs);
    m->MinW(200);
    return m;
}

// The application icon's menu: the system menu a window's left corner has.
static component::PopupMenu* VsSystemMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("vs-menu-system"));
    m->Menu(VsTrS("vs.minimize"), IconName::WindowMinimize)->Action(VsActMinimize);
    m->Menu(VsTrS("vs.maximize"), IconName::WindowMaximize)->Action(VsActMaximize);
    m->Separator();
    m->Menu(VsTrS("vs.close"), IconName::WindowClose)->Action(VsActCloseWindow);
    m->MinW(180);
    return m;
}

// The title bar's search box. VS's is the one control in that bar the OS does
// not draw, and an InputBase over an Input is how every other field here is
// built — so it takes the theme's border, radius and focus ring rather than a
// colour this file invented.
static void OnVsSearchFocus(VsApp* self, Ctx* cx, const ClickEvent*);

static El* VsSearchBox(Ctx* cx, VsApp* self) {
    const Theme& th = ThemeNow(cx->app);
    return InputBase::New(cx, StrL("vs-search"), true)
        ->OnClick(Listen(cx, &OnVsSearchFocus))
        ->W(220)
        // The inner component::Input at UiSize::Small is 1.5rem = 24px tall.
        // The outer frame must be that height plus its 1px border top and
        // bottom, or the inner field overflows and the caret/text sinks onto
        // the bottom border instead of sitting centered in the edit box.
        ->H(26)
        ->PadX(6)
        ->Radius(th.radius)
        ->Bg(th.tokens.background)
        ->Border(1, self->search.focused ? th.ring : th.border)
        // The Input draws its own InputBase frame. This search box already
        // is one, so strip the inner appearance or the two outlines show as
        // a doubled border.
        ->Child(component::Input::New(cx, StrL("vs-search"), &self->search)
                    ->WithSize(UiSize::Small)
                    ->Appearance(false)
                    ->IntoEl());
}

static El* VsTitleBar(Ctx* cx, VsApp* self) {
    Arena* a = cx->a;
    Str barKey = StrDup(a, StrL("vs-menubar"));
    Entity<component::AppMenuBarState> barState =
        KeyedEntity<component::AppMenuBarState>(cx, KeyedName(cx, barKey));
    component::AppMenuBar* bar =
        component::AppMenuBar::New(cx, barKey, barState);
    bar->Menu(VsTrS("vs.file"), VsFileMenu(cx));
    bar->Menu(VsTrS("vs.edit"), VsEditMenu(cx));
    bar->Menu(VsTrS("vs.view"), VsViewMenu(cx));
    bar->Menu(VsTrS("vs.build"), VsBuildMenu(cx));
    bar->Menu(VsTrS("vs.help"), VsHelpMenu(cx));

    // The application icon is the system menu's trigger, the way a window's
    // own icon is. It is a component Button, so it takes the theme's hover and
    // press states rather than a colour an example invented.
    El* icon = component::DropdownMenu::New(cx, StrL("vs-systemmenu"))
                   ->Trigger(component::Button::New(cx, StrL("vs-appicon"))
                                 ->Icon(IconName::SquareTerminal)
                                 ->Ghost()
                                 ->WithSize(UiSize::Small)
                                 ->IntoEl())
                   ->Menu(VsSystemMenu(cx))
                   ->IntoEl();

    El* left =
        Div(a)->FlexRow()->ItemsCenter()->Shrink0()->Gap(6)->Child(icon)->Child(
            bar->IntoEl());
    // Three parts, because TitleBar draws the window's own buttons after
    // whatever it is given: the menu on the left, the search box centred the
    // way VS 2022 centres it, and the caption on the right with room between
    // it and those buttons. Packing the search box into the right-hand group
    // put it hard against minimize/maximize/close.
    const Theme& th = ThemeNow(cx->app);
    char caption[192];
    snprintf(caption, sizeof(caption),
             VsTrC("vs.gpui_kit_vs_simulator_2"),
             kRows[self->selected].name);
    // Flex1 is what makes "centred" mean the middle of the bar and not the
    // middle of whatever the two groups beside it leave.
    El* middle = Div(a)
                     ->Flex1()
                     ->MinW(0)
                     ->FlexRow()
                     ->ItemsCenter()
                     ->JustifyCenter()
                     ->Child(VsSearchBox(cx, self));
    El* right = Div(a)
                    ->FlexRow()
                    ->ItemsCenter()
                    ->Shrink0()
                    ->PadR(10)
                    ->Child(TextEl(a, StrDup(a, Str(caption)))
                                ->Font(12)
                                ->Fg(th.mutedFg));
    return component::TitleBar::New(cx)
        ->Child(left)
        ->Child(middle)
        ->Child(right)
        ->IntoEl();
}

static void OnVsSearchFocus(VsApp* self, Ctx* cx, const ClickEvent*) {
    self->search.focused = true;
    InputFocus(&self->search, cx);
    Notify(cx);
}

// ─── the tool bar ──────────────────────────────────────────────────────────
static component::Button* VsToolButton(Ctx* cx, const char* id, IconName icon,
                                       const char* tip, uint32_t action) {
    return component::Button::New(cx, Str(id))
        ->Icon(icon)
        ->Tooltip(Str(tip))
        ->OnClick(Listen(cx, &OnVsTool, (int64_t)action));
}

static El* VsToolDivider(Ctx* cx, const Theme& th) {
    return Div(cx->a)->W(1)->H(18)->Shrink0()->Bg(th.border);
}

static El* VsToolbar(Ctx* cx) {
    const Theme& th = ThemeNow(cx->app);

    component::Toolbar* bar = component::Toolbar::New(cx, StrL("vs-toolbar"))
                                  ->WithSize(UiSize::Small);

    component::ToolbarGroup* file =
        component::ToolbarGroup::New(cx, StrL("vs-tb-file"))->Gap(1);
    file->Child(VsToolButton(cx, "vs-tb-new", IconName::File,
                             VsTrC("vs.new_ctrl_n"), VsActNew));
    file->Child(VsToolButton(cx, "vs-tb-open", IconName::FolderOpen,
                             VsTrC("vs.open_ctrl_o"), VsActOpen));
    file->Child(VsToolButton(cx, "vs-tb-save", IconName::FileText,
                             VsTrC("vs.save_ctrl_s"), VsActSave));

    component::ToolbarGroup* edit =
        component::ToolbarGroup::New(cx, StrL("vs-tb-edit"))->Gap(1);
    edit->Child(VsToolButton(cx, "vs-tb-undo", IconName::Undo,
                             VsTrC("vs.undo_ctrl_z"), VsActUndo));
    edit->Child(VsToolButton(cx, "vs-tb-redo", IconName::Redo,
                             VsTrC("vs.redo_ctrl_y"), VsActRedo));

    component::ToolbarGroup* build =
        component::ToolbarGroup::New(cx, StrL("vs-tb-build"))->Gap(1);
    build->Child(VsToolButton(cx, "vs-tb-build", IconName::Settings,
                              VsTrC("vs.build_solution_f7"),
                              VsActBuild));
    build->Child(VsToolButton(cx, "vs-tb-rebuild", IconName::RefreshCw,
                              VsTrC("vs.rebuild"), VsActRebuild));
    build->Child(VsToolButton(cx, "vs-tb-clean", IconName::Delete,
                              VsTrC("vs.clean_solution_2"), VsActClean));

    component::ToolbarGroup* run =
        component::ToolbarGroup::New(cx, StrL("vs-tb-run"))->Gap(1);
    run->Child(VsToolButton(cx, "vs-tb-run", IconName::Play,
                            VsTrC("vs.start_without_debugging_f5"),
                            VsActRun));
    run->Child(VsToolButton(cx, "vs-tb-debug", IconName::SquareTerminal,
                            VsTrC("vs.start_debugging_f11"),
                            VsActDebug));

    component::ToolbarGroup* view =
        component::ToolbarGroup::New(cx, StrL("vs-tb-view"))->Gap(1);
    view->Child(VsToolButton(cx, "vs-tb-explorer", IconName::PanelLeft,
                             VsTrC("vs.solution_explorer"),
                             VsActExplorer));
    view->Child(VsToolButton(cx, "vs-tb-output", IconName::PanelBottom,
                             VsTrC("vs.output"), VsActOutput));
    view->Child(VsToolButton(cx, "vs-tb-theme", IconName::Moon,
                             VsTrC("vs.toggle_theme_2"), VsActTheme));

    bar->Child(file)
        ->Content(VsToolDivider(cx, th))
        ->Child(edit)
        ->Content(VsToolDivider(cx, th))
        ->Child(build)
        ->Content(VsToolDivider(cx, th))
        ->Child(run)
        ->Content(VsToolDivider(cx, th))
        ->Child(view);

    El* el = bar->IntoEl();
    el->W(kFill)
        ->Shrink0()
        ->Bg(th.tokens.tabBar)
        ->BorderB(1, th.border)
        ->PadX(6);
    return el;
}

// ─── the panels ────────────────────────────────────────────────────────────
// Every panel's data is the VsApp entity's own state; `data` is the view, and
// `Ctx` is what a listener needs to find it again.
// The little command strip VS puts over the Solution Explorer: new item,
// refresh, collapse all. Built from the same toolbar Button every other
// command here is, so it takes the theme's ghost and hover states.
static El* VsExplorerBar(Ctx* cx) {
    const Theme& th = ThemeNow(cx->app);
    struct Item {
        const char* id;
        IconName icon;
        const char* tip;
        uint32_t act;
    };
    // Built per frame: the tips follow the language after a window rebuild.
    const Item kItems[] = {
        {"vs-ex-new", IconName::Plus, VsTrC("vs.new_item"), VsActNew},
        {"vs-ex-refresh", IconName::RefreshCw, VsTrC("vs.refresh"), VsActRefresh},
        {"vs-ex-collapse", IconName::ChevronsUpDown,
         VsTrC("vs.collapse_all"), VsActCollapseAll},
    };
    El* bar = Div(cx->a)
                  ->FlexRow()
                  ->W(kFill)
                  ->H(26)
                  ->Shrink0()
                  ->ItemsCenter()
                  ->Gap(1)
                  ->PadX(4)
                  ->Bg(th.tokens.list)
                  ->BorderB(1, th.border);
    for (int i = 0; i < (int)dimof(kItems); i++) {
        bar->Child(component::Button::New(cx, Str(kItems[i].id))
                       ->Icon(kItems[i].icon)
                       ->Tooltip(Str(kItems[i].tip))
                       ->Ghost()
                       ->WithSize(UiSize::Small)
                       ->OnClick(Listen(cx, &OnVsTool, (int64_t)kItems[i].act))
                       ->IntoEl());
    }
    return bar;
}

static El* VsRenderExplorer(Ctx* cx, void* data) {
    VsApp* self = (VsApp*)data;
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    El* col = Div(a)->SizeFull()->FlexCol()->Bg(th.tokens.list);
    col->Child(VsExplorerBar(cx));
    El* tree = Div(a)->FlexCol()->Flex1()->MinH(0)->W(kFill)->PadY(4);
    for (int i = 0; i < kRowCount; i++) {
        if (!VsRowVisible(self, i)) {
            continue;
        }
        const VsRow& row = kRows[i];
        bool on = i == self->selected && !row.folder;
        El* el =
            Div(a)
                ->FlexRow()
                ->W(kFill)
                ->H(22)
                ->Shrink0()
                ->ItemsCenter()
                ->Gap(4)
                ->PadL(6.f + 14.f * (float)row.depth)
                ->PadR(8)
                ->Cursor(CursorKind::Pointer)
                ->Bg(on ? th.tokens.listActive : Rgba8(0, 0, 0, 0))
                ->HoverBg(RgbaMix(th.tokens.list.color, th.foreground, 0.06f))
                ->OnClick(Listen(cx, &OnVsRow, (int64_t)i));
        if (row.folder) {
            bool open = (self->openFolders & (1u << i)) != 0;
            el->Child(
                IconEl(a, open ? IconName::ChevronDown : IconName::ChevronRight,
                       14)
                    ->Fg(th.mutedFg));
            el->Child(
                IconEl(a, open ? IconName::FolderOpen : IconName::FolderClosed,
                       14)
                    ->Fg(th.primary));
            el->Child(TextEl(a, Str(row.name))
                          ->Font(12)
                          ->Medium()
                          ->Fg(th.foreground));
        } else {
            el->Child(
                IconEl(a, row.icon, 14)
                    ->Fg(row.doc == VsDocMarkdown ? th.mutedFg : th.primary));
            el->Child(TextEl(a, Str(row.name))
                          ->Font(12)
                          ->Fg(on ? th.listActiveBorder : th.foreground));
        }
        tree->Child(el);
    }
    col->Child(tree);
    return col;
}

static El* VsRenderOutput(Ctx* cx, void* data) {
    VsApp* self = (VsApp*)data;
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    El* col = Div(a)->FlexCol()->W(kFill)->PadX(10)->PadY(4)->Gap(kOutGap)->Bg(
        th.tokens.background);
    int start = (self->logTail - self->logCount + kLogLines) % kLogLines;
    for (int i = 0; i < self->logCount; i++) {
        const char* line = self->log[(start + i) % kLogLines];
        col->Child(TextEl(a, Str(line))
                       ->Font(12)
                       ->H(kOutLineH)
                       ->Fg(th.mutedFg)
                       ->Shrink0());
    }

    // The pane follows its tail: the offset that puts the last line at the
    // bottom, worked out from the rows the pane itself drew. `bottom.size` is
    // the whole dock, so the estimate is an upper bound on the box the rows
    // get — an offset that is a little short of the end rather than past it,
    // which is the failure that shows as blank space.
    float boxH = 120.f;
    if (DockState* s = self->dock.Get(cx)) {
        boxH = s->bottom.size - component::kDockTabBarH;
    }
    float contentH =
        8.f + (float)self->logCount * kOutLineH +
        (float)(self->logCount > 0 ? self->logCount - 1 : 0) * kOutGap;
    float maxOffset = contentH - boxH;
    if (maxOffset < 0) {
        maxOffset = 0;
    }
    float offset = self->outputFollow ? maxOffset : self->outputScroll;

    return Div(a)
        ->SizeFull()
        ->W(kFill)
        ->ClipY()
        ->ScrollY(offset)
        ->ScrollId(HashClickId(StrL("vs-output-scroll")))
        ->OnScroll(Listen(cx, &OnOutputScroll))
        ->Child(col);
}

static El* VsRenderErrors(Ctx* cx, void* data) {
    VsApp* self = (VsApp*)data;
    const Theme& th = ThemeNow(cx->app);
    (void)self;
    return Div(cx->a)
        ->SizeFull()
        ->FlexRow()
        ->ItemsCenter()
        ->JustifyCenter()
        ->Bg(th.tokens.background)
        ->Child(TextEl(cx->a,
                       VsTrS("vs.no_errors_and_no_warnings"))
                    ->Font(12)
                    ->Fg(th.mutedFg));
}

static El* VsRenderProperties(Ctx* cx, void* data) {
    VsApp* self = (VsApp*)data;
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    const VsRow& row = kRows[self->selected];
    El* col = Div(a)->SizeFull()->FlexCol()->PadX(12)->PadY(10)->Gap(6);
    struct Pair {
        const char* k;
        const char* v;
    };
    Pair pairs[] = {
        {VsTrC("vs.file"), row.name},
        {VsTrC("vs.path"), row.folder ? "gpui-kit" : "gpui-kit/…"},
        {VsTrC("vs.toolchain"), "clang-cl 22 / MSVC 14.5"},
        {VsTrC("vs.standard"), "C++20"},
        {VsTrC("vs.target"), "Windows x64"},
    };
    for (int i = 0; i < (int)dimof(pairs); i++) {
        El* line = Div(a)->FlexRow()->W(kFill)->Gap(8)->ItemsCenter();
        line->Child(Div(a)->W(64)->Shrink0()->Child(
            TextEl(a, Str(pairs[i].k))->Font(12)->Fg(th.mutedFg)));
        line->Child(TextEl(a, Str(pairs[i].v))->Font(12)->Fg(th.foreground));
        col->Child(line);
    }
    return col;
}

// README.md, editable. The highlighter needs a height for the same reason the
// code pane does: with none it drops both the scroller that binds the input
// (nothing can be typed) and the viewH the rows are virtualized against
// (scrolling draws blanks).
static El* VsRenderMarkdown(Ctx* cx, void* data) {
    VsApp* self = (VsApp*)data;
    const Theme& th = ThemeNow(cx->app);
    Arena* a = cx->a;
    El* box = Div(a)->Flex1()->MinH(0)->W(kFill)->FlexCol();
    box->BoundsOut(&self->mdBox);
    component::Highlighter* ed =
        component::Highlighter::New(cx, StrL("vs-md"), &self->md)
            ->Language(StrL("markdown"))
            ->ActiveLine();
    ed->H(self->mdBox.h > 0 ? self->mdBox.h : 480.f);
    return Div(a)
        ->SizeFull()
        ->FlexCol()
        ->W(kFill)
        ->Bg(th.tokens.background)
        ->Child(box->Child(ed->IntoEl()));
}

// The rendered README, kept as a tab of its own so the document can be both
// written and read. It re-parses from the editor's own text, so what the
// preview shows is what the Markdown tab holds.
static El* VsRenderPreview(Ctx* cx, void* data) {
    VsApp* self = (VsApp*)data;
    Arena* a = cx->a;
    if (!self->mdView.IsValid()) {
        self->mdView = TextViewState::Markdown(cx->app, self->mdText);
    }
    self->mdView.Get(cx)->SetText(InputValue(&self->md), cx->app, cx->win);
    El* doc = component::TextView::New(cx, self->mdView)
                  ->Selectable()
                  ->OnLink(Listen(cx, &OnVsLink))
                  ->IntoEl();
    return Div(a)
        ->SizeFull()
        ->FlexCol()
        ->W(kFill)
        ->ClipY()
        ->ScrollY(self->mdScroll)
        ->ScrollId(HashClickId(StrL("vs-md-scroll")))
        ->OnScroll(Listen(cx, &OnDocScroll, 0))
        ->Child(Div(a)->FlexCol()->W(kFill)->PadX(18)->PadY(14)->Child(doc));
}

// style.css, editable. The pane used to render the stylesheet through the
// HTML parser, which is why it never looked like CSS — it is a text document
// like any other, and the highlighter knows it by name.
static El* VsRenderCss(Ctx* cx, void* data) {
    VsApp* self = (VsApp*)data;
    const Theme& th = ThemeNow(cx->app);
    Arena* a = cx->a;
    El* box = Div(a)->Flex1()->MinH(0)->W(kFill)->FlexCol();
    box->BoundsOut(&self->cssBox);
    component::Highlighter* ed =
        component::Highlighter::New(cx, StrL("vs-css"), &self->css)
            ->Language(StrL("css"))
            ->ActiveLine();
    ed->H(self->cssBox.h > 0 ? self->cssBox.h : 480.f);
    return Div(a)
        ->SizeFull()
        ->FlexCol()
        ->W(kFill)
        ->Bg(th.tokens.background)
        ->Child(box->Child(ed->IntoEl()));
}

static El* VsRenderCode(Ctx* cx, void* data) {
    VsApp* self = (VsApp*)data;
    const Theme& th = ThemeNow(cx->app);
    Arena* a = cx->a;
    El* col = Div(a)->SizeFull()->FlexCol()->W(kFill)->Bg(th.tokens.background);
    col->Child(Div(a)
                   ->FlexRow()
                   ->W(kFill)
                   ->H(24)
                   ->Shrink0()
                   ->ItemsCenter()
                   ->PadX(10)
                   ->Gap(6)
                   ->Bg(th.tokens.tabBar)
                   ->BorderB(1, th.border)
                   ->Child(IconEl(a, IconName::File, 13)->Fg(th.mutedFg))
                   ->Child(TextEl(a, Str(self->codeTitle))
                               ->Font(12)
                               ->Fg(th.foreground)));
    // The box the rows scroll in is measured, because the height the
    // highlighter wants is a number and this pane's is whatever the dock
    // left over. BoundsOut is one frame stale, so the first frame falls back
    // to a plausible height rather than to 0 — 0 is the "grow to fit the
    // document" spelling, which is what took the scroller away.
    // FlexCol, because the highlighter's scroller is given a height: on a
    // row主轴 that height is the cross axis and the box does not hand the
    // editor the strip it asked for.
    El* box = Div(a)->Flex1()->MinH(0)->W(kFill)->FlexCol();
    box->BoundsOut(&self->codeBox);
    component::Highlighter* ed =
        component::Highlighter::New(cx, StrL("vs-code"), &self->code)
            ->Language(StrL("cpp"))
            ->ActiveLine();
    ed->H(self->codeBox.h > 0 ? self->codeBox.h : 480.f);
    col->Child(box->Child(ed->IntoEl()));
    return col;
}

// ─── the workspace ─────────────────────────────────────────────────────────
static void VsSeedDock(VsApp* self, Ctx* cx) {
    self->dock = EntityNewState<DockState>(cx->app);
    DockState* s = self->dock.Get(cx);
    if (!s) {
        return;
    }
    s->onEvent = Listen(cx, &OnDockEvent);
    s->hasVersion = true;
    s->version = 1;

    DockPanelDef def = {};
    def.name = StrL("explorer");
    def.title = VsTrS("vs.solution_explorer");
    def.render = VsRenderExplorer;
    def.data = (void*)self;
    def.closable = false;
    self->pExplorer = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("output");
    def.title = VsTrS("vs.output");
    def.render = VsRenderOutput;
    def.data = (void*)self;
    def.closable = false;
    self->pOutput = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("errors");
    def.title = VsTrS("vs.error_list");
    def.render = VsRenderErrors;
    def.data = (void*)self;
    def.closable = false;
    self->pErrors = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("properties");
    def.title = VsTrS("vs.properties");
    def.render = VsRenderProperties;
    def.data = (void*)self;
    def.closable = false;
    self->pProperties = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("readme");
    def.title = StrL("README.md");
    def.render = VsRenderMarkdown;
    def.data = (void*)self;
    def.closable = false;
    self->pMd = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("style");
    def.title = StrL("style.css");
    def.render = VsRenderCss;
    def.data = (void*)self;
    def.closable = false;
    self->pHtml = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("main.cpp");
    def.title = StrL("main.cpp");
    def.render = VsRenderCode;
    def.data = (void*)self;
    def.closable = false;
    self->pCode = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("preview");
    def.title = VsTrS("vs.preview");
    def.render = VsRenderPreview;
    def.data = (void*)self;
    def.closable = false;
    self->pPreview = DockAddPanelDef(s, def);

    // Documents in the middle, one tab each, the way an editor's document
    // well holds them.
    //
    // Each group is wrapped in a one-child split. A tab group that is a root
    // has nothing above it to be moved out of, so base locks it — TabPanel::
    // is_locked is "the zoomed group, or a root with no split above it" — and
    // its tabs can neither be dragged nor dropped on. A split is what gives a
    // group the parent that makes it a movable panel, which is why
    // examples/story/dock.cpp wraps its bottom dock the same way.
    int centerTabs = DockNewTabs(s);
    DockTabsAdd(s, centerTabs, self->pMd);
    DockTabsAdd(s, centerTabs, self->pHtml);
    DockTabsAdd(s, centerTabs, self->pCode);
    DockTabsAdd(s, centerTabs, self->pPreview);
    int center = DockNewSplit(s, Axis::Vertical);
    DockSplitAdd(s, center, centerTabs, 0);
    s->center = center;

    // Solution Explorer on the left.
    int leftTabs = DockNewTabs(s);
    DockTabsAdd(s, leftTabs, self->pExplorer);
    int left = DockNewSplit(s, Axis::Vertical);
    DockSplitAdd(s, left, leftTabs, 0);
    s->left.node = left;
    s->left.size = 240;

    // Output and Error List share the bottom dock, as they do in VS.
    int bottomTabs = DockNewTabs(s);
    DockTabsAdd(s, bottomTabs, self->pOutput);
    DockTabsAdd(s, bottomTabs, self->pErrors);
    int bottom = DockNewSplit(s, Axis::Vertical);
    DockSplitAdd(s, bottom, bottomTabs, 0);
    s->bottom.node = bottom;
    s->bottom.size = 190;

    // Properties on the right.
    int rightTabs = DockNewTabs(s);
    DockTabsAdd(s, rightTabs, self->pProperties);
    int right = DockNewSplit(s, Axis::Vertical);
    DockSplitAdd(s, right, rightTabs, 0);
    s->right.node = right;
    s->right.size = 240;

    component::DockSkin::New(self->dock)
        .SetCloseButtonVisible(cx->app, cx->win, true);
    component::DockSkin::New(self->dock)
        .SetToggleButtonVisible(cx->app, cx->win, true);
    // Dragging a tab out of the workspace floats it, which is what the dock
    // does in Visual Studio. Off by default in base, because a ported page's
    // drags should keep behaving as they did; a VS-shaped one turns it on.
    s->floatEnabled = true;
}

// The dock's own panel render callback runs for the group's active tab only,
// so asking the tree which panel is active is what decides where the keyboard
// goes this frame — the way every other example points win->input at whatever
// its page is editing.
static bool VsPanelIsActive(VsApp* self, Ctx* cx, int panelIx) {
    DockState* s = self->dock.Get(cx);
    if (!s || panelIx < 0) {
        return false;
    }
    int node = DockNodeOfPanel(s, panelIx);
    if (node < 0 || !DockNodeVisible(s, node)) {
        return false;
    }
    int ix = DockActiveIx(s, node);
    if (ix < 0 || ix >= len(s->nodes[node].panel)) {
        return false;
    }
    return s->nodes[node].panel[ix] == panelIx;
}

// ─── the workspace's own dock appearance ───────────────────────────────────
// The themed skin is the tree's, and a page that wants the workspace to look
// like Visual Studio's is exactly the case its renderer table is a struct of
// function pointers for. Two hooks differ from the themed ones: the drop zone
// and the thing that follows the pointer.
//
// VS paints a drop zone as the half of the target it would take, in the accent
// colour, with a solid border — not the flat wash the themed skin uses, which
// is what makes it read as a zone rather than a hover. Base hands the hook the
// box, already sprung between zones, so the shape is all that is left.
//
// The fill must be genuinely translucent, like the standalone dock example's
// Accent@0x33: mixing the border blue into the background produced an opaque
// block that hid the editor underneath. A real alpha keeps the panel readable
// through the placeholder while the border still marks the exact drop zone.
static El* VsDropIndicator(Ctx* cx, void*, Bounds) {
    const Theme& th = ThemeNow(cx->app);
    return Div(cx->a)
        ->Bg(RgbaOpacity(th.dragBorder, 0x33 / 255.f))
        ->Border(2, th.dragBorder)
        ->Radius(3);
}

// VS drags the tab itself: a small titled chip, on the tab's own surface with
// an accent edge, which is what says "this is the tab you picked up".
static El* VsDragPreview(Ctx* cx, void*, const DockPanelDef* def) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    Str label = def ? (len(def->tabName) > 0 ? def->tabName : def->title)
                    : StrL("");
    return Div(a)
        ->FlexRow()
        ->ItemsCenter()
        ->Gap(6)
        ->Shrink0()
        ->PadX(10)
        ->PadY(4)
        ->Radius(3)
        ->Bg(th.tokens.background)
        ->Border(1, th.dragBorder)
        ->Child(IconEl(a, IconName::File, 13)->Fg(th.dragBorder))
        ->Child(TextEl(a, label)->Font(12)->Fg(th.foreground));
}

// The themed table with those two replaced. Everything else — the frame, the
// tab bar, the split handles, the dock chrome, a float's own title strip — is
// the themed skin's, so this stays a page's refinement rather than a second
// skin to keep in step.
static const DockRenderer& VsDockRenderer() {
    static DockRenderer r;
    static bool inited = false;
    if (!inited) {
        inited = true;
        component::DockSkin themed;
        r = *themed.Renderer();
        r.dropIndicator = VsDropIndicator;
        r.dragPreview = VsDragPreview;
    }
    return r;
}

// ─── the window ────────────────────────────────────────────────────────────
El* VsApp::Render(VsApp* self, Ctx* cx) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);

    if (!self->seeded) {
        self->seeded = true;
        self->mdView = TextViewState::Markdown(cx->app, self->mdText);
        VsSeedDock(self, cx);
        // A build's worth of lines, so the Output pane opens on something and
        // the pane's tail following can be seen to work.
        VsWrite(self, VsTrS("vs.gpui_kit_visual_studio_simulator_started"));
        VsWrite(self, VsTrS("vs.build_started_project_gpui_kit_configuration_release_x64"));
        VsWrite(self, StrL("1>gpui.cpp"));
        VsWrite(self, VsTrS("vs.1_time_elapsed_00_00_12_48"));
        VsWrite(self, StrL("1>gpui-kit.lib -> build\\Release\\gpui-kit.lib"));
        VsWrite(self, VsTrS("vs.build_1_succeeded_0_failed_0_skipped"));
        VsWrite(self, VsTrS("vs.tip_click_a_file_on_the_left_drag_a_tab_or_open_the_view_menu"));
    }

    // The search box owns the keyboard while it has focus; otherwise the
    // document whose tab is on screen does. Each document is its own editor
    // state, so only that one is focused — the others keep their carets.
    bool mdActive = VsPanelIsActive(self, cx, self->pMd);
    bool cssActive = VsPanelIsActive(self, cx, self->pHtml);
    bool codeActive = VsPanelIsActive(self, cx, self->pCode);
    // Focus follows the tab, but it is handed over once when the tab changes
    // rather than assigned every frame. Writing `focused` behind the
    // framework's back is what a drag reads through win->input: the press
    // calls InputFocus, and a state whose flag is overwritten on the next
    // frame never keeps the selection that drag started.
    int activeDoc = codeActive ? self->pCode
                    : mdActive ? self->pMd
                    : cssActive ? self->pHtml
                                : -1;
    if (activeDoc >= 0 && activeDoc != self->lastDoc &&
        !self->search.focused) {
        InputState* take = codeActive ? &self->code
                           : mdActive ? &self->md
                                      : &self->css;
        InputFocus(take, cx);
    }
    self->lastDoc = activeDoc;
    if (self->search.focused) {
        cx->win->input = &self->search;
    } else if (self->code.focused) {
        cx->win->input = &self->code;
    } else if (self->md.focused) {
        cx->win->input = &self->md;
    } else if (self->css.focused) {
        cx->win->input = &self->css;
    } else {
        cx->win->input = nullptr;
    }

    El* area = DockArea::New(cx, StrL("vs-dock"), self->dock, &VsDockRenderer());

    component::StatusBar* status = component::StatusBar::New(cx);
    status->Left(Str(self->status));
    // The element tree outlives this function, so the right-hand text is
    // copied onto the frame arena rather than left pointing at this stack.
    // VS's own bar reads `Ln 12, Col 34` and then the file's encoding and
    // language; the caret is the editor's when it is the one on screen.
    char right[224];
    InputState* doc = codeActive ? &self->code
                      : mdActive ? &self->md
                      : cssActive ? &self->css
                                  : nullptr;
    const char* lang = codeActive ? "C++" : mdActive ? "Markdown" : "CSS";
    if (doc) {
        RopePoint at = InputCursorPosition(doc);
        snprintf(right, sizeof(right),
                 VsTrC("vs.ln_col_utf_8"),
                 at.row + 1, at.column + 1, kRows[self->selected].name,
                 VsTrC(self->dark ? "vs.dark" : "vs.light"), lang);
    } else {
        snprintf(right, sizeof(right), "%s    UTF-8    %s",
                 kRows[self->selected].name,
                 VsTrC(self->dark ? "vs.dark" : "vs.light"));
    }
    status->Right(StrDup(a, Str(right)));

    El* root = Div(a)
                   ->FlexCol()
                   ->SizeFull()
                   ->Bg(th.tokens.background)
                   ->Child(VsTitleBar(cx, self))
                   ->Child(VsToolbar(cx))
                   ->Child(Div(a)->Flex1()->MinH(0)->W(kFill)->Child(area))
                   ->Child(status->IntoEl());

    root->OnAction(VsActNew, Listen(cx, &OnVsAction));
    root->OnAction(VsActOpen, Listen(cx, &OnVsAction));
    root->OnAction(VsActSave, Listen(cx, &OnVsAction));
    root->OnAction(VsActSaveAs, Listen(cx, &OnVsAction));
    root->OnAction(VsActRecentMain, Listen(cx, &OnVsAction));
    root->OnAction(VsActRecentReadme, Listen(cx, &OnVsAction));
    root->OnAction(VsActExit, Listen(cx, &OnVsAction));
    root->OnAction(VsActUndo, Listen(cx, &OnVsAction));
    root->OnAction(VsActRedo, Listen(cx, &OnVsAction));
    root->OnAction(VsActCut, Listen(cx, &OnVsAction));
    root->OnAction(VsActCopy, Listen(cx, &OnVsAction));
    root->OnAction(VsActPaste, Listen(cx, &OnVsAction));
    root->OnAction(VsActSelectAll, Listen(cx, &OnVsAction));
    root->OnAction(VsActFind, Listen(cx, &OnVsAction));
    root->OnAction(VsActExplorer, Listen(cx, &OnVsAction));
    root->OnAction(VsActOutput, Listen(cx, &OnVsAction));
    root->OnAction(VsActProperties, Listen(cx, &OnVsAction));
    root->OnAction(VsActTheme, Listen(cx, &OnVsAction));
    root->OnAction(VsActRounded, Listen(cx, &OnVsAction));
    root->OnAction(VsActLang, Listen(cx, &OnVsAction));
    root->OnAction(VsActCloseAllDocs, Listen(cx, &OnVsAction));
    root->OnAction(VsActFloatDoc, Listen(cx, &OnVsAction));
    root->OnAction(VsActDockAll, Listen(cx, &OnVsAction));
    root->OnAction(VsActRefresh, Listen(cx, &OnVsAction));
    root->OnAction(VsActCollapseAll, Listen(cx, &OnVsAction));
    root->OnAction(VsActBuild, Listen(cx, &OnVsAction));
    root->OnAction(VsActRebuild, Listen(cx, &OnVsAction));
    root->OnAction(VsActClean, Listen(cx, &OnVsAction));
    root->OnAction(VsActRun, Listen(cx, &OnVsAction));
    root->OnAction(VsActDebug, Listen(cx, &OnVsAction));
    root->OnAction(VsActAbout, Listen(cx, &OnVsAction));
    root->OnAction(VsActDocs, Listen(cx, &OnVsAction));
    return root;
}

// Everything a window needs to start in the current language: the document
// bodies and the editor placeholders. The first window calls this, and so does
// the language-switch action when it builds the replacement window.
static void VsInitState(App* app, VsApp* self) {
    (void)app;
    const VsRow& readme = kRows[7];
    const VsRow& css = kRows[6];
    const VsRow& mainCpp = kRows[2];
    const char* readmeBody = VsBody(readme);
    const char* cssBody = VsBody(css);

    self->mdText = Str(readmeBody, (int)strlen(readmeBody));
    self->htmlText = Str(cssBody, (int)strlen(cssBody));
    // Every document in the well is an editor, so each holds an InputState
    // of its own. Markdown wraps at the pane's edge, the way a prose editor
    // does; the stylesheet and the code do not.
    self->md.kind = InputKind::Editor;
    self->md.mode.kind = LayoutModeKind::CodeEditor;
    self->md.mode.tabSize = 2;
    self->md.mode.lineNumber = true;
    self->md.softWrap = true;
    InputSetValue(&self->md, self->mdText);
    self->css.kind = InputKind::Editor;
    self->css.mode.kind = LayoutModeKind::CodeEditor;
    self->css.mode.tabSize = 2;
    self->css.mode.lineNumber = true;
    InputSetValue(&self->css, self->htmlText);
    self->code.kind = InputKind::Editor;
    self->code.mode.kind = LayoutModeKind::CodeEditor;
    self->code.mode.tabSize = 4;
    self->code.mode.lineNumber = true;
    InputSetPlaceholder(&self->code,
                        VsTrS("vs.type_code_here_ime_input_is_supported"));
    InputSetValue(&self->code, Str(VsBody(mainCpp)));
    self->search.kind = InputKind::Input;
    InputSetPlaceholder(&self->search,
                        VsTrS("vs.search_ctrl_q"));
    snprintf(self->status, sizeof(self->status), "%s", VsTrC("vs.ready"));
}

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    component::Init(app);
    ThemeSet(app, ThemeMode::Light);
    // Resource files decide which language the first window starts in. The
    // system's preferred locale is only a request: a locale without a file
    // is skipped and English remains the fallback.
    VsLocaleInit();

    Entity<VsApp> view = EntityNew<VsApp>(app);
    VsInitState(app, view.Get(app));

    WinOpts opts = {};
    // The title bar is the application's: it draws the icon, the menus and the
    // tool bar, and the runtime fills it with the window's own buttons.
    opts.clientTitleBar = true;
    Window* win = KitOpenWindow(
        app, VsTrS("vs.gpui_kit_vs_simulator"), 1360,
        880, view.id, opts);
    (void)win;

    int rc = AppRun(app);
    AppFree(app);
    return rc;
}
