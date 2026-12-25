// gpui-kit crates/base/src/scroll_bounce.rs, wheel_lifecycle and
// wheel_sibling_interruption (5ac8a172).
#include "Test.h"
#include "gpui.h"

using namespace gpui;

struct LifecycleArea {
    float offset = 0;
    float viewport = 0;
    float content = 0;
    float paintedY = 0;
    PositiveScroll slot;

    float Origin() const { return paintedY + offset; }

    static void Paint(PaintCtx*, El* e, void* user) {
        ((LifecycleArea*)user)->paintedY = e->y;
    }

    El* Marker(Ctx* cx, float height) {
        El* el = Div(cx->a)->H(height)->Shrink0();
        el->customPaint = &Paint;
        el->customUser = this;
        return el;
    }
};

struct LifecycleView {
    LifecycleArea outer;
    LifecycleArea inner;
    LifecycleArea later;
    bool siblings = false;

    static void Scrolled(LifecycleView* self, Ctx* cx, const ScrollEvent* ev,
                         int64_t area) {
        auto* slot = area == 0   ? &self->outer
                     : area == 1 ? &self->inner
                                 : &self->later;
        slot->offset = ev->offsetY;
        Notify(cx);
    }

    static El* Wrap(Ctx* cx, LifecycleArea* area, int64_t index, Str id,
                    float height, El* content) {
        area->slot = {&area->offset, &area->viewport, &area->content, true};
        auto* scroll = Div(cx->a)
                           ->ScrollId(HashClickId(id))
                           ->H(height)
                           ->W(200)
                           ->FlexCol()
                           ->Shrink0()
                           ->ScrollY(area->offset)
                           ->Child(content);
        return ScrollBounce::New(cx, id, PositiveScrollHandle(&area->slot),
                                 scroll)
            ->Measure(&area->slot)
            ->OnScroll(Listen(cx, &LifecycleView::Scrolled, index))
            ->Enabled(true)
            ->IntoEl();
    }

    static El* Render(LifecycleView* self, Ctx* cx) {
        auto* content =
            Div(cx->a)
                ->FlexCol()
                ->Shrink0()
                ->Child(self->outer.Marker(cx, self->siblings ? 50.f : 100.f))
                ->Child(Wrap(cx, &self->inner, 1, StrL("earlier"), 100,
                             self->inner.Marker(cx, 400)));
        if (self->siblings) {
            content->Child(Wrap(cx, &self->later, 2, StrL("later"), 100,
                                self->later.Marker(cx, 400)));
        }
        content->Child(Div(cx->a)->H(600)->Shrink0());
        return Wrap(cx, &self->outer, 0, StrL("outer"), 300, content);
    }
};

struct LifecycleTest {
    App* app = nullptr;
    Window* win = nullptr;
    LifecycleView* view = nullptr;
    bool reduced = false;

    explicit LifecycleTest(float childOffset = 0, bool siblings = false) {
        reduced = MotionReduced();
        app = TestAppNew();
        MotionSetReduced(false, app);
        auto entity = EntityNew<LifecycleView>(app);
        view = entity.Get(app);
        view->inner.offset = siblings ? 0 : childOffset;
        view->later.offset = siblings ? childOffset : 0;
        view->siblings = siblings;
        win = TestWindowOpen(app, entity, 200, 360);
    }

    ~LifecycleTest() {
        TestAppFree(app);
        MotionSetReduced(reduced);
    }

    void Packet(float dy, TouchPhase phase, float y = 150, float dx = 0) {
        PlatformInput packet = InputScrollWheel(50, y, dx, dy, true, {}, phase);
        WindowDispatchInput(win, &packet);
    }

    void Swipe(float dy, TouchPhase phase, float y = 150) {
        Packet(dy, phase, y);
        TestDraw(win);
    }

    void Wait(int ms) {
        TestAdvanceClock(app, ms);
        TestDraw(win);
    }

    void Settle() {
        for (int i = 0; i < 120; i++) Wait(16);
    }
};

