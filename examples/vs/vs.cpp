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

using namespace gpui;

// ─── language ─────────────────────────────────────────────────────────────
// The demo ships in Chinese and English. Chrome strings stay next to the
// code that uses them: VsTrS feeds the Str-taking APIs, VsTr the const char*
// ones. Language changes rebuild the whole window, so every menu, pane title
// and document is rebuilt from these pairs rather than patched in place.
static int gVsLang = 0; // 0 = 中文, 1 = English

static const char* VsTr(const char* zh, const char* en) {
    return gVsLang == 0 ? zh : en;
}

static Str VsTrS(const char* zh, const char* en) {
    return Str(VsTr(zh, en));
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
    const char* body;
    const char* bodyEn;
};

static const char* kReadmeZh = R"(# gpui-kit VS 模拟器

这是一个用 **gpui-kit** 自己的组件搭出来的 Visual Studio 风格工作区，
用来演示这套 C++ 移植里已经有的东西：

- `component::DockArea` —— 可拖拽、可停靠、可缩放的标签页工作区
- `component::AppMenuBar` —— 打开一个菜单后，鼠标移到相邻标题即切换
- `component::Toolbar` —— 按语义分组的命令条
- `component::StatusBar` —— 底部状态栏
- `component::Highlighter` —— 真正可输入的代码编辑器（支持中文输入法）
- `TextView` —— Markdown 与 HTML 文档渲染

## 试一下

1. 在左侧 **解决方案资源管理器** 里点一个文件。
2. 把 **Markdown** 标签拖到中间区域的边缘，看看停靠的落点提示。
3. 拖动面板之间的分隔条改变大小，或者用「视图」菜单收起面板。
4. 切到「代码」标签页，用输入法输入中文。

> 所有命令都会出现在底部「输出」面板里，并弹出一条通知。

## 与 gmark 对齐的语法

下面这几样是从 gmark（pulldown-cmark 的扩展集）搬过来的，C++ 这边直接
长在原有的 micromark 移植上：

> [!NOTE]
> 值得留意的信息。`[!NOTE]` 会被从正文里摘掉，只留下卡片本身。

> [!TIP]
> 建议与捷径。

> [!IMPORTANT]
> 关键的成功要素。

> [!WARNING]
> 需要立刻注意的风险。

> [!CAUTION]
> 这么做可能的负面后果。

行内还有下标 H~2~O 与上标 x^2^ —— 也就是 `~x~` 与 `^x^`；`~~删除线~~`
照旧是两个波浪号。

```cpp
int main() {
    App* app = AppNew();
    component::Init(app);
    return KitRunView(StrL("gpui-kit"), 1280, 860,
                      EntityNew<VsApp>(app).id, app, WinOpts{});
}
```
)";

static const char* kReadmeEn = R"(# gpui-kit VS simulator

A Visual Studio shaped workspace built entirely out of gpui-kit's own
components, showing what this C++ port already has:

- `component::DockArea` — draggable, dockable, resizable tabbed workspace
- `component::AppMenuBar` — with one menu open, move the pointer to a neighbour to switch
- `component::Toolbar` — commands grouped by meaning
- `component::StatusBar` — the bar at the bottom
- `component::Highlighter` — a real code editor, with IME support
- `TextView` — Markdown and HTML document rendering

## Try it

1. Click a file in **Solution Explorer** on the left.
2. Drag the **Markdown** tab to the edge of the middle area to see the drop hint.
3. Drag a splitter to resize panels, or hide them from the **View** menu.
4. Switch to the **Code** tab and type with an input method.

> Every command shows up in the **Output** pane at the bottom and raises a notification.

## gmark-compatible syntax

