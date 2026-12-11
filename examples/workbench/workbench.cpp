/* A localized editing workspace with movable tools, document tabs and previews.
 */

#include "gpui.h"
using namespace gpui;

// The asset bundle supplies a borrowed catalogue for the lifetime of the app.
struct WorkbenchCatalogue {
    Arena* arena = ArenaNew();
    Vec<component::LocaleRow> rows;
    Vec<uint8_t> loaded;

    ~WorkbenchCatalogue() {
        component::LocaleCatalogueSet(nullptr, 0);
        ArenaDelete(arena);
    }
};

struct WorkbenchTranslation {
    const char* key = nullptr;
    const char** values = nullptr;
};

static Str WorkbenchTrS(const char* key) {
    return component::Tr(key);
}

static const char* WorkbenchTrC(const char* key) {
    return component::Tr(key).s;
}

static TempStr WorkbenchFormatTemp(const char* key, const char* name,
                                   Str value) {
    component::TrArg arg{name, value};
    return component::TrFmtTemp(key, &arg, 1);
}

static const char* DecodeWorkbenchValue(Arena* arena, Str value) {
    char* out = (char*)Alloc(arena, len(value) + 1);
    if (!out) return nullptr;
    int pos = 0;
    for (int i = 0; i < len(value); i++) {
        char c = value.s[i];
        if (c == '\\' && i + 1 < len(value)) {
            char escaped = value.s[i + 1];
            switch (escaped) {
                case 'n':
                    c = '\n';
                    i++;
                    break;
                case 'r':
                    c = '\r';
                    i++;
                    break;
                case 't':
                    c = '\t';
                    i++;
                    break;
                case '\\':
                    i++;
                    break;
            }
        }
        out[pos++] = c;
    }
    out[pos] = 0;
    return out;
}

static WorkbenchTranslation* FindOrAddTranslation(
    Arena* arena, Vec<WorkbenchTranslation>& translations, Str key,
    int localeCount) {
    for (WorkbenchTranslation& row : translations) {
        if (StrEq(key, row.key)) return &row;
    }
    const char** values =
        (const char**)Alloc(arena, localeCount * (int)sizeof(const char*));
    const char* name = StrDup(arena, key).s;
    if (!values || !name) return nullptr;
    memset(values, 0, (size_t)localeCount * sizeof(const char*));
    if (!VecAppend(translations, WorkbenchTranslation{name, values})) {
        return nullptr;
    }
    return &translations[len(translations) - 1];
}

static bool LoadWorkbenchLocale(WorkbenchCatalogue* catalogue,
                                Vec<WorkbenchTranslation>& translations,
                                int locale) {
    TempStr path = fmt("workbench/locales/%s.txt", component::LocaleAt(locale));
    Str text = AssetsLoadTextTemp(path);
    bool loaded = false;
    while (len(text) > 0) {
        int length = StrFind(text, StrL("\n"));
        if (length < 0) length = len(text);
        Str line = StrTrimAscii(Str(text.s, length));
        int advance = length < len(text) ? length + 1 : length;
        text = Str(text.s + advance, len(text) - advance);
        if (!len(line) || line.s[0] == '#') continue;
        int delimiter = StrFind(line, StrL("="));
        if (delimiter <= 0) continue;
        Str key = StrTrimAscii(Str(line.s, delimiter));
        Str value = StrTrimAscii(
            Str(line.s + delimiter + 1, len(line) - delimiter - 1));
        WorkbenchTranslation* row = FindOrAddTranslation(
            catalogue->arena, translations, key, len(catalogue->loaded));
        if (!row) return false;
        row->values[locale] = DecodeWorkbenchValue(catalogue->arena, value);
        if (!row->values[locale]) return false;
        loaded = true;
    }
    return loaded;
}

static bool WorkbenchLocaleInit(App* app) {
    auto* catalogue = AppGlobalEnsure<WorkbenchCatalogue>(app);
    if (!catalogue->arena ||
        !VecResize(catalogue->loaded, component::LocaleCount())) {
        return false;
    }
    Vec<WorkbenchTranslation> translations;
    for (int i = 0; i < len(catalogue->loaded); i++) {
        catalogue->loaded[i] = LoadWorkbenchLocale(catalogue, translations, i);
    }
    if (!catalogue->loaded[0]) return false;
    for (const WorkbenchTranslation& row : translations) {
        if (!VecAppend(catalogue->rows,
                       component::LocaleRow{row.key, row.values})) {
            return false;
        }
    }
    component::LocaleCatalogueSet(catalogue->rows.els, len(catalogue->rows));
    Str preferred = PlatPreferredLocaleTemp();
    int locale = component::LocaleIndex(preferred);
    if ((locale < 0 || !catalogue->loaded[locale]) &&
        StrStartsWith(preferred, StrL("zh"))) {
        locale = component::LocaleIndex(StrL("zh-CN"));
    }
    if (locale < 0 || !catalogue->loaded[locale]) locale = 0;
    return component::LocaleSet(component::LocaleAt(locale));
}

static bool WorkbenchNextLocale(App* app) {
    const auto* catalogue = AppGlobalGet<WorkbenchCatalogue>(app);
    if (!catalogue) return false;
    int current = component::LocaleIndex(component::LocaleNow());
    int count = len(catalogue->loaded);
    for (int step = 1; step < count; step++) {
        int locale = (current + step) % count;
        if (catalogue->loaded[locale]) {
            return component::LocaleSet(component::LocaleAt(locale));
        }
    }
    return false;
}

enum : uint32_t {
    WorkbenchActNew = 1,
    WorkbenchActOpen,
    WorkbenchActSave,
    WorkbenchActSaveAs,
    WorkbenchActRecentMain,
    WorkbenchActRecentReadme,
    WorkbenchActExit,

    WorkbenchActUndo = 20,
    WorkbenchActRedo,
    WorkbenchActCut,
    WorkbenchActCopy,
    WorkbenchActPaste,
    WorkbenchActSelectAll,
    WorkbenchActFind,

    WorkbenchActExplorer = 40,
    WorkbenchActOutput,
    WorkbenchActProperties,
    WorkbenchActTheme,
    WorkbenchActCloseAllDocs,
    WorkbenchActFloatDoc,
    WorkbenchActDockAll,
    WorkbenchActRefresh,
    WorkbenchActCollapseAll,
    WorkbenchActRounded,
    WorkbenchActLang,

    WorkbenchActBuild = 60,
    WorkbenchActRebuild,
    WorkbenchActClean,
    WorkbenchActRun,
    WorkbenchActDebug,

    WorkbenchActAbout = 80,
    WorkbenchActDocs,