static void ExpectOuterStretch(LifecycleTest* test) {
    auto& outer = test->view->outer;
    auto& inner = test->view->inner;
    utassertnear(outer.offset, 0);
    utassertnear(inner.offset, 0);
    utassert(outer.Origin() > 0);
    utassertnear(inner.Origin() - outer.Origin(), 100);
}

static void FreshEdgeGesturesChooseTheSameOwnerAcrossPaints() {
    struct Case {
        float start;
        TouchPhase next;
        bool paint;
    };
    for (Case c : {
             Case{30, TouchPhase::Moved, true},
             Case{0, TouchPhase::Moved, true},
             Case{0, TouchPhase::Moved, false},
             Case{0, TouchPhase::Started, true},
             Case{0, TouchPhase::Started, false},
         }) {
        LifecycleTest test;
        test.Packet(c.start, TouchPhase::Started);
        if (c.paint) TestDraw(test.win);
        test.Swipe(30, c.next);
        ExpectOuterStretch(&test);
        test.Swipe(30, TouchPhase::Moved);
        ExpectOuterStretch(&test);
    }
}

// page_wheel_uses_the_viewport_of_each_nested_scroll_owner.
static void PageWheelUsesTheViewportOfEachNestedScrollOwner() {
    LifecycleTest test;
    auto& outer = test.view->outer;
    auto& inner = test.view->inner;
    float innerOrigin = inner.Origin() - outer.Origin();
    auto pageDown = [&]() {
        PlatformInput packet =
            InputScrollWheelPages(test.app, 100, 150, 0, -1, {});
        WindowDispatchInput(test.win, &packet);
        TestDraw(test.win);
    };
    for (float offset : {100.f, 200.f, 300.f}) {
        pageDown();
        utassertnear(inner.offset, offset);
        utassertnear(outer.offset, 0);
        utassertnear(inner.Origin() - outer.Origin(), innerOrigin);
    }
    pageDown();
    utassertnear(inner.offset, 300);
    utassertnear(outer.offset, 300);
}

static void AnUnmovedTouchOutlivesTheMomentumGap() {
    LifecycleTest test;
    test.Swipe(0, TouchPhase::Started);
    test.Wait(300);
    test.Swipe(30, TouchPhase::Moved);
    ExpectOuterStretch(&test);
}

static void TerminalPacketsReleaseTheAcquiredViewport() {
    for (bool outerOwns : {true, false}) {
        for (TouchPhase terminal : {TouchPhase::Ended, TouchPhase::Cancelled}) {
            for (float dx : {0.f, 30.f}) {
                for (int rest : {0, 300}) {
                    LifecycleTest test;
                    auto& outer = test.view->outer;
                    auto& inner = test.view->inner;
                    if (outerOwns) {
                        test.Swipe(30, TouchPhase::Started);
                        utassert(outer.Origin() > 0);
                    } else {
                        test.Swipe(-200, TouchPhase::Started);
                        test.Swipe(-200, TouchPhase::Moved);
                        utassertnear(inner.offset, 300);
                        utassert(inner.Origin() < 100);
                    }
                    float heldOuter = outer.Origin();
                    float heldInner = inner.Origin();
                    float logicalInner = inner.offset;
                    test.Swipe(0, TouchPhase::Moved);
                    test.Wait(rest);
                    utassertnear(outer.Origin(), heldOuter);
                    utassertnear(inner.Origin(), heldInner);
                    test.Packet(0, terminal, 150, dx);
                    test.Settle();
                    utassertnear(outer.Origin(), 0);
                    utassertnear(inner.Origin(), 100);
                    utassertnear(outer.offset, 0);
                    utassertnear(inner.offset, logicalInner);
                }
            }
        }
    }
}