These come from gmark (pulldown-cmark's extension set) and grow directly out
of this tree's micromark port:

> [!NOTE]
> Information worth noting. `[!NOTE]` is stripped from the body, leaving only the card.

> [!TIP]
> A suggestion or shortcut.

> [!IMPORTANT]
> The key to getting it right.

> [!WARNING]
> A risk that needs attention now.

> [!CAUTION]
> What could go wrong if you do this.

Inline subscript H~2~O and superscript x^2^ — `~x~` and `^x^`; `~~strikethrough~~`
still uses two tildes.

```cpp
int main() {
    App* app = AppNew();
    component::Init(app);
    return KitRunView(StrL("gpui-kit"), 1280, 860,
                      EntityNew<VsApp>(app).id, app, WinOpts{});
}
```
)";

static const char* kCssZh = R"(<h1>HTML 文档</h1>
<p>这个标签页由 <b>TextView::NewHtml</b> 渲染：<b>加粗</b>、<i>斜体</i>、
<code>行内代码</code>，以及一个 <a href="https://github.com/longbridge/gpui-kit">链接</a>，
点击它会在界面上提示。</p>
<ul>
  <li>列表项一</li>
  <li>列表项二</li>
  <li>列表项三</li>
</ul>
<pre>:root {
  --surface: #f5f5f5;
}

body {
  margin: 0;
  font-family: system-ui, sans-serif;
}</pre>
<blockquote>引用块：HTML 与中文排版由同一个排版引擎处理。</blockquote>
)";

static const char* kCssEn = R"(<h1>HTML document</h1>
<p>This tab is rendered by <b>TextView::NewHtml</b>: <b>bold</b>, <i>italic</i>,
<code>inline code</code>, and a <a href="https://github.com/longbridge/gpui-kit">link</a>
that reports a click in the UI.</p>
<ul>
  <li>First item</li>
  <li>Second item</li>
  <li>Third item</li>
</ul>
<pre>:root {
  --surface: #f5f5f5;
}

body {
  margin: 0;
  font-family: system-ui, sans-serif;
}</pre>
<blockquote>Block quote: HTML and CJK text go through the same layout engine.</blockquote>
)";

static const char* kMainCppZh = R"(#include "gpui.h"

using namespace gpui;

// 一个最小的 gpui 应用：状态在实体里，Render 每帧重建元素树。
struct Counter {
    int value = 0;

    static void OnAdd(Counter* self, Ctx* cx, const ClickEvent*) {
        self->value++;
        Notify(cx);
    }

    static El* Render(Counter* self, Ctx* cx) {
        const Theme& th = ThemeNow(cx->app);
        return Div(cx->a)
            ->FlexCol()
            ->SizeFull()
            ->ItemsCenter()
            ->JustifyCenter()
            ->Gap(12)
            ->Bg(th.tokens.background)
            ->Child(TextEl(cx->a, fmt("value = %d", self->value))
                        ->Font(20)
                        ->Fg(th.foreground))
            ->Child(component::Button::New(cx, StrL("add"))
                        ->Label(StrL("加一"))
                        ->OnClick(Listen(cx, &Counter::OnAdd))
                        ->IntoEl());
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    component::Init(app);
    ThemeSet(app, ThemeMode::Light);
    return KitRunView(StrL("Counter"), 480, 320,
                      EntityNew<Counter>(app).id, app, WinOpts{});
}
)";

static const char* kMainCppEn = R"(#include "gpui.h"

using namespace gpui;

// A minimal gpui app: state lives in an entity, Render rebuilds the tree each frame.
struct Counter {
    int value = 0;

    static void OnAdd(Counter* self, Ctx* cx, const ClickEvent*) {
        self->value++;
        Notify(cx);
    }