    WorkbenchActMinimize = 90,
    WorkbenchActMaximize,
    WorkbenchActCloseWindow,
};

// the sample solution the Explorer lists.
// `parent` is the row this one hangs under, which is what makes collapsing a
// folder hide its whole subtree; -1 is a root. `depth` is only for the
// indent. A file names the document its contents belong to.

enum WorkbenchDocKind : uint8_t {
    WorkbenchDocMarkdown,
    WorkbenchDocHtml,
    WorkbenchDocCode,
};

struct WorkbenchRow {
    const char* name;
    IconName icon;
    int8_t depth;
    bool folder;
    int8_t parent;
    uint8_t doc;
    const char* bodyKey;
};

static const WorkbenchRow kRows[] = {
    {"gpui-kit", IconName::FolderOpen, 0, true, -1, WorkbenchDocCode, nullptr},
    {"src", IconName::FolderClosed, 1, true, 0, WorkbenchDocCode, nullptr},
    {"main.cpp", IconName::File, 2, false, 1, WorkbenchDocCode,
     "workbench.doc.maincpp"},
    {"app.h", IconName::File, 2, false, 1, WorkbenchDocCode,
     "workbench.doc.apph"},
    {"ui.cpp", IconName::File, 2, false, 1, WorkbenchDocCode,
     "workbench.doc.uicpp"},
    {"assets", IconName::FolderClosed, 1, true, 0, WorkbenchDocCode, nullptr},
    {"style.css", IconName::FileText, 2, false, 5, WorkbenchDocHtml,
     "workbench.doc.css"},
    {"README.md", IconName::FileText, 1, false, 0, WorkbenchDocMarkdown,
     "workbench.doc.readme"},
    {"build.ts", IconName::File, 1, false, 0, WorkbenchDocCode,
     "workbench.doc.build"},
};
static const int kRowCount = (int)dimof(kRows);

// A document body is just another resource key. File names stay the same in
// both languages, and a row without a document has no key.
static const char* WorkbenchBody(const WorkbenchRow& row) {
    return row.bodyKey ? WorkbenchTrC(row.bodyKey) : "";
}

// The folders open on the first frame: rows 0, 1 and 5.
static const uint32_t kOpenFolders = (1u << 0) | (1u << 1) | (1u << 5);

// state.
static const int kLogLines = 64;
static const int kLogLineMax = 256;
// The Output pane's rows, in DIPs. The pane computes its own follow offset
// from these, because nothing in the frame tells a view how tall its scroll
// box came out.
static const float kOutLineH = 17.f;
static const float kOutGap = 2.f;

struct WorkbenchApp {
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
    Str cssText = {};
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
    bool rounded = true;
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

    static El* Render(WorkbenchApp* self, Ctx* cx);
};