static void AnAcquiredOuterGestureKeepsItsInwardReversal() {
    LifecycleTest test;
    auto& outer = test.view->outer;
    auto& inner = test.view->inner;
    test.Swipe(30, TouchPhase::Started);
    utassert(outer.Origin() > 0);
    test.Swipe(-40, TouchPhase::Moved);
    utassert(outer.offset > 0);
    utassertnear(inner.offset, 0);
    utassertnear(outer.Origin(), 0);
    float outerOffset = outer.offset;
    test.Swipe(-20, TouchPhase::Started);
    utassertnear(inner.offset, 20);
    utassertnear(outer.offset, outerOffset);
    test.Swipe(0, TouchPhase::Ended);
    test.Wait(300);
    test.Swipe(-10, TouchPhase::Moved);
    utassertnear(inner.offset, 30);
    utassertnear(outer.offset, outerOffset);
}

static void ANewChildGestureReleasesThePreviousOuterEdge() {
    LifecycleTest test;
    test.Swipe(30, TouchPhase::Started);
    utassert(test.view->outer.Origin() > 0);
    test.Swipe(-20, TouchPhase::Started);
    utassertnear(test.view->inner.offset, 20);
    test.Swipe(0, TouchPhase::Ended);
    test.Settle();
    utassertnear(test.view->outer.Origin(), 0);
    utassertnear(test.view->outer.offset, 0);
    utassertnear(test.view->inner.offset, 20);
}

static void ZeroStartsCatchSelectedHeldAndReturningEdges() {
    for (bool returning : {false, true}) {
        LifecycleTest test;
        test.Swipe(30, TouchPhase::Started, 20);
        if (returning) {
            test.Packet(0, TouchPhase::Ended, 20);
            test.Wait(64);
        }
        auto& outer = test.view->outer;
        float caught = outer.Origin();
        utassert(caught > 0);
        test.Swipe(0, TouchPhase::Started, 20);
        utassertnear(outer.Origin(), caught);
        test.Wait(300);
        utassertnear(outer.Origin(), caught);
        test.Packet(0, TouchPhase::Ended, 20);
        test.Settle();
        utassertnear(outer.Origin(), 0);
        utassertnear(outer.offset, 0);
        utassertnear(test.view->inner.offset, 0);
    }
}

static void TerminalDeltasScrollTheirOwnerOnce() {
    for (bool outerOwns : {true, false}) {
        for (TouchPhase terminal : {TouchPhase::Ended, TouchPhase::Cancelled}) {
            for (float start : {0.f, -20.f}) {
                for (bool paint : {false, true}) {
                    LifecycleTest test(outerOwns ? 300.f : 0.f);
                    auto& outer = test.view->outer;
                    auto& inner = test.view->inner;
                    test.Packet(start, TouchPhase::Started);
                    if (paint) TestDraw(test.win);
                    test.Swipe(-30, terminal);
                    float expectedOuter = outerOwns ? 30 - start : 0;
                    float expectedInner = outerOwns ? 300 : 30 - start;
                    utassertnear(outer.offset, expectedOuter);
                    utassertnear(inner.offset, expectedInner);
                    test.Settle();
                    utassertnear(outer.offset, expectedOuter);
                    utassertnear(inner.offset, expectedInner);
                    utassertnear(outer.Origin(), 0);
                    utassertnear(inner.Origin(), 100 - expectedOuter);
                }
            }
        }
    }
}

static void ANewSiblingOrPageReleasesAnAcquiredInnerEdge() {
    for (bool stretch : {false, true}) {
        for (TouchPhase terminal : {TouchPhase::Ended, TouchPhase::Cancelled}) {
            for (bool sibling : {false, true}) {
                LifecycleTest test(250, sibling);
                auto& area = sibling ? test.view->later : test.view->inner;
                test.Swipe(stretch ? -60.f : -50.f, TouchPhase::Started,
                           sibling ? 200.f : 150.f);
                utassertnear(area.offset, 300);
                if (stretch) utassert(area.Origin() < (sibling ? 150 : 100));
                if (sibling) test.Packet(0, TouchPhase::Started, 75);
                test.Packet(-10, terminal, sibling ? 75.f : 20.f);
                test.Settle();
                float moved = sibling ? 0.f : 10.f;
                utassertnear(test.view->outer.offset, moved);
                utassertnear(area.Origin(), (sibling ? 150 : 100) - moved);
                utassertnear(area.offset, 300);
                if (sibling) {
                    utassertnear(test.view->inner.offset, 10);
                    test.Swipe(-10, TouchPhase::Moved, 200);
                    utassertnear(test.view->outer.offset, 10);
                }
            }
        }
    }
}

