/* The whole test framework: utassert(cond), a pass counter, and a failure
   report. Ported tests live next to it, one file per Rust module.

   A test is a plain function. It is not registered anywhere; GpuiMain() in
   tests.cpp calls it. That is enough for a tree this size and keeps the
   harness to the few lines below. */

#include "gpui.h"

using namespace gpui;

// Counted by every utassert, whether it passed or not.
extern int gTestChecks;
extern int gTestFailures;
// The suite currently running, so a failure line says where it came from.
// Structural fixtures without a paint backend can resolve lazy text styles
// before inspecting descendants, without shaping or applying refinements.
inline void TestPrepareTextStyles(gpui::PaintCtx* paint, gpui::El* element,
                                  gpui::Rgba inherited) {
    if (!element) return;
    if (element->lifecycle && element->lifecycle->prepareStyle) {
        element->lifecycle
            ->prepareStyle(paint, element, inherited, element->lifecycle->user);
    }
    gpui::Rgba color =
        element->style.hasColor ? element->style.color : inherited;
    for (gpui::El* child = element->first; child; child = child->next) {
        TestPrepareTextStyles(paint, child, color);
    }
}

extern const char* gTestSuite;

void TestFailed(const char* cond, const char* file, int line);
void TestSuite(const char* name);
int TestPaintFocusRings(Window* win, Bounds* first = nullptr);

#define utassert(cond)                             \
    do {                                           \
        gTestChecks++;                             \
        if (!(cond)) {                             \
            TestFailed(#cond, __FILE__, __LINE__); \
        }                                          \
    } while (0)

// Floats come out of layout arithmetic, so most comparisons are approximate.
// The tolerance is a thousandth of a pixel: tight enough that a wrong formula
// fails, loose enough that the order of two additions does not.
bool TestNear(float a, float b);
// False under -markdown=mini, whose contract (src/markdown-mini/readme.md)
// leaves out raw HTML, task lists, math, frontmatter, reference definitions
// and source positions; a test of those runs only against the full parser.
bool TestMarkdownIsFull();

#define utassertnear(a, b) utassert(TestNear((a), (b)))

// Desktop decode runs on a worker the way GPUI's ImageAssetLoader does.
// PaintApp-only tests stay synchronous (no executor). AppNew tests pump.
inline RenderImage* ImageForSrcReady(PaintApp* pa, Str src) {
    RenderImage* img = ImageForSrc(pa, src);
    if (img || ImageSrcState(pa, src) != ImageLoadState::Loading) {
        return img;
    }
    ExecWaitIdle(8000);
    return ImageForSrc(pa, src);
}

inline RenderImage* ImageForSrcReady(const ImageLookup& cx, Str src) {
    RenderImage* img = ImageForSrc(cx, src);
    if (img || ImageSrcState(cx, src) != ImageLoadState::Loading) {
        return img;
    }
    ExecWaitIdle(8000);
    return ImageForSrc(cx, src);
}

inline RenderImage* ImageForSourceReady(PaintApp* pa,
                                        const ImageSource& source) {
    RenderImage* img = ImageForSource(pa, source);
    if (img || ImageSourceState(pa, source) != ImageLoadState::Loading) {
        return img;
    }
    ExecWaitIdle(8000);
    return ImageForSource(pa, source);
}

void TestBackground();
void TestIndexPath();
void TestAutoScroll();
void TestThemeRegistry();
void TestPositioner();
void TestScale();
void TestFrameSampler();
void TestTitleBar();
void TestTextBoundary();
void TestTextView();
void TestSyntax();
void TestSlider();
void TestSelectionFocus();
void TestPagination();
void TestNumberInput();
void TestOtpInput();
void TestTimeField();
void TestSelect();
void TestDialog();
void TestTooltip();
void TestDiff();
void TestQuestionnaire();
void TestSheet();
void TestMotion();
void TestScrollbar();
void TestInputCompletion();
void TestInputSnippet();
void TestInputRename();
void TestInputHighlights();
void TestInputCommands();
void TestInputBrackets();
void TestScrollBounce();
void TestScrollBounceLifecycle();
void TestTouchSelection();
void TestThemeSettings();
void TestResizable();
void TestRevealFocus();
void TestTree();
void TestNavStack();
void TestCalendar();
void TestCarousel();
void TestColorPicker();
void TestToast();
void TestVirtualList();
void TestVirtualListSelection();
void TestTask();
void TestTaffy();
void TestMarkdown();
void TestHtml5ever();
void TestGpuiBlockLayout();
void TestMinSize();
void TestDatePicker();
void TestPopup();
void TestTextSelection();
void TestRope();
void TestMaskPattern();
void TestUndoManager();
void TestInputState();
void TestInputGroup();
void TestSearchMatcher();
void TestFoldMap();
void TestFunc();
void TestTextWrapper();
void TestUnicodeLinebreak();
void TestList();
void TestSelection();
void TestPopupMenu();
void TestMenuA11y();
void TestDataTable();
void TestDataTableWorkflows();
void TestDock();
void TestTab();
void TestSetting();
void TestCommand();
void TestNotification();
void TestSearchableList();
void TestPickerFocus();
void TestSidebar();
void TestWindowBorder();
void TestAttachment();
void TestAvatar();
void TestBubble();
void TestMarker();
void TestMessage();
void TestMessageScroller();
void TestShimmer();
void TestShortcutInput();
void TestSkeleton();
void TestRadio();
void TestSpeech();
void TestSpeechDemo();
void TestKbd();
void TestNativeMenu();
void TestAppMenu();
void TestI18n();
void TestLayoutReuse();
void TestLayoutDirection();
void TestImageCache();
void TestRoot();
void TestSankey();
void TestJson();
void TestGridAreaLayout();
void TestGridLayoutState();
void TestGridLayoutElement();
void TestInspector();
void TestThemeColor();
void TestThemeFont();
void TestColor();
void TestWryUri();
void TestWryWebKitGtk();
void TestAutocorrect();
void TestObservers();
void TestStyleEq();
void TestScrollbarMotion();
void TestAnchorFlip();
void TestDockState();
void TestFocusTrap();
void TestKeymap();
void TestEventEmitter();
void TestListSettings();
void TestStateStyle();
void TestClick();
void TestFileDrop();
void TestDragOut();
void TestPinch();
void TestGesture();
void TestCursorImage();
void TestPrompts();
void TestPathPrompts();
void TestVec();
void TestElementId();
void TestHoverCard();
void TestArena();
void TestArenaVec();
void TestDrawOps();
void TestHttp();
void TestArenaStr();
void TestFmt();
void TestStr();
void TestGeometry();
void TestExecutor();
void TestAppGlobals();
void TestBuilderCapacity();
void TestHistory();
void TestTag();
void TestAccessibility();
void TestButton();
void TestButtonGroup();
void TestToggleGroup();
void TestStyled();
void TestIcon();
void TestKeyedState();
void TestWindowExt();
void TestWindowFrame();
void TestToolbar();
void TestDescriptionList();
void TestLabel();
void TestGroupBox();
void TestSizing();
void TestChart();
void TestForm();
void TestDriverTransport();
void TestQuickJs();
void TestShellCore();
void TestShellStyle();
void TestComponentShell();
void TestShellBundle();
// Generated by cmd/update-shell-types.ts: what gpui-component-shell writes.
void AppendRustComponentDeclarations(StrBuilder* out);
void AppendRustComponentElementUnion(StrBuilder* out);
void TestShellDependencies();
void TestShellDock();
void TestShellRoot();
void TestScene();
void TestRuntimeArgs();