// Output.
static void WorkbenchWrite(WorkbenchApp* self, Str line) {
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

// WorkbenchSay: the status bar's left half, and one line of Output.
static void WorkbenchSay(WorkbenchApp* self, Ctx* cx, Str what,
                         component::NotificationType kind, bool notify) {
    int n = len(what);
    if (n > (int)sizeof(self->status) - 1) {
        n = (int)sizeof(self->status) - 1;
    }
    memcpy(self->status, what.s, (size_t)n);
    self->status[n] = 0;
    WorkbenchWrite(self, what);
    if (notify) {
        WindowPushNotification(cx, kind, what);
    }
}

static void WorkbenchInfo(WorkbenchApp* self, Ctx* cx, Str what) {
    WorkbenchSay(self, cx, what, component::NotificationType::Info, true);
}

// the workspace tree.
static bool WorkbenchRowVisible(WorkbenchApp* self, int i) {
    for (int p = kRows[i].parent; p >= 0; p = kRows[p].parent) {
        if (!(self->openFolders & (1u << p))) {
            return false;
        }
    }
    return true;
}

static void WorkbenchSelectPanel(WorkbenchApp* self, Ctx* cx, int panelIx) {
    if (panelIx < 0) {
        return;
    }
    DockState* s = self->dock.Get(cx);
    if (s && panelIx < len(s->panels)) {
        DockSelectPanel(s, cx, s->panels[panelIx].id);
    }
}

// Opening a file is: remember it, bring its document forward, and load it.
static void WorkbenchOpenRow(WorkbenchApp* self, Ctx* cx, int i) {
    const WorkbenchRow& row = kRows[i];
    if (row.folder) {
        self->openFolders ^= 1u << i;
        char buf[128];
        snprintf(buf, sizeof(buf), "%s %s",
                 self->openFolders & (1u << i)
                     ? WorkbenchTrC("workbench.expanded")
                     : WorkbenchTrC("workbench.collapsed"),
                 row.name);
        WorkbenchInfo(self, cx, Str(buf));
        return;
    }
    self->selected = i;
    switch (row.doc) {
        case WorkbenchDocMarkdown:
            WorkbenchSelectPanel(self, cx, self->pMd);
            break;
        case WorkbenchDocHtml:
            WorkbenchSelectPanel(self, cx, self->pHtml);
            break;
        default:
            InputSetValue(&self->code, Str(WorkbenchBody(row)));
            WorkbenchSelectPanel(self, cx, self->pCode);
            break;
    }
    snprintf(self->codeTitle, sizeof(self->codeTitle), "%s", row.name);
    WorkbenchInfo(
        self, cx,
        WorkbenchFormatTemp("workbench.opened", "file", Str(row.name)));
}

static void OnWorkbenchRow(WorkbenchApp* self, Ctx* cx, const ClickEvent*,
                           int64_t ix) {
    WorkbenchOpenRow(self, cx, (int)ix);
    Notify(cx);
}

// commands.
static void WorkbenchDispatch(WorkbenchApp* self, Ctx* cx, uint32_t action) {
    DockState* s = self->dock.Get(cx);
    switch (action) {
        case WorkbenchActNew:
            WorkbenchInfo(
                self, cx,
                WorkbenchTrS(
                    "workbench.new_file_this_example_has_no_file_system"));
            break;
        case WorkbenchActOpen:
            WorkbenchInfo(
                self, cx,
                WorkbenchTrS(
                    "workbench.open_file_click_a_file_in_solution_explorer"));
            break;
        case WorkbenchActSave:
            WorkbenchSay(self, cx,
                         WorkbenchFormatTemp("workbench.saved", "file",
                                             Str(self->codeTitle)),
                         component::NotificationType::Success, true);
            break;
        case WorkbenchActSaveAs:
            WorkbenchInfo(self, cx, WorkbenchTrS("workbench.save_as"));
            break;
        case WorkbenchActRecentMain:
            WorkbenchOpenRow(self, cx, 2);
            break;
        case WorkbenchActRecentReadme:
            WorkbenchOpenRow(self, cx, 7);
            break;
        case WorkbenchActExit:
            WorkbenchInfo(self, cx,
                          WorkbenchTrS("workbench.exit_close_the_window"));
            AppClose(cx->win);
            return;
        case WorkbenchActUndo:
            WorkbenchInfo(self, cx, WorkbenchTrS("workbench.undo"));
            break;
        case WorkbenchActRedo:
            WorkbenchInfo(self, cx, WorkbenchTrS("workbench.redo"));
            break;
        case WorkbenchActCut:
            WorkbenchInfo(self, cx, WorkbenchTrS("workbench.cut"));
            break;
        case WorkbenchActCopy:
            WorkbenchInfo(self, cx, WorkbenchTrS("workbench.copy"));
            break;
        case WorkbenchActPaste:
            WorkbenchInfo(self, cx, WorkbenchTrS("workbench.paste"));
            break;
        case WorkbenchActSelectAll:
            WorkbenchInfo(self, cx, WorkbenchTrS("workbench.select_all"));
            break;
        case WorkbenchActFind:
            WorkbenchInfo(self, cx, WorkbenchTrS("workbench.find"));
            break;
        case WorkbenchActExplorer:
            if (s) {
                DockToggleSide(s, cx, DockPlacement::Right);
            }
            WorkbenchInfo(
                self, cx,
                WorkbenchTrS("workbench.show_hide_solution_explorer"));
            break;
        case WorkbenchActOutput:
            if (s) {
                DockToggleSide(s, cx, DockPlacement::Bottom);
            }
            WorkbenchInfo(self, cx, WorkbenchTrS("workbench.show_hide_output"));
            break;
        case WorkbenchActProperties:
            if (s) {
                DockToggleSide(s, cx, DockPlacement::Left);
            }
            WorkbenchInfo(self, cx,
                          WorkbenchTrS("workbench.show_hide_properties"));
            break;
        case WorkbenchActTheme:
            self->dark = !self->dark;
            ThemeSet(cx->app, self->dark ? ThemeMode::Dark : ThemeMode::Light);
            WorkbenchInfo(
                self, cx,
                self->dark ? WorkbenchTrS("workbench.switched_to_dark_theme")
                           : WorkbenchTrS("workbench.switched_to_light_theme"));
            break;
        case WorkbenchActRounded: {
            self->rounded = !self->rounded;
            // A rounded window needs a real radius on the theme: the border,
            // the root surface and the title bar all read windowRadius every
            // frame. 0 squares them all again.
            ThemeSetWindowRadius(cx->app, self->rounded ? 10.f : 0.f);
            WorkbenchInfo(
                self, cx,
                self->rounded
                    ? WorkbenchTrS("workbench.rounded_window_enabled")
                    : WorkbenchTrS("workbench.switched_to_square_corners"));
            break;
        }
        case WorkbenchActLang:
            if (!WorkbenchNextLocale(cx->app)) {
                WorkbenchInfo(
                    self, cx,
                    WorkbenchTrS(
                        "workbench.no_other_language_resource_available"));
                break;
            }
            if (s) {
                s->panels[self->pExplorer]
                    .title = WorkbenchTrS("workbench.solution_explorer");
                s->panels[self->pOutput]
                    .title = WorkbenchTrS("workbench.output");
                s->panels[self->pErrors]
                    .title = WorkbenchTrS("workbench.error_list");
                s->panels[self->pProperties]
                    .title = WorkbenchTrS("workbench.properties");
                s->panels[self->pPreview]
                    .title = WorkbenchTrS("workbench.preview");
                NotifyEntity(cx->app, self->dock.id, cx->win);
            }
            InputSetPlaceholder(
                &self->code,
                WorkbenchTrS(
                    "workbench.type_code_here_ime_input_is_supported"));
            InputSetPlaceholder(&self->search,
                                WorkbenchTrS("workbench.search_ctrl_q"));
            AppSetTitle(cx->win, WorkbenchTrS("workbench.window_title"));
            WorkbenchInfo(self, cx, WorkbenchTrS("workbench.language_changed"));
            break;
        case WorkbenchActCloseAllDocs:
            WorkbenchInfo(self, cx,
                          WorkbenchTrS("workbench.close_all_documents_tabs_are_"
                                       "fixed_in_this_example"));
            break;
        case WorkbenchActFloatDoc: {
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
                        WorkbenchInfo(
                            self, cx,
                            WorkbenchTrS("workbench.document_floated_drag_its_"
                                         "title_bar_to_move_it"));
                    }
                }
            }
            break;
        }
        case WorkbenchActDockAll: {
            DockState* ds = self->dock.Get(cx);
            int n = 0;
            for (int i = ds ? len(ds->floats) - 1 : -1; i >= 0; i--) {
                if (ds->floats[i].used) {
                    DockUnfloat(ds, cx, i, DockPlacement::Center);
                    n++;
                }
            }
            WorkbenchInfo(
                self, cx,
                WorkbenchFormatTemp("workbench.docked_floating_panel_s",
                                    "count", fmt("%d", n)));
            break;
        }
        case WorkbenchActRefresh:
            WorkbenchInfo(
                self, cx,
                WorkbenchTrS("workbench.solution_explorer_refreshed"));
            break;
        case WorkbenchActCollapseAll:
            self->openFolders = 0;
            WorkbenchInfo(self, cx,
                          WorkbenchTrS("workbench.all_nodes_collapsed"));
            break;
        case WorkbenchActBuild:
            WorkbenchInfo(self, cx,
                          WorkbenchTrS("workbench.build_started_gpui_kit"));
            break;
        case WorkbenchActRebuild:
            WorkbenchInfo(self, cx, WorkbenchTrS("workbench.rebuild_all"));
            break;
        case WorkbenchActClean:
            WorkbenchInfo(self, cx, WorkbenchTrS("workbench.clean_solution"));
            break;
        case WorkbenchActRun:
            WorkbenchInfo(self, cx,
                          WorkbenchTrS("workbench.running_gpui_kit_no_child_"
                                       "process_in_this_example"));
            break;
        case WorkbenchActDebug:
            WorkbenchInfo(self, cx,
                          WorkbenchTrS("workbench.debugging_gpui_kit_no_"
                                       "debugger_attached_in_this_example"));
            break;
        case WorkbenchActAbout:
            WorkbenchInfo(self, cx, WorkbenchTrS("workbench.about_workbench"));
            break;
        case WorkbenchActDocs:
            WorkbenchInfo(
                self, cx,
                WorkbenchTrS("workbench.docs_see_the_md_files_under_docs"));
            break;
        case WorkbenchActMinimize:
            AppMinimize(cx->win);
            return;
        case WorkbenchActMaximize:
            AppToggleMaximize(cx->win);
            return;
        case WorkbenchActCloseWindow:
            AppClose(cx->win);
            return;
        default:
            return;
    }
    Notify(cx);
}

