/* The test runner. Builds like an example — it implements GpuiMain and links
   the same amalgam — but the Windows link gives it a console subsystem, so
   printf reaches the terminal that started it.

   Most tests here port one in .work/gpui-component at the pin in
   cmd/run.ts, and say which Rust module they came from; the few that pin a
   local runtime contract say so in their header. */

#include "Test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

int gTestChecks = 0;
int gTestFailures = 0;
const char* gTestSuite = "";

// GPUI_TEST_TRACE=1 names each suite as it starts, so a run that hangs or
// dies without a FAIL line still says where it was. Read once, in GpuiMain.
static bool gTestTrace = false;

void TestSuite(const char* name) {
    gTestSuite = name;
    if (gTestTrace) {
        printf("suite: %s\n", name);
        fflush(stdout);
    }
}

void TestFailed(const char* cond, const char* file, int line) {
    gTestFailures++;
    printf("FAIL %s: %s(%d): %s\n", gTestSuite, file, line, cond);
    fflush(stdout);
}

// Built with -markdown=full rather than -markdown=mini. Defined here, out of
// line, so a suite that skips on it does not leave code the compiler can
// prove unreachable.
bool TestMarkdownIsFull() {
#if GPUI_MARKDOWN_FULL
    return true;
#else
    return false;
#endif
}

bool TestNear(float a, float b) {
    return fabsf(a - b) < 0.001f;
}

void TestDriver();

int GpuiMain(int argc, char** argv) {
    const char* trace = getenv("GPUI_TEST_TRACE");
    gTestTrace = trace && *trace && *trace != '0';
    TestSuite("runtime argv");
    utassert(argc >= 1 && argv && argv[argc] == nullptr);
    for (int i = 0; i < argc; i++) {
        Str arg(argv[i]);
        utassert(!base::StrStartsWith(arg, "__scene=") &&
                 !base::StrStartsWith(arg, "__layout_reuse="));
    }

    // No test reaches the network. A suite that did would fail on a machine
    // without one and be slow on a machine with one, so the client is off for
    // the whole run and the fetch table starts nothing.
    HttpSetEnabled(false);

    TestDriverTransport();
    TestBackground();
    TestIndexPath();
    TestAutoScroll();
    TestThemeRegistry();
    TestPositioner();
    TestScale();
    TestFrameSampler();
    TestTitleBar();
    TestTextBoundary();
    TestTextView();
    TestSyntax();
    TestSlider();
    TestSelectionFocus();
    TestPagination();
    TestNumberInput();
    TestOtpInput();
    TestTimeField();
    TestSelect();
    TestDialog();
    TestTooltip();
    TestDiff();
    TestQuestionnaire();
    TestSheet();
    TestMotion();
    TestScrollbar();
    TestInputCompletion();
    TestInputSnippet();
    TestInputRename();
    TestInputHighlights();
    TestInputCommands();
    TestInputBrackets();
    TestScrollBounce();
    TestScrollBounceLifecycle();
    TestDriver();
    TestTouchSelection();
    TestThemeSettings();
    TestResizable();
    TestRevealFocus();
    TestTree();
    TestNavStack();
    TestCalendar();
    TestCarousel();
    TestColorPicker();
    TestToast();
    TestVirtualList();
    TestVirtualListSelection();
    TestTask();
    TestTaffy();
    TestMarkdown();
    TestHtml5ever();
    TestGpuiBlockLayout();
    TestMinSize();
    TestDatePicker();
    TestPopup();
    TestTextSelection();
    TestRope();
    TestMaskPattern();
    TestUndoManager();
    TestInputState();
    TestInputGroup();
    TestSearchMatcher();
    TestFoldMap();
    TestFunc();
    TestTextWrapper();
    TestUnicodeLinebreak();
    TestList();
    TestSelection();
    TestPopupMenu();
    TestMenuA11y();
    TestDataTable();
    TestDataTableWorkflows();
    TestDock();
    TestTab();
    TestSetting();
    TestCommand();
    TestNotification();
    TestSearchableList();
    TestPickerFocus();
    TestSidebar();
    TestWindowBorder();
    TestAttachment();
    TestAvatar();
    TestBubble();
    TestMarker();
    TestMessage();
    TestMessageScroller();
    TestShimmer();
    TestShortcutInput();
    TestSkeleton();
    TestRadio();
    TestSpeech();
    TestSpeechDemo();
    TestKbd();
    TestNativeMenu();
    TestAppMenu();
    TestI18n();
    TestLayoutReuse();
    TestLayoutDirection();
    TestImageCache();
    TestRoot();
    TestSankey();
    TestJson();
    TestGridAreaLayout();
    TestGridLayoutState();
    TestGridLayoutElement();
    TestInspector();
    TestThemeColor();
    TestThemeFont();
    TestColor();
    TestWryUri();
    TestWryWebKitGtk();
    TestAutocorrect();
    TestObservers();
    TestStyleEq();
    TestScrollbarMotion();
    TestAnchorFlip();
    TestDockState();
    TestFocusTrap();
    TestKeymap();
    TestEventEmitter();
    TestListSettings();
    TestStateStyle();
    TestClick();
    TestFileDrop();
    TestDragOut();
    TestPinch();
    TestGesture();
    TestCursorImage();
    TestPrompts();
    TestPathPrompts();
    TestVec();
    TestElementId();
    TestHoverCard();
    TestArena();
    TestArenaVec();
    TestDrawOps();
    TestHttp();
    TestArenaStr();
    TestStr();
    TestFmt();
    TestGeometry();
    TestExecutor();
    TestAppGlobals();
    TestBuilderCapacity();
    TestHistory();
    TestTag();
    TestAccessibility();
    TestButton();
    TestButtonGroup();
    TestToggleGroup();
    TestStyled();
    TestIcon();
    TestKeyedState();
    TestWindowExt();
    TestWindowFrame();
    TestToolbar();
    TestDescriptionList();
    TestLabel();
    TestGroupBox();
    TestSizing();
    TestChart();
    TestForm();
    TestQuickJs();
    TestShellCore();
    TestShellStyle();
    TestComponentShell();
    TestShellBundle();
    TestShellDependencies();
    TestShellDock();
    TestShellRoot();
    TestScene();
    // Last because it deliberately changes the process-wide paint options.
    TestRuntimeArgs();

    if (gTestFailures == 0) {
        printf("ok: %d checks\n", gTestChecks);
        return 0;
    }
    printf("FAILED: %d of %d checks\n", gTestFailures, gTestChecks);
    return 1;
}