static void AReleaseOutsideTheOwnerSettlesWithoutMoreInput() {
    for (TouchPhase terminal : {TouchPhase::Ended, TouchPhase::Cancelled}) {
        for (bool stretch : {false, true}) {
            for (float y : {20.f, 320.f}) {
                LifecycleTest test(280);
                auto& inner = test.view->inner;
                test.Swipe(stretch ? -30.f : -20.f, TouchPhase::Started);
                utassertnear(inner.offset, 300);
                utassert(stretch ? inner.Origin() < 100
                                 : inner.Origin() == 100);
                test.Packet(0, terminal, y);
                test.Settle();
                utassertnear(inner.offset, 300);
                utassertnear(inner.Origin(), 100);
                utassertnear(test.view->outer.offset, 0);
                if (!stretch) {
                    test.Swipe(-10, TouchPhase::Moved);
                    utassertnear(test.view->outer.offset, 10);
                    utassertnear(inner.Origin(), 90);
                }
            }
        }
    }
}

static void ASiblingTerminalOutweighsAZeroRestPacket() {
    for (TouchPhase terminal : {TouchPhase::Ended, TouchPhase::Cancelled}) {
        for (bool stretch : {false, true}) {
            LifecycleTest test(250, true);
            auto& later = test.view->later;
            test.Swipe(stretch ? -60.f : -50.f, TouchPhase::Started, 200);
            utassertnear(later.offset, 300);
            test.Packet(0, TouchPhase::Moved, 75);
            test.Packet(0, terminal, 75);
            test.Settle();
            utassertnear(later.offset, 300);
            utassertnear(later.Origin(), 150);
            utassertnear(test.view->inner.offset, 0);
            utassertnear(test.view->outer.offset, 0);
            test.Swipe(-10, TouchPhase::Moved, 200);
            utassertnear(test.view->outer.offset, 10);
            utassertnear(later.Origin(), 140);
        }
    }
}

// gpui-kit crates/base/src/input/base/element.rs, wheel_input_boundaries.
struct LifecycleInputView {
    InputState input;
    LifecycleArea page;
    Entity<LifecycleInputView> identity;
    bool inPage = false;
    int stopped = 0;

    static void Stop(LifecycleInputView* self, Ctx*,
                     const ScrollWheelEvent* ev) {
        self->stopped++;
        const_cast<ScrollWheelEvent*>(ev)->propagate = false;
    }

    static El* Token(Ctx* cx, const InlineTokenContext*, void* user) {
        auto* self = (LifecycleInputView*)user;
        return Div(cx->a)
            ->Click(HashClickId(StrL("wheel-blocker")))
            ->W(60)
            ->H(16)
            ->OnScrollWheel(ListenTo(self->identity, &Stop));
    }

    static void OnPageScroll(LifecycleInputView* self, Ctx* cx,
                             const ScrollEvent* ev) {
        self->page.offset = ev->offsetY;
        Notify(cx);
    }

    static El* Render(LifecycleInputView* self, Ctx* cx) {
        El* frame = InputBase::New(cx, StrL("padded-input"), true)
                        ->BindInputText(&self->input)
                        ->W(240)
                        ->H(160)
                        ->Shrink0()
                        ->ClipY()
                        ->ScrollY(InputLayoutScrollY(&self->input))
                        ->ScrollX(self->input.scrollX)
                        ->ScrollFromPath()
                        ->Child(gpui::Textarea::New(cx, &self->input));
        if (!self->inPage) return frame;
        auto& page = self->page;
        page.slot = {&page.offset, &page.viewport, &page.content, true};
        auto* scroll = Div(cx->a)
                           ->ScrollId(HashClickId(StrL("padded-page")))
                           ->W(240)
                           ->H(300)
                           ->FlexCol()
                           ->ScrollY(page.offset)
                           ->Child(page.Marker(cx, 100))
                           ->Child(frame)
                           ->Child(Div(cx->a)->H(600)->Shrink0());
        return ScrollBounce::New(cx, StrL("padded-bounce"),
                                 PositiveScrollHandle(&page.slot), scroll)
            ->Measure(&page.slot)
            ->OnScroll(Listen(cx, &OnPageScroll))
            ->Enabled(true)
            ->IntoEl();
    }
};