static void OnWorkbenchAction(WorkbenchApp* self, Ctx* cx,
                              const ActionEvent* ev) {
    WorkbenchDispatch(self, cx, ev->action);
}

static void OnWorkbenchTool(WorkbenchApp* self, Ctx* cx, const ClickEvent*,
                            int64_t action) {
    WorkbenchDispatch(self, cx, (uint32_t)action);
}

static void OnWorkbenchLink(WorkbenchApp* self, Ctx* cx, const ClickEvent*,
                            int64_t href) {
    WorkbenchInfo(self, cx,
                  WorkbenchFormatTemp("workbench.clicked_link", "link",
                                      Str(href ? (const char*)href : "")));
}

static void OnOutputScroll(WorkbenchApp* self, Ctx* cx, const ScrollEvent* ev) {
    self->outputScroll = ev->offsetY;
    // Scrolling up releases tail following, which is what the real pane does;
    // a line that arrives starts it again.
    self->outputFollow = false;
    Notify(cx);
}

static void OnDocScroll(WorkbenchApp* self, Ctx* cx, const ScrollEvent* ev,
                        int64_t which) {
    if (which == 0) {
        self->mdScroll = ev->offsetY;
    } else {
        self->htmlScroll = ev->offsetY;
    }
    Notify(cx);
}

static void OnDockEvent(WorkbenchApp* self, Ctx* cx, const DockEvent*) {
    // A dock resize emits this on every pointer move, so it updates the status
    // line and nothing else: a toast or an Output line per pixel of drag would
    // bury both.
    snprintf(self->status, sizeof(self->status), "%s",
             WorkbenchTrC("workbench.workspace_layout_changed"));
    Notify(cx);
}

// the title bar.
static component::PopupMenu* WorkbenchFileMenu(Ctx* cx) {
    component::PopupMenu* recent =
        component::PopupMenu::New(cx, StrL("workbench-menu-recent"));
    recent->MenuWithAction(StrL("main.cpp"), WorkbenchActRecentMain);
    recent->MenuWithAction(StrL("README.md"), WorkbenchActRecentReadme);
    recent->MinW(200);

    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("workbench-menu-file"));
    m->MenuWithAction(WorkbenchTrS("workbench.new"), WorkbenchActNew, 0)
        ->Kbd(StrL("Ctrl+N"));
    m->MenuWithAction(WorkbenchTrS("workbench.open"), WorkbenchActOpen, 0)
        ->Kbd(StrL("Ctrl+O"));
    m->Separator();
    m->Submenu(WorkbenchTrS("workbench.recent"), recent);
    m->MenuWithAction(WorkbenchTrS("workbench.save"), WorkbenchActSave, 0)
        ->Kbd(StrL("Ctrl+S"));
    m->MenuWithAction(WorkbenchTrS("workbench.save_as"), WorkbenchActSaveAs);
    m->Separator();
    m->MenuWithAction(WorkbenchTrS("workbench.exit"), WorkbenchActExit);
    m->MinW(220);
    return m;
}

static component::PopupMenu* WorkbenchEditMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("workbench-menu-edit"));
    m->MenuWithAction(WorkbenchTrS("workbench.undo"), WorkbenchActUndo, 0)
        ->Kbd(StrL("Ctrl+Z"));
    m->MenuWithAction(WorkbenchTrS("workbench.redo"), WorkbenchActRedo, 0)
        ->Kbd(StrL("Ctrl+Y"));
    m->Separator();
    m->MenuWithAction(WorkbenchTrS("workbench.cut"), WorkbenchActCut, 0)
        ->Kbd(StrL("Ctrl+X"));
    m->MenuWithAction(WorkbenchTrS("workbench.copy"), WorkbenchActCopy, 0)
        ->Kbd(StrL("Ctrl+C"));
    m->MenuWithAction(WorkbenchTrS("workbench.paste"), WorkbenchActPaste, 0)
        ->Kbd(StrL("Ctrl+V"));
    m->Separator();
    m->MenuWithAction(WorkbenchTrS("workbench.select_all"),
                      WorkbenchActSelectAll, 0)
        ->Kbd(StrL("Ctrl+A"));
    m->MenuWithAction(WorkbenchTrS("workbench.find_2"), WorkbenchActFind, 0)
        ->Kbd(StrL("Ctrl+F"));
    m->MinW(220);
    return m;
}

static component::PopupMenu* WorkbenchViewMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("workbench-menu-view"));
    m->MenuWithAction(WorkbenchTrS("workbench.solution_explorer"),
                      WorkbenchActExplorer);
    m->MenuWithAction(WorkbenchTrS("workbench.output"), WorkbenchActOutput);
    m->MenuWithAction(WorkbenchTrS("workbench.properties"),
                      WorkbenchActProperties);
    m->Separator();
    m->MenuWithAction(WorkbenchTrS("workbench.float_current_document"),
                      WorkbenchActFloatDoc);
    m->MenuWithAction(WorkbenchTrS("workbench.dock_all_floating_panels"),
                      WorkbenchActDockAll);
    m->Separator();
    m->MenuWithAction(WorkbenchTrS("workbench.toggle_theme"),
                      WorkbenchActTheme);
    m->MenuWithAction(WorkbenchTrS("workbench.toggle_rounded_square_corners"),
                      WorkbenchActRounded);
    m->MenuWithAction(WorkbenchTrS("workbench.close_all_documents"),
                      WorkbenchActCloseAllDocs);
    m->Separator();
    m->MenuWithAction(WorkbenchTrS("workbench.switch_language"),
                      WorkbenchActLang);
    m->MinW(260);
    return m;
}

static component::PopupMenu* WorkbenchBuildMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("workbench-menu-build"));
    m->MenuWithAction(WorkbenchTrS("workbench.build_solution"),
                      WorkbenchActBuild, 0)
        ->Kbd(StrL("F7"));
    m->MenuWithAction(WorkbenchTrS("workbench.rebuild_solution"),
                      WorkbenchActRebuild);
    m->MenuWithAction(WorkbenchTrS("workbench.clean_solution_2"),
                      WorkbenchActClean);
    m->Separator();
    m->MenuWithAction(WorkbenchTrS("workbench.start_without_debugging"),
                      WorkbenchActRun, 0)
        ->Kbd(StrL("F5"));
    m->MenuWithAction(WorkbenchTrS("workbench.start_debugging"),
                      WorkbenchActDebug, 0)
        ->Kbd(StrL("F11"));
    m->MinW(240);
    return m;
}