    static El* Render(Counter* self, Ctx* cx) {
        const Theme& th = ThemeNow(cx->app);
        return Div(cx->a)
            ->FlexCol()
            ->SizeFull()
            ->ItemsCenter()
            ->JustifyCenter()
            ->Gap(12)
            ->Bg(th.tokens.background)
            ->Child(TextEl(cx->a, fmt("value = %d", self->value))
                        ->Font(20)
                        ->Fg(th.foreground))
            ->Child(component::Button::New(cx, StrL("add"))
                        ->Label(StrL("Add one"))
                        ->OnClick(Listen(cx, &Counter::OnAdd))
                        ->IntoEl());
    }
};

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    component::Init(app);
    ThemeSet(app, ThemeMode::Light);
    return KitRunView(StrL("Counter"), 480, 320,
                      EntityNew<Counter>(app).id, app, WinOpts{});
}
)";

static const char* kAppHZh = R"(#ifndef VS_APP_H_
#define VS_APP_H_

#include "gpui.h"

// 窗口的根视图。状态全部放在实体里，Render 只读它。
struct VsApp {
    int clicks = 0;

    static El* Render(VsApp* self, Ctx* cx);
};

#endif // VS_APP_H_
)";

static const char* kAppHEn = R"(#ifndef VS_APP_H_
#define VS_APP_H_

#include "gpui.h"

// The window's root view. All state lives in the entity; Render only reads it.
struct VsApp {
    int clicks = 0;

    static El* Render(VsApp* self, Ctx* cx);
};

#endif // VS_APP_H_
)";

static const char* kUiCppZh = R"(#include "app.h"

using namespace gpui;

// 状态栏左半边显示的那句话，由每个动作调用者写。
void VsSay(VsApp* self, Ctx* cx, Str what);

El* VsApp::Render(VsApp* self, Ctx* cx) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    return Div(a)
        ->FlexCol()
        ->SizeFull()
        ->Bg(th.tokens.background)
        ->Child(TextEl(a, StrL("VS simulator"))->Font(14)->Fg(th.foreground));
}
)";

static const char* kUiCppEn = R"(#include "app.h"

using namespace gpui;

// The sentence on the left half of the status bar, written by each action's caller.
void VsSay(VsApp* self, Ctx* cx, Str what);

El* VsApp::Render(VsApp* self, Ctx* cx) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    return Div(a)
        ->FlexCol()
        ->SizeFull()
        ->Bg(th.tokens.background)
        ->Child(TextEl(a, StrL("VS simulator"))->Font(14)->Fg(th.foreground));
}
)";

static const char* kCMakeZh = R"(# gpui-kit 的 CMake 构建也编译这个示例：
#   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build
cmake_minimum_required(VERSION 3.20)

project(gpui-kit CXX C)

add_library(gpui-kit STATIC ${GPUI_SOURCES})
target_compile_features(gpui-kit PUBLIC cxx_std_20)
)";

static const char* kCMakeEn = R"(# gpui-kit's CMake build compiles this example too:
#   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build
cmake_minimum_required(VERSION 3.20)

project(gpui-kit CXX C)

add_library(gpui-kit STATIC ${GPUI_SOURCES})
target_compile_features(gpui-kit PUBLIC cxx_std_20)
)";

static const VsRow kRows[] = {
    {"gpui-kit", IconName::FolderOpen, 0, true, -1, VsDocCode, nullptr, nullptr},
    {"src", IconName::FolderClosed, 1, true, 0, VsDocCode, nullptr, nullptr},
    {"main.cpp", IconName::File, 2, false, 1, VsDocCode, kMainCppZh, kMainCppEn},
    {"app.h", IconName::File, 2, false, 1, VsDocCode, kAppHZh, kAppHEn},
    {"ui.cpp", IconName::File, 2, false, 1, VsDocCode, kUiCppZh, kUiCppEn},
    {"assets", IconName::FolderClosed, 1, true, 0, VsDocCode, nullptr, nullptr},
    {"style.css", IconName::FileText, 2, false, 5, VsDocHtml, kCssZh, kCssEn},
    {"README.md", IconName::FileText, 1, false, 0, VsDocMarkdown, kReadmeZh, kReadmeEn},
    {"CMakeLists.txt", IconName::File, 1, false, 0, VsDocCode, kCMakeZh, kCMakeEn},
};
static const int kRowCount = (int)dimof(kRows);