struct LifecycleInputTest {
    App* app = nullptr;
    Window* win = nullptr;
    LifecycleInputView* view = nullptr;
    InputState* input = nullptr;
    bool reduced = false;

    explicit LifecycleInputTest(bool bounce = true, bool token = false,
                                bool inPage = false, float pageOffset = 0) {
        reduced = MotionReduced();
        app = TestAppNew();
        MotionSetReduced(false, app);
        auto entity = EntityNew<LifecycleInputView>(app);
        view = entity.Get(app);
        view->identity = entity;
        input = &view->input;
        view->inPage = inPage;
        view->page.offset = pageOffset;
        input->kind = InputKind::Textarea;
        input->softWrap = false;
        InputSetScrollBounce(input, bounce);
        InputSetEditorPaddings(input, Edges::New(16, 16, 16, 16));
        StrBuilder text;
        text.Append(StrL("@a "));
        for (int line = 0; line < 40; line++) {
            for (int word = 0; word < 32; word++) {
                text.Append(StrL("a long unwrapped row "));
            }
            text.Append(StrL("\n"));
        }
        InputSetValue(input, Str(text.els, len(&text)));
        win = TestWindowOpen(app, entity, 240, inPage ? 400.f : 160.f);
        if (token) {
            utassert(InputReplaceRangeWithToken(
                         input, app, win, 0, 2,
                         InlineToken::New(StrL("wheel-blocker"), StrL("@a"))) ==
                     InlineTokenError::Ok);
            InputSetTokenPresentation(input, &LifecycleInputView::Token, view,
                                      nullptr, nullptr, false);
            TestDraw(win);
        }
    }

    ~LifecycleInputTest() {
        TestAppFree(app);
        MotionSetReduced(reduced);
    }

    Point Text() const {
        Bounds b = input->inputBounds;
        return {b.x + b.w * 0.5f, b.y + b.h * 0.5f};
    }

    Point Padding() const { return {8, Text().y}; }

    Bounds TokenBounds() {
        Bounds b = {};
        utassert(InputRangeToBounds(input, win, {0, 2}, &b));
        return b;
    }

    Point Token() {
        Bounds b = TokenBounds();
        return {b.x + b.w * 0.5f, b.y + b.h * 0.5f};
    }

    void SetOffset(float x, float y) {
        InputSetScrollOffset(input, app, win, {x, y});
        TestDraw(win);
    }

    void Packet(Point p, float dy, TouchPhase phase, float dx = 0) {
        PlatformInput packet =
            InputScrollWheel(p.x, p.y, dx, dy, true, {}, phase);
        WindowDispatchInput(win, &packet);
    }

    void Wait(int ms) {
        TestAdvanceClock(app, ms);
        TestDraw(win);
    }

    void Settle() {
        for (int i = 0; i < 120; i++) Wait(16);
    }
};