static component::PopupMenu* WorkbenchHelpMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("workbench-menu-help"));
    m->MenuWithAction(WorkbenchTrS("workbench.about_gpui_kit"),
                      WorkbenchActAbout);
    m->MenuWithAction(WorkbenchTrS("workbench.docs"), WorkbenchActDocs);
    m->MinW(200);
    return m;
}

// The application icon's menu: the system menu a window's left corner has.
static component::PopupMenu* WorkbenchSystemMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("workbench-menu-system"));
    m->Menu(WorkbenchTrS("workbench.minimize"), IconName::WindowMinimize)
        ->Action(WorkbenchActMinimize);
    m->Menu(WorkbenchTrS("workbench.maximize"), IconName::WindowMaximize)
        ->Action(WorkbenchActMaximize);
    m->Separator();
    m->Menu(WorkbenchTrS("workbench.close"), IconName::WindowClose)
        ->Action(WorkbenchActCloseWindow);
    m->MinW(180);
    return m;
}

// The title bar's search box. VS's is the one control in that bar the OS does
// not draw, and an InputBase over an Input is how every other field here is
// built — so it takes the theme's border, radius and focus ring rather than a
// colour this file invented.
static void OnWorkbenchSearchFocus(WorkbenchApp* self, Ctx* cx,
                                   const ClickEvent*);

static El* WorkbenchSearchBox(Ctx* cx, WorkbenchApp* self) {
    const Theme& th = ThemeNow(cx->app);
    return InputBase::New(cx, StrL("workbench-search"), true)
        ->OnClick(Listen(cx, &OnWorkbenchSearchFocus))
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
        ->Child(
            component::Input::New(cx, StrL("workbench-search"), &self->search)
                ->WithSize(UiSize::Small)
                ->Appearance(false)
                ->IntoEl());
}

static El* WorkbenchMenuBar(Ctx* cx) {
    Str barKey = StrL("workbench-menubar");
    Entity<component::AppMenuBarState> barState =
        KeyedEntity<component::AppMenuBarState>(cx, KeyedName(cx, barKey));
    component::AppMenuBar* bar =
        component::AppMenuBar::New(cx, barKey, barState);
    bar->Menu(WorkbenchTrS("workbench.file"), WorkbenchFileMenu(cx));
    bar->Menu(WorkbenchTrS("workbench.edit"), WorkbenchEditMenu(cx));
    bar->Menu(WorkbenchTrS("workbench.view"), WorkbenchViewMenu(cx));
    bar->Menu(WorkbenchTrS("workbench.build"), WorkbenchBuildMenu(cx));
    bar->Menu(WorkbenchTrS("workbench.help"), WorkbenchHelpMenu(cx));

    return bar->IntoEl();
}

static El* WorkbenchTitleBar(Ctx* cx, WorkbenchApp* self) {
    Arena* a = cx->a;
    // The application icon is the system menu's trigger, the way a window's
    // own icon is. It is a component Button, so it takes the theme's hover and
    // press states rather than a colour an example invented.
    El* icon =
        component::DropdownMenu::New(cx, StrL("workbench-systemmenu"))
            ->Trigger(component::Button::New(cx, StrL("workbench-appicon"))
                          ->Icon(IconName::SquareTerminal)
                          ->Ghost()
                          ->WithSize(UiSize::Small)
                          ->IntoEl())
            ->Menu(WorkbenchSystemMenu(cx))
            ->IntoEl();

    const Theme& th = ThemeNow(cx->app);
    El* caption =
        Div(a)->FlexRow()->ItemsCenter()->Gap(8)->PadR(12)->Child(icon)->Child(
            TextEl(a, WorkbenchTrS("workbench.window_title"))
                ->Font(14)
                ->Weight(FontWeight::Semibold)
                ->Fg(th.foreground));
    El* tools =
        Div(a)->FlexRow()->ItemsCenter()->JustifyEnd()->Flex1()->PadX(8)->Child(
            WorkbenchSearchBox(cx, self));
    return component::TitleBar::New(cx)->Child(caption)->Child(tools)->IntoEl();
}

static void OnWorkbenchSearchFocus(WorkbenchApp* self, Ctx* cx,
                                   const ClickEvent*) {
    self->search.focused = true;
    InputFocus(&self->search, cx);
    Notify(cx);
}

// the tool bar.
static component::Button* WorkbenchToolButton(Ctx* cx, const char* id,
                                              IconName icon, const char* tip,
                                              uint32_t action) {
    return component::Button::New(cx, Str(id))
        ->Icon(icon)
        ->Tooltip(Str(tip))
        ->OnClick(Listen(cx, &OnWorkbenchTool, (int64_t)action));
}

static El* WorkbenchToolDivider(Ctx* cx, const Theme& th) {
    return Div(cx->a)->W(1)->H(18)->Shrink0()->Bg(th.border);
}