// A document body follows the language. File names stay the same in both.
static const char* VsBody(const VsRow& row) {
    if (gVsLang == 0 || !row.bodyEn) {
        return row.body;
    }
    return row.bodyEn;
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
                 self->openFolders & (1u << i) ? VsTr("展开", "Expanded")
                                              : VsTr("折叠", "Collapsed"),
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
    snprintf(buf, sizeof(buf), VsTr("已打开 %s", "Opened %s"), row.name);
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
                   VsTrS("新建文件：示例未接入文件系统",
                         "New file: this example has no file system"));
            break;
        case VsActOpen:
            VsInfo(self, cx,
                   VsTrS("打开文件：在左侧资源管理器里点一个文件",
                         "Open file: click a file in Solution Explorer"));
            break;
        case VsActSave:
            snprintf(buf, sizeof(buf), VsTr("已保存 %s", "Saved %s"),
                     self->codeTitle);
            VsSay(self, cx, Str(buf), component::NotificationType::Success,
                  true);
            break;
        case VsActSaveAs:
            VsInfo(self, cx, VsTrS("另存为…", "Save As…"));
            break;
        case VsActRecentMain:
            VsOpenRow(self, cx, 2);
            break;
        case VsActRecentReadme:
            VsOpenRow(self, cx, 7);
            break;
        case VsActExit:
            VsInfo(self, cx, VsTrS("退出：关闭窗口", "Exit: close the window"));
            AppClose(cx->win);
            return;
        case VsActUndo:
            VsInfo(self, cx, VsTrS("撤销", "Undo"));
            break;
        case VsActRedo:
            VsInfo(self, cx, VsTrS("重做", "Redo"));
            break;
        case VsActCut:
            VsInfo(self, cx, VsTrS("剪切", "Cut"));
            break;
        case VsActCopy:
            VsInfo(self, cx, VsTrS("复制", "Copy"));
            break;
        case VsActPaste:
            VsInfo(self, cx, VsTrS("粘贴", "Paste"));
            break;
        case VsActSelectAll:
            VsInfo(self, cx, VsTrS("全选", "Select All"));
            break;
        case VsActFind:
            VsInfo(self, cx, VsTrS("查找", "Find"));
            break;
        case VsActExplorer:
            if (s) {
                DockToggleSide(s, cx, DockPlacement::Left);
            }
            VsInfo(self, cx,
                   VsTrS("显示 / 隐藏解决方案资源管理器",
                         "Show / hide Solution Explorer"));
            break;
        case VsActOutput:
            if (s) {
                DockToggleSide(s, cx, DockPlacement::Bottom);
            }
            VsInfo(self, cx,
                   VsTrS("显示 / 隐藏输出面板", "Show / hide Output"));
            break;
        case VsActProperties:
            if (s) {
                DockToggleSide(s, cx, DockPlacement::Right);
            }
            VsInfo(self, cx,
                   VsTrS("显示 / 隐藏属性面板", "Show / hide Properties"));
            break;
        case VsActTheme:
            self->dark = !self->dark;
            ThemeSet(cx->app, self->dark ? ThemeMode::Dark : ThemeMode::Light);
            VsInfo(self, cx,
                   self->dark ? VsTrS("已切换到暗色主题", "Switched to dark theme")
                              : VsTrS("已切换到亮色主题", "Switched to light theme"));
            break;
        case VsActRounded: {
            self->rounded = !self->rounded;
            // A rounded window needs a real radius on the theme: the border,
            // the root surface and the title bar all read windowRadius every
            // frame. 0 squares them all again.
            ThemeSetWindowRadius(cx->app, self->rounded ? 10.f : 0.f);
            VsInfo(self, cx,
                   self->rounded ? VsTrS("已启用圆角窗口", "Rounded window enabled")
                                 : VsTrS("已切换为方角窗口", "Switched to square corners"));
            break;
        }
        case VsActLang: {
            // Chrome and document bodies are chosen when a window is built,
            // so switching languages rebuilds the window. Open the new one
            // first: closing the last window would quit the app.
            gVsLang = gVsLang == 0 ? 1 : 0;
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
                          VsTrS("gpui-kit — VS 模拟器", "gpui-kit — VS Simulator"),
                          1360, 880, nextView.id, opts);
            AppClose(cx->win);
            return;
        }
        case VsActCloseAllDocs:
            VsInfo(self, cx,
                   VsTrS("关闭所有文档：示例里文档标签是固定的",
                         "Close all documents: tabs are fixed in this example"));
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
                               VsTrS("当前文档已浮动，拖动标题栏可以移动",
                                     "Document floated; drag its title bar to move it"));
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
            snprintf(buf, sizeof(buf), VsTr("已停靠 %d 个浮动面板",
                                            "Docked %d floating panel(s)"), n);
            VsInfo(self, cx, Str(buf));
            break;
        }
        case VsActRefresh:
            VsInfo(self, cx,
                   VsTrS("已刷新解决方案资源管理器",
                         "Solution Explorer refreshed"));
            break;
        case VsActCollapseAll:
            self->openFolders = 0;
            VsInfo(self, cx, VsTrS("已折叠全部节点", "All nodes collapsed"));
            break;
        case VsActBuild:
            VsInfo(self, cx,
                   VsTrS("------ 生成开始：gpui-kit ------",
                         "------ Build started: gpui-kit ------"));
            break;
        case VsActRebuild:
            VsInfo(self, cx,
                   VsTrS("------ 重新生成全部 ------",
                         "------ Rebuild all ------"));
            break;
        case VsActClean:
            VsInfo(self, cx,
                   VsTrS("------ 清理解决方案 ------",
                         "------ Clean solution ------"));
            break;
        case VsActRun:
            VsInfo(self, cx,
                   VsTrS("正在运行 gpui-kit（示例未启动子进程）",
                         "Running gpui-kit (no child process in this example)"));
            break;
        case VsActDebug:
            VsInfo(self, cx,
                   VsTrS("开始调试 gpui-kit（示例未附加调试器）",
                         "Debugging gpui-kit (no debugger attached in this example)"));
            break;
        case VsActAbout:
            VsInfo(self, cx,
                   VsTrS("gpui-kit VS 模拟器 — Rust gpui 的 C++ 移植",
                         "gpui-kit VS simulator — a C++ port of Rust gpui"));
            break;
        case VsActDocs:
            VsInfo(self, cx,
                   VsTrS("文档：docs/ 目录下的中文说明",
                         "Docs: see the .md files under docs/"));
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
    snprintf(buf, sizeof(buf), VsTr("点击链接：%s", "Clicked link: %s"),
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
             VsTr("工作区布局已更改", "Workspace layout changed"));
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
    m->MenuWithAction(VsTrS("新建", "New"), VsActNew, 0)->Kbd(StrL("Ctrl+N"));
    m->MenuWithAction(VsTrS("打开…", "Open…"), VsActOpen, 0)->Kbd(StrL("Ctrl+O"));
    m->Separator();
    m->Submenu(VsTrS("最近打开", "Recent"), recent);
    m->MenuWithAction(VsTrS("保存", "Save"), VsActSave, 0)->Kbd(StrL("Ctrl+S"));
    m->MenuWithAction(VsTrS("另存为…", "Save As…"), VsActSaveAs);
    m->Separator();
    m->MenuWithAction(VsTrS("退出", "Exit"), VsActExit);
    m->MinW(220);
    return m;
}