static void HorizontalPacketsMoveTextOnceWhileTheVerticalEdgeIsAcquired() {
    struct Case {
        TouchPhase phase;
        float dy;
        bool padding;
    };
    for (Case c : {
             Case{TouchPhase::Ended, 0, false},
             Case{TouchPhase::Ended, 0, true},
             Case{TouchPhase::Cancelled, 0, false},
             Case{TouchPhase::Cancelled, 0, true},
             Case{TouchPhase::Moved, -40, false},
         }) {
        LifecycleInputTest test;
        float bottom = (float)(test.input->contentH - test.input->viewH);
        test.SetOffset(100, bottom);
        utassertnear(test.input->scrollX, 100);
        test.SetOffset(0, bottom);
        test.Packet(test.Text(), -30, TouchPhase::Started);
        TestDraw(test.win);
        utassertnear((float)test.input->scrollY, bottom);
        utassert(InputBouncePaint(test.input, test.win) < 0);
        test.Packet(c.padding ? test.Padding() : test.Text(), c.dy, c.phase,
                    -30);
        TestDraw(test.win);
        utassertnear(test.input->scrollX, 30);
        utassertnear((float)test.input->scrollY, bottom);
        if (c.phase == TouchPhase::Moved) {
            utassert(InputBouncePaint(test.input, test.win) < 0);
            test.Packet(test.Text(), 0, TouchPhase::Ended);
        }
        test.Settle();
        utassertnear(test.input->scrollX, 30);
        utassertnear((float)test.input->scrollY, bottom);
        utassertnear(InputBouncePaint(test.input, test.win), 0);
    }
}

static void AnUnmovedTouchCanEndOnTheInputPadding() {
    {
        LifecycleInputTest test;
        test.Packet(test.Padding(), -30, TouchPhase::Started);
        test.Packet(test.Padding(), 0, TouchPhase::Ended);
        TestDraw(test.win);
        utassertnear((float)test.input->scrollY, 30);
        utassertnear(InputBouncePaint(test.input, test.win), 0);
    }
    for (TouchPhase terminal : {TouchPhase::Ended, TouchPhase::Cancelled}) {
        for (bool startOnPadding : {false, true}) {
            for (bool paintBetween : {false, true}) {
                LifecycleInputTest test;
                test.Packet(startOnPadding ? test.Padding() : test.Text(), 0,
                            TouchPhase::Started);
                if (paintBetween) TestDraw(test.win);
                test.Packet(test.Padding(), 30, terminal);
                TestDraw(test.win);
                utassertnear((float)test.input->scrollY, 0);
                utassert(InputBouncePaint(test.input, test.win) > 0);
                test.Settle();
                utassertnear((float)test.input->scrollY, 0);
                utassertnear(InputBouncePaint(test.input, test.win), 0);
            }
        }
    }
}

static void ATokenStoppingBubbleLeavesNoStaleClaim() {
    for (bool paints : {false, true}) {
        LifecycleInputTest test(false, true);
        test.Packet(test.Token(), 30, TouchPhase::Started);
        utassert(test.view->stopped == 1);
        utassertnear((float)test.input->scrollY, 0);
        if (paints) TestDraw(test.win);
        test.Packet(test.Padding(), -30, TouchPhase::Moved);
        TestDraw(test.win);
        utassert(test.view->stopped == 1);
        utassertnear((float)test.input->scrollY, 30);
        utassertnear(InputBouncePaint(test.input, test.win), 0);
    }
    LifecycleInputTest test(true, true, true);
    test.Packet(test.Token(), -30, TouchPhase::Started);
    utassert(test.view->stopped == 1);
    utassertnear((float)test.input->scrollY, 0);
    utassertnear(test.view->page.offset, 0);
    test.Packet(test.Text(), 30, TouchPhase::Started);
    TestDraw(test.win);
    utassert(test.view->page.Origin() > 0);
    utassertnear((float)test.input->scrollY, 0);
    utassertnear(InputBouncePaint(test.input, test.win), 0);
    test.Packet(test.Text(), 0, TouchPhase::Ended);
    test.Settle();
    utassertnear(test.view->page.Origin(), 0);
    utassertnear(test.view->page.offset, 0);
}

static void ANewPageGestureReleasesThePreviousInputEdge() {
    LifecycleInputTest test(true, false, true);
    float bottom = (float)(test.input->contentH - test.input->viewH);
    test.SetOffset(0, bottom - 20);
    test.Packet(test.Text(), -30, TouchPhase::Started);
    TestDraw(test.win);
    utassert(InputBouncePaint(test.input, test.win) < 0);
    test.Packet({120, 20}, 30, TouchPhase::Started);
    TestDraw(test.win);
    utassert(test.view->page.Origin() > 0);
    test.Packet({120, 20}, 0, TouchPhase::Ended);
    test.Settle();
    utassertnear(test.view->page.Origin(), 0);
    utassertnear(test.view->page.offset, 0);
    utassertnear((float)test.input->scrollY, bottom);
    utassertnear(InputBouncePaint(test.input, test.win), 0);
}