static El* WorkbenchToolbar(Ctx* cx) {
    const Theme& th = ThemeNow(cx->app);

    component::Toolbar* bar =
        component::Toolbar::New(cx, StrL("workbench-toolbar"))
            ->WithSize(UiSize::Small);

    component::ToolbarGroup* file =
        component::ToolbarGroup::New(cx, StrL("workbench-tb-file"))->Gap(1);
    file->Child(WorkbenchToolButton(cx, "workbench-tb-new", IconName::File,
                                    WorkbenchTrC("workbench.new_ctrl_n"),
                                    WorkbenchActNew));
    file->Child(WorkbenchToolButton(
        cx, "workbench-tb-open", IconName::FolderOpen,
        WorkbenchTrC("workbench.open_ctrl_o"), WorkbenchActOpen));
    file->Child(WorkbenchToolButton(cx, "workbench-tb-save", IconName::FileText,
                                    WorkbenchTrC("workbench.save_ctrl_s"),
                                    WorkbenchActSave));

    component::ToolbarGroup* edit =
        component::ToolbarGroup::New(cx, StrL("workbench-tb-edit"))->Gap(1);
    edit->Child(WorkbenchToolButton(cx, "workbench-tb-undo", IconName::Undo,
                                    WorkbenchTrC("workbench.undo_ctrl_z"),
                                    WorkbenchActUndo));
    edit->Child(WorkbenchToolButton(cx, "workbench-tb-redo", IconName::Redo,
                                    WorkbenchTrC("workbench.redo_ctrl_y"),
                                    WorkbenchActRedo));

    component::ToolbarGroup* build =
        component::ToolbarGroup::New(cx, StrL("workbench-tb-build"))->Gap(1);
    build->Child(WorkbenchToolButton(
        cx, "workbench-tb-build", IconName::Settings,
        WorkbenchTrC("workbench.build_solution_f7"), WorkbenchActBuild));
    build->Child(WorkbenchToolButton(
        cx, "workbench-tb-rebuild", IconName::RefreshCw,
        WorkbenchTrC("workbench.rebuild"), WorkbenchActRebuild));
    build->Child(WorkbenchToolButton(cx, "workbench-tb-clean", IconName::Delete,
                                     WorkbenchTrC("workbench.clean_solution_2"),
                                     WorkbenchActClean));

    component::ToolbarGroup* run =
        component::ToolbarGroup::New(cx, StrL("workbench-tb-run"))->Gap(1);
    run->Child(WorkbenchToolButton(
        cx, "workbench-tb-run", IconName::Play,
        WorkbenchTrC("workbench.start_without_debugging_f5"), WorkbenchActRun));
    run->Child(WorkbenchToolButton(
        cx, "workbench-tb-debug", IconName::SquareTerminal,
        WorkbenchTrC("workbench.start_debugging_f11"), WorkbenchActDebug));

    component::ToolbarGroup* view =
        component::ToolbarGroup::New(cx, StrL("workbench-tb-view"))->Gap(1);
    view->Child(WorkbenchToolButton(
        cx, "workbench-tb-explorer", IconName::PanelLeft,
        WorkbenchTrC("workbench.solution_explorer"), WorkbenchActExplorer));
    view->Child(WorkbenchToolButton(
        cx, "workbench-tb-output", IconName::PanelBottom,
        WorkbenchTrC("workbench.output"), WorkbenchActOutput));
    view->Child(WorkbenchToolButton(cx, "workbench-tb-theme", IconName::Moon,
                                    WorkbenchTrC("workbench.toggle_theme_2"),
                                    WorkbenchActTheme));

    bar->Child(file)
        ->Content(WorkbenchToolDivider(cx, th))
        ->Child(edit)
        ->Content(WorkbenchToolDivider(cx, th))
        ->Child(build)
        ->Content(WorkbenchToolDivider(cx, th))
        ->Child(run)
        ->Content(WorkbenchToolDivider(cx, th))
        ->Child(view);

    El* el = bar->IntoEl();
    el->W(kFill)
        ->Shrink0()
        ->Bg(th.tokens.tabBar)
        ->BorderB(1, th.border)
        ->PadX(6);
    return el;
}

// the panels.
// Every panel's data is the WorkbenchApp entity's own state; `data` is the
// view, and `Ctx` is what a listener needs to find it again. The command strip
// above the project files: new item, refresh, collapse all. Built from the same
// toolbar Button every other command here is, so it takes the theme's ghost and
// hover states.
static El* WorkbenchExplorerBar(Ctx* cx) {
    const Theme& th = ThemeNow(cx->app);
    struct Item {
        const char* id;
        IconName icon;
        const char* tip;
        uint32_t act;
    };
    // Built per frame: the tips follow the language after a window rebuild.
    const Item kItems[] = {
        {"workbench-ex-new", IconName::Plus, WorkbenchTrC("workbench.new_item"),
         WorkbenchActNew},
        {"workbench-ex-refresh", IconName::RefreshCw,
         WorkbenchTrC("workbench.refresh"), WorkbenchActRefresh},
        {"workbench-ex-collapse", IconName::ChevronsUpDown,
         WorkbenchTrC("workbench.collapse_all"), WorkbenchActCollapseAll},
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
        bar->Child(
            component::Button::New(cx, Str(kItems[i].id))
                ->Icon(kItems[i].icon)
                ->Tooltip(Str(kItems[i].tip))
                ->Ghost()
                ->WithSize(UiSize::Small)
                ->OnClick(Listen(cx, &OnWorkbenchTool, (int64_t)kItems[i].act))
                ->IntoEl());
    }
    return bar;
}

static El* WorkbenchRenderExplorer(Ctx* cx, void* data) {
    WorkbenchApp* self = (WorkbenchApp*)data;
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    El* col = Div(a)->SizeFull()->FlexCol()->Bg(th.tokens.list);
    col->Child(WorkbenchExplorerBar(cx));
    El* tree = Div(a)->FlexCol()->Flex1()->MinH(0)->W(kFill)->PadY(4);
    for (int i = 0; i < kRowCount; i++) {
        if (!WorkbenchRowVisible(self, i)) {
            continue;
        }
        const WorkbenchRow& row = kRows[i];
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
                ->OnClick(Listen(cx, &OnWorkbenchRow, (int64_t)i));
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
            el->Child(IconEl(a, row.icon, 14)
                          ->Fg(row.doc == WorkbenchDocMarkdown ? th.mutedFg
                                                               : th.primary));
            el->Child(TextEl(a, Str(row.name))
                          ->Font(12)
                          ->Fg(on ? th.listActiveBorder : th.foreground));
        }
        tree->Child(el);
    }
    col->Child(tree);
    return col;
}

static El* WorkbenchRenderOutput(Ctx* cx, void* data) {
    WorkbenchApp* self = (WorkbenchApp*)data;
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
        ->ScrollId(HashClickId(StrL("workbench-output-scroll")))
        ->OnScroll(Listen(cx, &OnOutputScroll))
        ->Child(col);
}

static El* WorkbenchRenderErrors(Ctx* cx, void* data) {
    WorkbenchApp* self = (WorkbenchApp*)data;
    const Theme& th = ThemeNow(cx->app);
    (void)self;
    return Div(cx->a)
        ->SizeFull()
        ->FlexRow()
        ->ItemsCenter()
        ->JustifyCenter()
        ->Bg(th.tokens.background)
        ->Child(
            TextEl(cx->a, WorkbenchTrS("workbench.no_errors_and_no_warnings"))
                ->Font(12)
                ->Fg(th.mutedFg));
}