static component::PopupMenu* VsEditMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("vs-menu-edit"));
    m->MenuWithAction(VsTrS("撤销", "Undo"), VsActUndo, 0)->Kbd(StrL("Ctrl+Z"));
    m->MenuWithAction(VsTrS("重做", "Redo"), VsActRedo, 0)->Kbd(StrL("Ctrl+Y"));
    m->Separator();
    m->MenuWithAction(VsTrS("剪切", "Cut"), VsActCut, 0)->Kbd(StrL("Ctrl+X"));
    m->MenuWithAction(VsTrS("复制", "Copy"), VsActCopy, 0)->Kbd(StrL("Ctrl+C"));
    m->MenuWithAction(VsTrS("粘贴", "Paste"), VsActPaste, 0)->Kbd(StrL("Ctrl+V"));
    m->Separator();
    m->MenuWithAction(VsTrS("全选", "Select All"), VsActSelectAll, 0)->Kbd(StrL("Ctrl+A"));
    m->MenuWithAction(VsTrS("查找…", "Find…"), VsActFind, 0)->Kbd(StrL("Ctrl+F"));
    m->MinW(220);
    return m;
}

static component::PopupMenu* VsViewMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("vs-menu-view"));
    m->MenuWithAction(VsTrS("解决方案资源管理器", "Solution Explorer"), VsActExplorer);
    m->MenuWithAction(VsTrS("输出", "Output"), VsActOutput);
    m->MenuWithAction(VsTrS("属性", "Properties"), VsActProperties);
    m->Separator();
    m->MenuWithAction(VsTrS("浮动当前文档", "Float current document"), VsActFloatDoc);
    m->MenuWithAction(VsTrS("停靠所有浮动面板", "Dock all floating panels"), VsActDockAll);
    m->Separator();
    m->MenuWithAction(VsTrS("切换主题", "Toggle theme"), VsActTheme);
    m->MenuWithAction(VsTrS("切换圆角/方角窗口", "Toggle rounded / square corners"), VsActRounded);
    m->MenuWithAction(VsTrS("关闭所有文档", "Close all documents"), VsActCloseAllDocs);
    m->Separator();
    m->MenuWithAction(VsTrS("切换语言 (English)", "Switch Language (中文)"), VsActLang);
    m->MinW(260);
    return m;
}