static void ATokenCanStopATerminalDeltaWithoutHoldingTheInputDrag() {
    for (TouchPhase terminal : {TouchPhase::Ended, TouchPhase::Cancelled}) {
        for (float endDelta : {0.f, 5.f}) {
            for (bool stretch : {false, true}) {
                LifecycleInputTest test(true, true, true, 40);
                test.SetOffset(0, 20);
                test.Packet(test.Text(), stretch ? 30.f : 20.f,
                            TouchPhase::Started);
                TestDraw(test.win);
                utassert(test.view->stopped == 0);
                utassertnear((float)test.input->scrollY, 0);
                utassertnear(test.view->page.offset, 40);
                float held = InputBouncePaint(test.input, test.win);
                utassert(stretch ? held > 0 : held == 0);
                test.Packet(test.Token(), endDelta, terminal);
                utassert(test.view->stopped == 1);
                TestDraw(test.win);
                utassertnear((float)test.input->scrollY, 0);
                utassertnear(test.view->page.offset, 40);
                utassertnear(InputBouncePaint(test.input, test.win), held);
                test.Settle();
                utassertnear(InputBouncePaint(test.input, test.win), 0);
                test.Packet(test.Text(), 10, TouchPhase::Moved);
                TestDraw(test.win);
                utassertnear(test.view->page.offset, 30);
                utassertnear((float)test.input->scrollY, 0);
            }
        }
    }
}

#if GPUI_OS_MAC
static void CancelledUnmovedTouchesDoNotTurnMousePacketsIntoDrags() {
    for (TouchPhase terminal :
         {TouchPhase::Moved, TouchPhase::Ended, TouchPhase::Cancelled}) {
        for (float y : {20.f, 150.f}) {
            LifecycleTest test;
            test.Swipe(0, TouchPhase::Started);
            test.Swipe(0, terminal, y);
            test.Wait(300);
            test.Swipe(30, TouchPhase::Moved);
            test.Swipe(30, TouchPhase::Moved);
            test.Wait(16);
            utassertnear(test.view->outer.offset, 0);
            utassertnear(test.view->inner.offset, 0);
            utassertnear(test.view->outer.Origin(), 0);
            utassertnear(test.view->inner.Origin(), 100);
        }
    }
}
#endif

void TestScrollBounceLifecycle() {
    TestSuite("scroll bounce wheel lifecycle");
    FreshEdgeGesturesChooseTheSameOwnerAcrossPaints();
    AnUnmovedTouchOutlivesTheMomentumGap();
    PageWheelUsesTheViewportOfEachNestedScrollOwner();
    TerminalPacketsReleaseTheAcquiredViewport();
    AnAcquiredOuterGestureKeepsItsInwardReversal();
    ANewChildGestureReleasesThePreviousOuterEdge();
    ZeroStartsCatchSelectedHeldAndReturningEdges();
    TerminalDeltasScrollTheirOwnerOnce();
    ANewSiblingOrPageReleasesAnAcquiredInnerEdge();
    AReleaseOutsideTheOwnerSettlesWithoutMoreInput();
    ASiblingTerminalOutweighsAZeroRestPacket();
    HorizontalPacketsMoveTextOnceWhileTheVerticalEdgeIsAcquired();
    AnUnmovedTouchCanEndOnTheInputPadding();
    ATokenStoppingBubbleLeavesNoStaleClaim();
    ANewPageGestureReleasesThePreviousInputEdge();
    ATokenCanStopATerminalDeltaWithoutHoldingTheInputDrag();
#if GPUI_OS_MAC
    CancelledUnmovedTouchesDoNotTurnMousePacketsIntoDrags();
#endif
}