static El* WorkbenchRenderProperties(Ctx* cx, void* data) {
    WorkbenchApp* self = (WorkbenchApp*)data;
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    const WorkbenchRow& row = kRows[self->selected];
    El* col = Div(a)->SizeFull()->FlexCol()->PadX(12)->PadY(10)->Gap(6);
    struct Pair {
        const char* k;
        const char* v;
    };
    Pair pairs[] = {
        {WorkbenchTrC("workbench.file"), row.name},
        {WorkbenchTrC("workbench.path"),
         row.folder ? "gpui-kit" : "gpui-kit/…"},
        {WorkbenchTrC("workbench.toolchain"), "clang-cl 22 / MSVC 14.5"},
        {WorkbenchTrC("workbench.standard"), "C++20"},
        {WorkbenchTrC("workbench.target"), "Windows x64"},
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
static El* WorkbenchRenderMarkdown(Ctx* cx, void* data) {
    WorkbenchApp* self = (WorkbenchApp*)data;
    const Theme& th = ThemeNow(cx->app);
    Arena* a = cx->a;
    El* box = Div(a)->Flex1()->MinH(0)->W(kFill)->FlexCol();
    box->BoundsOut(&self->mdBox);
    component::Highlighter* ed =
        component::Highlighter::New(cx, StrL("workbench-md"), &self->md)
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
static El* WorkbenchRenderPreview(Ctx* cx, void* data) {
    WorkbenchApp* self = (WorkbenchApp*)data;
    Arena* a = cx->a;
    if (!self->mdView.IsValid()) {
        self->mdView = TextViewState::Markdown(cx->app, self->mdText);
    }
    self->mdView.Get(cx)->SetText(InputValue(&self->md), cx->app, cx->win);
    El* doc = component::TextView::New(cx, self->mdView)
                  ->Selectable()
                  ->OnLink(Listen(cx, &OnWorkbenchLink))
                  ->IntoEl();
    return Div(a)
        ->SizeFull()
        ->FlexCol()
        ->W(kFill)
        ->ClipY()
        ->ScrollY(self->mdScroll)
        ->ScrollId(HashClickId(StrL("workbench-md-scroll")))
        ->OnScroll(Listen(cx, &OnDocScroll, 0))
        ->Child(Div(a)->FlexCol()->W(kFill)->PadX(18)->PadY(14)->Child(doc));
}

// style.css, editable. The pane used to render the stylesheet through the
// HTML parser, which is why it never looked like CSS — it is a text document
// like any other, and the highlighter knows it by name.
static El* WorkbenchRenderCss(Ctx* cx, void* data) {
    WorkbenchApp* self = (WorkbenchApp*)data;
    const Theme& th = ThemeNow(cx->app);
    Arena* a = cx->a;
    El* box = Div(a)->Flex1()->MinH(0)->W(kFill)->FlexCol();
    box->BoundsOut(&self->cssBox);
    component::Highlighter* ed =
        component::Highlighter::New(cx, StrL("workbench-css"), &self->css)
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

static El* WorkbenchRenderCode(Ctx* cx, void* data) {
    WorkbenchApp* self = (WorkbenchApp*)data;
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
        component::Highlighter::New(cx, StrL("workbench-code"), &self->code)
            ->Language(StrL("cpp"))
            ->ActiveLine();
    ed->H(self->codeBox.h > 0 ? self->codeBox.h : 480.f);
    col->Child(box->Child(ed->IntoEl()));
    return col;
}

// the workspace.
static void WorkbenchSeedDock(WorkbenchApp* self, Ctx* cx) {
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
    def.title = WorkbenchTrS("workbench.solution_explorer");
    def.render = WorkbenchRenderExplorer;
    def.data = (void*)self;
    def.closable = false;
    self->pExplorer = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("output");
    def.title = WorkbenchTrS("workbench.output");
    def.render = WorkbenchRenderOutput;
    def.data = (void*)self;
    def.closable = false;
    self->pOutput = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("errors");
    def.title = WorkbenchTrS("workbench.error_list");
    def.render = WorkbenchRenderErrors;
    def.data = (void*)self;
    def.closable = false;
    self->pErrors = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("properties");
    def.title = WorkbenchTrS("workbench.properties");
    def.render = WorkbenchRenderProperties;
    def.data = (void*)self;
    def.closable = false;
    self->pProperties = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("readme");
    def.title = StrL("README.md");
    def.render = WorkbenchRenderMarkdown;
    def.data = (void*)self;
    def.closable = false;
    self->pMd = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("style");
    def.title = StrL("style.css");
    def.render = WorkbenchRenderCss;
    def.data = (void*)self;
    def.closable = false;
    self->pHtml = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("main.cpp");
    def.title = StrL("main.cpp");
    def.render = WorkbenchRenderCode;
    def.data = (void*)self;
    def.closable = false;
    self->pCode = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("preview");
    def.title = WorkbenchTrS("workbench.preview");
    def.render = WorkbenchRenderPreview;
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

    int rightTabs = DockNewTabs(s);
    DockTabsAdd(s, rightTabs, self->pExplorer);
    int right = DockNewSplit(s, Axis::Vertical);
    DockSplitAdd(s, right, rightTabs, 0);
    s->right.node = right;
    s->right.size = 250;

    // Output and diagnostics share the bottom dock.
    int bottomTabs = DockNewTabs(s);
    DockTabsAdd(s, bottomTabs, self->pOutput);
    DockTabsAdd(s, bottomTabs, self->pErrors);
    int bottom = DockNewSplit(s, Axis::Vertical);
    DockSplitAdd(s, bottom, bottomTabs, 0);
    s->bottom.node = bottom;
    s->bottom.size = 190;

    int leftTabs = DockNewTabs(s);
    DockTabsAdd(s, leftTabs, self->pProperties);
    int left = DockNewSplit(s, Axis::Vertical);
    DockSplitAdd(s, left, leftTabs, 0);
    s->left.node = left;
    s->left.size = 210;

    component::DockSkin::New(self->dock)
        .SetCloseButtonVisible(cx->app, cx->win, true);
    component::DockSkin::New(self->dock)
        .SetToggleButtonVisible(cx->app, cx->win, true);
    // Demonstrate floating tabs in this workspace.
    s->floatEnabled = true;
}

// The dock's own panel render callback runs for the group's active tab only,
// so asking the tree which panel is active is what decides where the keyboard
// goes this frame — the way every other example points win->input at whatever
// its page is editing.
static bool WorkbenchPanelIsActive(WorkbenchApp* self, Ctx* cx, int panelIx) {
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

El* WorkbenchApp::Render(WorkbenchApp* self, Ctx* cx) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);

    if (!self->seeded) {
        self->seeded = true;
        self->mdView = TextViewState::Markdown(cx->app, self->mdText);
        WorkbenchSeedDock(self, cx);
        // A build's worth of lines, so the Output pane opens on something and
        // the pane's tail following can be seen to work.
        WorkbenchWrite(self, WorkbenchTrS("workbench.workbench_started"));
        WorkbenchWrite(self,
                       WorkbenchTrS("workbench.build_started_project_gpui_kit_"
                                    "configuration_release_x64"));
        WorkbenchWrite(self, StrL("1>gpui.cpp"));
        WorkbenchWrite(self,
                       WorkbenchTrS("workbench.1_time_elapsed_00_00_12_48"));
        WorkbenchWrite(self,
                       StrL("1>gpui-kit.lib -> build\\Release\\gpui-kit.lib"));
        WorkbenchWrite(
            self,
            WorkbenchTrS("workbench.build_1_succeeded_0_failed_0_skipped"));
        WorkbenchWrite(self,
                       WorkbenchTrS("workbench.tip_click_a_file_on_the_left_"
                                    "drag_a_tab_or_open_the_view_menu"));
    }

    // The search box owns the keyboard while it has focus; otherwise the
    // document whose tab is on screen does. Each document is its own editor
    // state, so only that one is focused — the others keep their carets.
    bool mdActive = WorkbenchPanelIsActive(self, cx, self->pMd);
    bool cssActive = WorkbenchPanelIsActive(self, cx, self->pHtml);
    bool codeActive = WorkbenchPanelIsActive(self, cx, self->pCode);
    // Focus follows the tab, but it is handed over once when the tab changes
    // rather than assigned every frame. Writing `focused` behind the
    // framework's back is what a drag reads through win->input: the press
    // calls InputFocus, and a state whose flag is overwritten on the next
    // frame never keeps the selection that drag started.
    int activeDoc = codeActive  ? self->pCode
                    : mdActive  ? self->pMd
                    : cssActive ? self->pHtml
                                : -1;
    if (activeDoc >= 0 && activeDoc != self->lastDoc && !self->search.focused) {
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

    component::DockSkin skin = component::DockSkin::New(self->dock);
    El* area =
        DockArea::New(cx, StrL("workbench-dock"), self->dock, skin.Renderer());

    component::StatusBar* status = component::StatusBar::New(cx);
    status->Left(Str(self->status));
    const InputState* doc = codeActive  ? &self->code
                            : mdActive  ? &self->md
                            : cssActive ? &self->css
                                        : nullptr;
    Str file(kRows[self->selected].name);
    Str theme = WorkbenchTrS(self->dark ? "workbench.dark" : "workbench.light");
    if (doc) {
        RopePoint at = InputCursorPosition(doc);
        component::TrArg args[] = {
            {"line", fmt("%d", at.row + 1)},
            {"column", fmt("%d", at.column + 1)},
            {"file", file},
            {"theme", theme},
            {"language", Str(codeActive ? "C++"
                             : mdActive ? "Markdown"
                                        : "CSS")},
        };
        status->Right(StrDup(a, component::TrFmtTemp("workbench.ln_col_utf_8",
                                                     args, dimofi(args))));
    } else {
        status->Right(StrDup(a, fmt("%s    UTF-8    %s", file, theme)));
    }

    El* root = Div(a)
                   ->FlexCol()
                   ->SizeFull()
                   ->Bg(th.tokens.background)
                   ->Child(WorkbenchTitleBar(cx, self))
                   ->Child(WorkbenchMenuBar(cx))
                   ->Child(WorkbenchToolbar(cx))
                   ->Child(Div(a)->Flex1()->MinH(0)->W(kFill)->Child(area))
                   ->Child(status->IntoEl());

    root->OnAction(WorkbenchActNew, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActOpen, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActSave, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActSaveAs, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActRecentMain, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActRecentReadme, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActExit, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActUndo, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActRedo, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActCut, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActCopy, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActPaste, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActSelectAll, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActFind, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActExplorer, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActOutput, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActProperties, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActTheme, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActRounded, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActLang, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActCloseAllDocs, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActFloatDoc, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActDockAll, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActRefresh, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActCollapseAll, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActBuild, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActRebuild, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActClean, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActRun, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActDebug, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActAbout, Listen(cx, &OnWorkbenchAction));
    root->OnAction(WorkbenchActDocs, Listen(cx, &OnWorkbenchAction));
    return root;
}

// Everything a window needs to start in the current language: the document
// bodies and the editor placeholders. The first window calls this, and so does
// the language-switch action when it builds the replacement window.
static void WorkbenchInitState(WorkbenchApp* self) {
    const WorkbenchRow& readme = kRows[7];
    const WorkbenchRow& css = kRows[6];
    const WorkbenchRow& mainCpp = kRows[2];
    const char* readmeBody = WorkbenchBody(readme);
    const char* cssBody = WorkbenchBody(css);

    self->mdText = Str(readmeBody, (int)strlen(readmeBody));
    self->cssText = Str(cssBody, (int)strlen(cssBody));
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
    InputSetValue(&self->css, self->cssText);
    self->code.kind = InputKind::Editor;
    self->code.mode.kind = LayoutModeKind::CodeEditor;
    self->code.mode.tabSize = 4;
    self->code.mode.lineNumber = true;
    InputSetPlaceholder(
        &self->code,
        WorkbenchTrS("workbench.type_code_here_ime_input_is_supported"));
    InputSetValue(&self->code, Str(WorkbenchBody(mainCpp)));
    self->search.kind = InputKind::Input;
    InputSetPlaceholder(&self->search, WorkbenchTrS("workbench.search_ctrl_q"));
    snprintf(self->status, sizeof(self->status), "%s",
             WorkbenchTrC("workbench.ready"));
}

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    component::Init(app);
    ThemeSet(app, ThemeMode::Light);
    ThemeSetWindowRadius(app, 10.f);
    // Resource files decide which language the first window starts in. The
    // system's preferred locale is only a request: a locale without a file
    // is skipped and English remains the fallback.
    AssetsAddDefaultRoots({});
    if (!WorkbenchLocaleInit(app)) {
        logf(
            "Workbench: the English catalogue is missing from "
            "assets/workbench/locales");
        AppFree(app);
        return 1;
    }

    Entity<WorkbenchApp> view = EntityNew<WorkbenchApp>(app);
    WorkbenchInitState(view.Get(app));

    WinOpts opts = {};
    // The title bar is the application's: it draws the icon, the menus and the
    // tool bar, and the runtime fills it with the window's own buttons.
    opts.clientTitleBar = true;
    Window* win = KitOpenWindow(app, WorkbenchTrS("workbench.window_title"),
                                1360, 880, view.id, opts);
    int rc = win ? AppRun(app) : 1;
    AppFree(app);
    return rc;
}