static component::PopupMenu* VsBuildMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("vs-menu-build"));
    m->MenuWithAction(VsTrS("生成解决方案", "Build Solution"), VsActBuild, 0)->Kbd(StrL("F7"));
    m->MenuWithAction(VsTrS("重新生成解决方案", "Rebuild Solution"), VsActRebuild);
    m->MenuWithAction(VsTrS("清理解决方案", "Clean Solution"), VsActClean);
    m->Separator();
    m->MenuWithAction(VsTrS("开始执行(不调试)", "Start Without Debugging"), VsActRun, 0)->Kbd(StrL("F5"));
    m->MenuWithAction(VsTrS("开始调试", "Start Debugging"), VsActDebug, 0)->Kbd(StrL("F11"));
    m->MinW(240);
    return m;
}

static component::PopupMenu* VsHelpMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("vs-menu-help"));
    m->MenuWithAction(VsTrS("关于 gpui-kit", "About gpui-kit"), VsActAbout);
    m->MenuWithAction(VsTrS("文档", "Docs"), VsActDocs);
    m->MinW(200);
    return m;
}

// The application icon's menu: the system menu a window's left corner has.
static component::PopupMenu* VsSystemMenu(Ctx* cx) {
    component::PopupMenu* m =
        component::PopupMenu::New(cx, StrL("vs-menu-system"));
    m->Menu(VsTrS("最小化", "Minimize"), IconName::WindowMinimize)->Action(VsActMinimize);
    m->Menu(VsTrS("最大化", "Maximize"), IconName::WindowMaximize)->Action(VsActMaximize);
    m->Separator();
    m->Menu(VsTrS("关闭", "Close"), IconName::WindowClose)->Action(VsActCloseWindow);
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
    bar->Menu(VsTrS("文件", "File"), VsFileMenu(cx));
    bar->Menu(VsTrS("编辑", "Edit"), VsEditMenu(cx));
    bar->Menu(VsTrS("视图", "View"), VsViewMenu(cx));
    bar->Menu(VsTrS("生成", "Build"), VsBuildMenu(cx));
    bar->Menu(VsTrS("帮助", "Help"), VsHelpMenu(cx));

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
             VsTr("%s  —  gpui-kit VS 模拟器", "%s  —  gpui-kit VS Simulator"),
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
                             VsTr("新建 (Ctrl+N)", "New (Ctrl+N)"), VsActNew));
    file->Child(VsToolButton(cx, "vs-tb-open", IconName::FolderOpen,
                             VsTr("打开 (Ctrl+O)", "Open (Ctrl+O)"), VsActOpen));
    file->Child(VsToolButton(cx, "vs-tb-save", IconName::FileText,
                             VsTr("保存 (Ctrl+S)", "Save (Ctrl+S)"), VsActSave));

    component::ToolbarGroup* edit =
        component::ToolbarGroup::New(cx, StrL("vs-tb-edit"))->Gap(1);
    edit->Child(VsToolButton(cx, "vs-tb-undo", IconName::Undo,
                             VsTr("撤销 (Ctrl+Z)", "Undo (Ctrl+Z)"), VsActUndo));
    edit->Child(VsToolButton(cx, "vs-tb-redo", IconName::Redo,
                             VsTr("重做 (Ctrl+Y)", "Redo (Ctrl+Y)"), VsActRedo));

    component::ToolbarGroup* build =
        component::ToolbarGroup::New(cx, StrL("vs-tb-build"))->Gap(1);
    build->Child(VsToolButton(cx, "vs-tb-build", IconName::Settings,
                              VsTr("生成解决方案 (F7)", "Build Solution (F7)"),
                              VsActBuild));
    build->Child(VsToolButton(cx, "vs-tb-rebuild", IconName::RefreshCw,
                              VsTr("重新生成", "Rebuild"), VsActRebuild));
    build->Child(VsToolButton(cx, "vs-tb-clean", IconName::Delete,
                              VsTr("清理解决方案", "Clean Solution"), VsActClean));

    component::ToolbarGroup* run =
        component::ToolbarGroup::New(cx, StrL("vs-tb-run"))->Gap(1);
    run->Child(VsToolButton(cx, "vs-tb-run", IconName::Play,
                            VsTr("开始执行 (F5)", "Start Without Debugging (F5)"),
                            VsActRun));
    run->Child(VsToolButton(cx, "vs-tb-debug", IconName::SquareTerminal,
                            VsTr("开始调试 (F11)", "Start Debugging (F11)"),
                            VsActDebug));

    component::ToolbarGroup* view =
        component::ToolbarGroup::New(cx, StrL("vs-tb-view"))->Gap(1);
    view->Child(VsToolButton(cx, "vs-tb-explorer", IconName::PanelLeft,
                             VsTr("解决方案资源管理器", "Solution Explorer"),
                             VsActExplorer));
    view->Child(VsToolButton(cx, "vs-tb-output", IconName::PanelBottom,
                             VsTr("输出", "Output"), VsActOutput));
    view->Child(VsToolButton(cx, "vs-tb-theme", IconName::Moon,
                             VsTr("切换主题", "Toggle Theme"), VsActTheme));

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
        {"vs-ex-new", IconName::Plus, VsTr("新建项", "New Item"), VsActNew},
        {"vs-ex-refresh", IconName::RefreshCw, VsTr("刷新", "Refresh"), VsActRefresh},
        {"vs-ex-collapse", IconName::ChevronsUpDown,
         VsTr("全部折叠", "Collapse All"), VsActCollapseAll},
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
                       VsTrS("没有错误，也没有警告。", "No errors and no warnings."))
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
        {VsTr("文件", "File"), row.name},
        {VsTr("路径", "Path"), row.folder ? "gpui-kit" : "gpui-kit/…"},
        {VsTr("工具链", "Toolchain"), "clang-cl 22 / MSVC 14.5"},
        {VsTr("标准", "Standard"), "C++20"},
        {VsTr("目标", "Target"), "Windows x64"},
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
    def.title = VsTrS("解决方案资源管理器", "Solution Explorer");
    def.render = VsRenderExplorer;
    def.data = (void*)self;
    def.closable = false;
    self->pExplorer = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("output");
    def.title = VsTrS("输出", "Output");
    def.render = VsRenderOutput;
    def.data = (void*)self;
    def.closable = false;
    self->pOutput = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("errors");
    def.title = VsTrS("错误列表", "Error List");
    def.render = VsRenderErrors;
    def.data = (void*)self;
    def.closable = false;
    self->pErrors = DockAddPanelDef(s, def);

    def = {};
    def.name = StrL("properties");
    def.title = VsTrS("属性", "Properties");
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
    def.title = VsTrS("预览", "Preview");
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
        VsWrite(self, VsTrS("gpui-kit Visual Studio 模拟器已启动。",
                            "gpui-kit Visual Studio simulator started."));
        VsWrite(self, VsTrS("------ 生成开始: 项目 gpui-kit, 配置 Release x64 ------",
                            "------ Build started: project gpui-kit, configuration Release x64 ------"));
        VsWrite(self, StrL("1>gpui.cpp"));
        VsWrite(self, VsTrS("1>已用时间 00:00:12.48", "1>Time elapsed 00:00:12.48"));
        VsWrite(self, StrL("1>gpui-kit.lib -> build\\Release\\gpui-kit.lib"));
        VsWrite(self, VsTrS("========== 生成: 成功 1 个，失败 0 个，已跳过 0 个 ==========",
                            "========== Build: 1 succeeded, 0 failed, 0 skipped =========="));
        VsWrite(self, VsTrS("提示: 点击左侧文件、拖动标签页，或打开「视图」菜单。",
                            "Tip: click a file on the left, drag a tab, or open the View menu."));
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
                 VsTr("行 %d，列 %d    %s    UTF-8    %s    %s",
                      "Ln %d, Col %d    %s    UTF-8    %s    %s"),
                 at.row + 1, at.column + 1, kRows[self->selected].name,
                 VsTr(self->dark ? "暗色" : "亮色",
                      self->dark ? "Dark" : "Light"), lang);
    } else {
        snprintf(right, sizeof(right), "%s    UTF-8    %s",
                 kRows[self->selected].name,
                 VsTr(self->dark ? "暗色" : "亮色",
                      self->dark ? "Dark" : "Light"));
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
                        VsTrS("在这里输入代码，支持中文输入法…",
                              "Type code here; IME input is supported…"));
    InputSetValue(&self->code, Str(VsBody(mainCpp)));
    self->search.kind = InputKind::Input;
    InputSetPlaceholder(&self->search,
                        VsTrS("搜索 (Ctrl+Q)", "Search (Ctrl+Q)"));
    snprintf(self->status, sizeof(self->status), "%s", VsTr("就绪", "Ready"));
}

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();
    component::Init(app);
    ThemeSet(app, ThemeMode::Light);

    Entity<VsApp> view = EntityNew<VsApp>(app);
    VsInitState(app, view.Get(app));

    WinOpts opts = {};
    // The title bar is the application's: it draws the icon, the menus and the
    // tool bar, and the runtime fills it with the window's own buttons.
    opts.clientTitleBar = true;
    Window* win = KitOpenWindow(
        app, VsTrS("gpui-kit — VS 模拟器", "gpui-kit — VS Simulator"), 1360,
        880, view.id, opts);
    (void)win;

    int rc = AppRun(app);
    AppFree(app);
    return rc;
}
