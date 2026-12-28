/* Ported from crates/ui/src/notification.rs, the system-delivery half.
 *
 * Where a notification goes, the tag the OS notification is posted under, and
 * the registry that turns a response — which arrives as a tag and nothing
 * else — back into a window, a list and an on_click. The platform half is not
 * exercised here: with no icon in the notification area a post goes nowhere
 * and a retraction is a no-op, which is exactly what every platform but
 * Windows does anyway. */

#include "Test.h"

using namespace gpui;
using namespace gpui::component;

static App gNotificationApp;
static Window gNotificationWinA;
static Window gNotificationWinB;
static Window* const kWinA = &gNotificationWinA;
static Window* const kWinB = &gNotificationWinB;

static void ADeliverySaysWhichHalvesRun() {
    utassert(NotificationDeliveryIncludesInApp(NotificationDelivery::InApp));
    utassert(!NotificationDeliveryIncludesSystem(NotificationDelivery::InApp));
    utassert(!NotificationDeliveryIncludesInApp(NotificationDelivery::System));
    utassert(NotificationDeliveryIncludesSystem(NotificationDelivery::System));
    utassert(NotificationDeliveryIncludesInApp(
        NotificationDelivery::InAppAndSystem));
    utassert(NotificationDeliveryIncludesSystem(
        NotificationDelivery::InAppAndSystem));
}

static void ATagIsNamespacedAndCarriesTheId() {
    TempStr tag = NotificationSystemTagTemp(7);
    utassert(len(tag) > 0);
    int id = 0;
    utassert(NotificationTagId(tag, &id) && id == 7);

    // The same id gives the same tag, which is what makes a second push
    // replace the first in the notification center.
    TempStr again = NotificationSystemTagTemp(7);
    utassert(StrEq(again, tag));

    // Two ids never collide.
    TempStr next = NotificationSystemTagTemp(8);
    utassert(!StrEq(next, tag));

    // A tag the application posted itself is not ours to answer.
    utassert(!NotificationTagId(StrL("com.example.app/own-tag"), &id));
    utassert(!NotificationTagId(StrL("gpui-component/notification/"), &id));
    utassert(!NotificationTagId(StrL("gpui-component/notification/abc"), &id));
}

static void TheRegistryKeepsOneEntryPerIdAndWindow() {
    NotificationSystemDismissAll(kWinA);
    NotificationSystemDismissAll(kWinB);
    utassert(NotificationSystemCount() == 0);

    NotificationSystemEntry e;
    e.id = 1;
    e.win = kWinA;
    NotificationSystemInsert(e);
    e.id = 2;
    NotificationSystemInsert(e);
    utassert(NotificationSystemCount() == 2);

    // A repeat push with the same id replaces its entry rather than stacking
    // a second one.
    NotificationSystemInsert(e);
    utassert(NotificationSystemCount() == 2);
    utassert(NotificationSystemFind(2, kWinA) != nullptr);
    // And that entry belongs to the window it was posted from.
    utassert(NotificationSystemFind(2, kWinB) == nullptr);

    NotificationSystemDismissAll(kWinA);
    utassert(NotificationSystemCount() == 0);
}

static void ADismissLeavesAnotherWindowsNotificationAlone() {
    NotificationSystemDismissAll(kWinA);
    NotificationSystemDismissAll(kWinB);
    NotificationSystemEntry a;
    a.id = 5;
    a.win = kWinA;
    NotificationSystemInsert(a);
    NotificationSystemEntry b;
    b.id = 5;
    b.win = kWinB;
    NotificationSystemInsert(b);
    // The same id from a second window took the tag over; the first window's
    // entry went with it, as Rust's insert drops the entry the tag had.
    utassert(NotificationSystemCount() == 1);
    utassert(NotificationSystemFind(5, kWinB) != nullptr);

    // A dismiss from the window that no longer owns the tag does nothing.
    NotificationSystemDismiss(5, kWinA);
    utassert(NotificationSystemFind(5, kWinB) != nullptr);
    NotificationSystemDismiss(5, kWinB);
    utassert(NotificationSystemCount() == 0);
}

static void TheOldestEntriesArePrunedPastTheCap() {
    NotificationSystemDismissAll(kWinA);
    for (int i = 1; i <= kNotificationSystemMax + 5; i++) {
        NotificationSystemEntry e;
        e.id = i;
        e.win = kWinA;
        NotificationSystemInsert(e);
    }
    utassert(NotificationSystemCount() == kNotificationSystemMax);
    // The first five went; the last one is still there.
    utassert(NotificationSystemFind(1, kWinA) == nullptr);
    utassert(NotificationSystemFind(5, kWinA) == nullptr);
    utassert(NotificationSystemFind(6, kWinA) != nullptr);
    utassert(NotificationSystemFind(kNotificationSystemMax + 5, kWinA) !=
             nullptr);
    NotificationSystemDismissAll(kWinA);
    utassert(NotificationSystemCount() == 0);
}

static void AResponseToAForeignTagIsIgnored() {
    NotificationSystemDismissAll(kWinA);
    NotificationSystemEntry e;
    e.id = 3;
    e.win = kWinA;
    NotificationSystemInsert(e);
    // Applications may post their own system notifications; a response for
    // one of those is not ours to dispatch, and takes nothing off the
    // registry.
    NotificationSystemResponse(StrL("com.example.app/own-tag"));
    utassert(NotificationSystemFind(3, kWinA) != nullptr);
    NotificationSystemDismissAll(kWinA);
}

static void RegistriesAreIsolatedByApp() {
    App other = {};
    Window otherWin;
    otherWin.app = &other;
    NotificationSystemEntry e;
    e.id = 71;
    e.win = &otherWin;
    NotificationSystemInsert(e);
    utassert(NotificationSystemCount(&other) == 1);
    utassert(NotificationSystemCount(&gNotificationApp) == 0);
    NotificationSystemDismissAll(&otherWin);
    AppGlobalClear(&other);
}

// The in-app half, which a null Ctx leaves on its own.
static NotificationItem Item(int id, const char* message) {
    NotificationItem it = Notification::New();
    it.id = id;
    it.Message(Str(message));
    return it;
}

static void SettingsAndBuilderMatchThePublicSourceShape() {
    NotificationSettings settings;
    utassert(settings.placement == Anchor::TopRight);
    utassertnear(settings.margins.top, 50.f);
    utassertnear(settings.margins.right, 16.f);
    utassertnear(settings.margins.bottom, 16.f);
    utassertnear(settings.margins.left, 16.f);
    utassert(settings.maxItems == 10);
    utassertnear(settings.width, 382.f);
    utassert(settings.delivery == NotificationDelivery::InApp);

    Style refine = {};
    refine.width = 410.f;
    Notification n = Notification::Success(StrL("saved"));
    n.Title(StrL("Done"))
        .Placement(Anchor::BottomLeft)
        .System()
        .Autohide(false)
        .Closable(false)
        .Icon(IconName::Bell)
        .Refine(refine, StyleFieldWidth);
    utassert(n.hasType && n.type == NotificationType::Success);
    utassert(base::StrEq(n.title, StrL("Done")));
    utassert(base::StrEq(n.message, StrL("saved")));
    utassert(n.hasPlacement && n.placement == Anchor::BottomLeft);
    utassert(n.hasDelivery && n.delivery == NotificationDelivery::System);
    utassert(!n.autohide);
    utassert(!n.closable);
    utassert(n.hasIcon && n.icon == IconName::Bell);
    utassert(n.styleSet == StyleFieldWidth && n.style.width == 410.f);

    Notification plain = Notification::New();
    plain.Message(StrL("plain"));
    utassert(!plain.hasType);
    utassert(!plain.hasPlacement);
    utassert(!plain.hasDelivery);
    utassert(plain.autohide);
    utassert(plain.closable);

    EntityId action = {7, 2};
    plain.Action(action);
    utassert(plain.action == action && !plain.autohide);
}

static void PushOwnsItsTextAndHonorsBuilderAutohide() {
    NotificationListState s;
    char text[] = "borrowed";
    Notification n = Notification::Info(Str(text));
    n.Autohide(false);
    int id = NotificationPush(&s, nullptr, n);
    text[0] = 'X';
    utassert(id > 0 && len(s.items) == 1);
    utassert(base::StrEq(s.items[0].message, StrL("borrowed")));
    utassert(s.items[0].ownsText);
    utassert(!s.stack.entries[0].hasTimeout);
}

// notification.rs
// the_last_timeout_autohide_or_action_call_decides_when_to_close.
static void TheLastTimeoutAutohideOrActionCallDecidesWhenToClose() {
    const int delay = 2000;
    auto timed = [&]() {
        Notification n = Notification::New();
        n.Timeout(delay);
        return n;
    };
    EntityId action = {7, 2};

    Notification notesOn[] = {
        timed(),
        Notification::New().Action(action).Timeout(delay),
        Notification::New().Autohide(false).Timeout(delay),
        timed().Action(action).Autohide(true),
        timed().Autohide(false).Autohide(true),
    };
    for (int i = 0; i < 5; i++) {
        utassert(notesOn[i].autohide);
        utassert(notesOn[i].timeoutMs == delay);
    }

    Notification notesOff[] = {
        Notification::New().Timeout(),
        timed().Action(action),
        timed().Autohide(false),
    };
    for (int i = 0; i < 3; i++) {
        utassert(!notesOff[i].autohide);
    }

    Notification notesDefault[] = {
        Notification::New(),
        Notification::New().Timeout().Autohide(true),
        timed().Timeout().Autohide(true),
    };
    for (int i = 0; i < 3; i++) {
        utassert(notesDefault[i].autohide);
        utassert(notesDefault[i].timeoutMs == kNotificationTimeoutMs);
    }
}

struct BarKind {};
struct FooKind {};

// notification.rs a_short_toast_can_expire_next_to_a_persistent_one.
static void AShortToastCanExpireNextToAPersistentOne() {
    App* app = TestAppNew();
    component::Init(app);
    Window* win = WindowAlloc(app, WinOpts{});
    win->paint.dpi = 96;
    win->paint.viewW = 720;
    win->paint.viewH = 480;
    win->root = gpui::Root::New(app, win, {}).id;
    TestDraw(win);

    Ctx cx = {app, win, win->frameArena, win->root};
    int keep = WindowPushNotification(
        &cx, Notification::Info(StrL("Keep")).Id<BarKind>().Timeout());
    int longer = WindowPushNotification(
        &cx, Notification::Warning(StrL("Sync paused")).Timeout(8000));
    int saved = WindowPushNotification(&cx, Notification::Info(StrL("Saved"))
                                                .Id<FooKind>()
                                                .Autohide(false)
                                                .Timeout(1000));
    TestAdvanceClock(app, kToastTransitionMs);
    TestDraw(win);
    utassert(WindowNotificationCount(&cx) == 3);

    TestAdvanceClock(app, 1000);
    TestDraw(win);
    TestAdvanceClock(app, kToastExitMs + 50);
    TestDraw(win);
    utassert(WindowNotificationCount(&cx) == 2);
    component::NotificationListState* list = WindowNotifications(&cx).Get(app);
    utassert(list && NotificationIndexOf(list, keep) >= 0 &&
             NotificationIndexOf(list, longer) >= 0 &&
             NotificationIndexOf(list, saved) < 0);

    TestAdvanceClock(app, 7000);
    TestDraw(win);
    TestAdvanceClock(app, kToastExitMs + 50);
    TestDraw(win);
    utassert(WindowNotificationCount(&cx) == 1);
    list = WindowNotifications(&cx).Get(app);
    utassert(list && NotificationIndexOf(list, keep) == 0);
    TestAppFree(app);
}

namespace {
struct CloseRecorder {
    int closed = 0;
    int clicked = 0;
    static void OnClose(CloseRecorder* self, Ctx*, const ClickEvent*) {
        self->closed++;
    }
    static void OnClick(CloseRecorder* self, Ctx*, const ClickEvent*) {
        self->clicked++;
    }
};
} // namespace

static ToastStatus StatusOf(const NotificationListState& s, int id);

static void CloseAndBodyClickFollowTheSourceLifecycle() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Entity<CloseRecorder> recorder = EntityNewState<CloseRecorder>(&app);
    Ctx cx = {&app, win, nullptr, recorder.id};
    NotificationListState s;

    Notification passive = Notification::Info(StrL("passive"));
    passive.Autohide(false).OnClose(Listen(&cx, &CloseRecorder::OnClose));
    int passiveId = NotificationPush(&s, &cx, passive);
    ClickEvent left = {};
    NotificationListState::OnItemClick(&s, &cx, &left, passiveId);
    utassert(StatusOf(s, passiveId) != ToastStatus::Ending);

    ClickEvent middle = {};
    middle.button = MouseButton::Middle;
    Notification sticky = Notification::Info(StrL("sticky"));
    sticky.Autohide(false).Closable(false);
    int stickyId = NotificationPush(&s, &cx, sticky);
    NotificationListState::OnItemClick(&s, &cx, &middle, stickyId);
    utassert(StatusOf(s, stickyId) != ToastStatus::Ending);

    NotificationListState::OnItemClick(&s, &cx, &middle, passiveId);
    utassert(StatusOf(s, passiveId) == ToastStatus::Ending);
    NotificationAdvance(&s, &cx, kToastExitMs);
    utassert(recorder.Get(&app)->closed == 1);

    Notification active = Notification::Info(StrL("active"));
    active.Autohide(false)
        .OnClick(Listen(&cx, &CloseRecorder::OnClick))
        .OnClose(Listen(&cx, &CloseRecorder::OnClose));
    int activeId = NotificationPush(&s, &cx, active);
    NotificationListState::OnItemClick(&s, &cx, &left, activeId);
    utassert(recorder.Get(&app)->clicked == 1);
    utassert(StatusOf(s, activeId) == ToastStatus::Ending);
    NotificationAdvance(&s, &cx, kToastExitMs);
    utassert(recorder.Get(&app)->closed == 2);

    delete win;
    EntityDropAll(&app);
}

struct ReenterClose {
    NotificationListState* list = nullptr;
    static void OnClose(ReenterClose* self, Ctx* cx, const ClickEvent*) {
        Notification retry = Notification::Info(StrL("retry"));
        retry.Autohide(false);
        NotificationPush(self->list, cx, retry, 0);
    }
};

// notification.rs on_close_may_reenter_the_notification_api.
static void OnCloseMayReenterTheNotificationApi() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Entity<ReenterClose> rec = EntityNewState<ReenterClose>(&app);
    Ctx cx = {&app, win, nullptr, rec.id};
    NotificationListState s;
    rec.Get(&app)->list = &s;
    Notification first = Notification::Info(StrL("failed"));
    first.Autohide(false).OnClose(Listen(&cx, &ReenterClose::OnClose));
    int id = NotificationPush(&s, &cx, first, 0);
    NotificationDismiss(&s, &cx, id);
    NotificationAdvance(&s, &cx, kToastExitMs);
    utassert(len(s.items) == 1);
    utassert(StrEq(s.items[0].message, StrL("retry")));
    delete win;
    EntityDropAll(&app);
}

static bool ButtonNamedClose(El* e) {
    if (!e) {
        return false;
    }
    if (e->accessibility.role == AccessibilityRole::Button &&
        StrEq(e->accessibility.label, StrL("Close"))) {
        return true;
    }
    for (El* c = e->first; c; c = c->next) {
        if (ButtonNamedClose(c)) {
            return true;
        }
    }
    return false;
}

static void PerNotificationPlacementsBuildIndependentStableStacks() {
    App app;
    Window* win = new Window();
    win->app = &app;
    win->paint.viewW = 800;
    win->paint.viewH = 600;
    Arena* a = ArenaNew();
    Theme themed = ThemeLight();
    themed.notification.width = 411.f;
    themed.notification.margins.top = 73.f;
    ThemeInstall(&app, ThemeMode::Light, themed);
    Entity<NotificationListState> state =
        EntityNewState<NotificationListState>(&app);
    Ctx cx = {&app, win, a, state.id};
    NotificationListState* s = state.Get(&app);
    s->useThemeSettings = true;
    Notification top = Notification::Info(StrL("default"));
    top.Autohide(false);
    Notification bottom = Notification::Info(StrL("bottom"));
    bottom.Placement(Anchor::BottomLeft).Autohide(false);
    NotificationPush(s, &cx, top);
    NotificationPush(s, &cx, bottom);

    El* root = NotificationList::New(&cx, state)->IntoEl();
    // icon_only_close_buttons_are_named: the card's close control is an icon.
    utassert(ButtonNamedClose(root));
    utassert(root->first && root->first->next && !root->first->next->next);
    utassertnear(root->first->style.width, 411.f);
    utassertnear(root->first->style.absTop, 73.f);
    utassert(root->first->next->style.absTop != root->first->style.absTop);
    utassert(s->stackFocus[(int)Anchor::TopRight].IsValid());
    utassert(s->stackFocus[(int)Anchor::BottomLeft].IsValid());

    HoverEvent hover = {};
    hover.hovered = true;
    NotificationListState::OnHover(s, &cx, &hover, (int64_t)Anchor::BottomLeft);
    utassert(s->stackHovered[(int)Anchor::BottomLeft]);
    utassert(!s->stackHovered[(int)Anchor::TopRight]);
    utassert(s->IsExpanded());

    WindowMotionFree(win);
    delete win;
    ArenaDelete(a);
    EntityDropAll(&app);
}

// notification.rs after f001d800: an inactive window no longer pauses the
// countdown. Activation says nothing about visibility — a toast raised on a
// side-by-side or second-monitor window would otherwise stay up until the
// window was clicked — and there is no occlusion state to ask instead. Only
// hover or focus, which hold the stack expanded, pause it.
static void AnInactiveWindowDoesNotPauseAutohide() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {&app, win, nullptr, {}};
    NotificationListState s;
    win->active = false;
    int id =
        NotificationPush(&s, &cx, Notification::Info(StrL("background")), 100);
    NotificationAdvance(&s, &cx, kToastTransitionMs);
    utassert(StatusOf(s, id) == ToastStatus::Present);

    // The window is still inactive, and the toast retires anyway.
    NotificationAdvance(&s, &cx, 100);
    utassert(StatusOf(s, id) == ToastStatus::Ending);

    delete win;
}

static void AnExpandedStackPausesOnlyTheTimeout() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Ctx cx = {&app, win, nullptr, {}};
    NotificationListState s;
    int id = NotificationPush(&s, &cx, Notification::Info(StrL("pause")), 100);
    NotificationAdvance(&s, &cx, kToastTransitionMs);
    utassert(StatusOf(s, id) == ToastStatus::Present);

    // Hover holds the stack open, and the countdown with it.
    s.stackHovered[(int)Anchor::TopRight] = true;
    NotificationAdvance(&s, &cx, 1000);
    utassert(StatusOf(s, id) == ToastStatus::Present);
    // Focus does the same.
    s.stackHovered[(int)Anchor::TopRight] = false;
    s.stackFocused[(int)Anchor::TopRight] = true;
    NotificationAdvance(&s, &cx, 1000);
    utassert(StatusOf(s, id) == ToastStatus::Present);
    s.stackFocused[(int)Anchor::TopRight] = false;
    NotificationAdvance(&s, &cx, 100);
    utassert(StatusOf(s, id) == ToastStatus::Ending);

    delete win;
}

// 52693f2e: the lifecycle clock runs only while something is mounted. A list
// that has never shown anything arms no timer, `push` starts it, and the
// tick that empties the manager stops it.
static void TheLifecycleClockRunsOnlyWhileANotificationIsMounted() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Entity<NotificationListState> entity =
        EntityNewState<NotificationListState>(&app);
    NotificationListState* s = entity.Get(&app);
    utassert(s != nullptr);
    if (!s) {
        delete win;
        return;
    }
    s->self = entity.id;
    Ctx cx = {&app, win, nullptr, entity.id};

    // A list that has never shown anything arms no timer.
    utassert(!s->isAdvancing);

    int id = NotificationPush(s, &cx, Notification::Info(StrL("tick")), 100);
    utassert(s->isAdvancing);
    utassert(s->advanceTimer != 0);

    // Autohide expiry plus the exit transition stops the clock with it. The
    // tick is what ends the loop, so it runs through OnTick rather than
    // NotificationAdvance directly.
    for (int i = 0; i < 100 && s->isAdvancing; i++) {
        NotificationListState::OnTick(s, &cx, nullptr);
    }
    utassert(NotificationIndexOf(s, id) < 0);
    utassert(!s->isAdvancing);
    utassert(s->advanceTimer == 0);

    // A later notification restarts it.
    NotificationPush(s, &cx, Notification::Info(StrL("again")), 100);
    utassert(s->isAdvancing);

    EntityDropAll(&app);
    delete win;
}

// notification.rs
// lifecycle_clock_rests_while_only_persistent_notifications_are_shown.
static void TheLifecycleClockRestsOverPersistentNotifications() {
    App app;
    Window* win = new Window();
    win->app = &app;
    Entity<NotificationListState> entity =
        EntityNewState<NotificationListState>(&app);
    NotificationListState* s = entity.Get(&app);
    utassert(s != nullptr);
    if (!s) {
        delete win;
        return;
    }
    s->self = entity.id;
    Ctx cx = {&app, win, nullptr, entity.id};
    auto tickUntilRest = [&]() {
        for (int i = 0; i < 100 && s->isAdvancing; i++) {
            NotificationListState::OnTick(s, &cx, nullptr);
        }
    };

    int first = NotificationPush(
        s, &cx, Notification::Info(StrL("first")).Autohide(false));
    int second = NotificationPush(
        s, &cx, Notification::Info(StrL("second")).Autohide(false));
    utassert(s->isAdvancing);

    // Once both have entered, nothing is left to time.
    tickUntilRest();
    utassert(!s->isAdvancing);
    utassert(len(s->items) == 2);

    // A programmatic close restarts the clock to finish the exit.
    NotificationDismiss(s, &cx, first);
    utassert(s->isAdvancing);
    tickUntilRest();
    utassert(len(s->items) == 1 && NotificationIndexOf(s, second) == 0);
    utassert(!s->isAdvancing);

    // So does a dismiss requested by the notification itself.
    NotificationListState::OnCloseClick(s, &cx, nullptr, second);
    utassert(s->isAdvancing);
    tickUntilRest();
    utassert(len(s->items) == 0);
    utassert(!s->isAdvancing);

    EntityDropAll(&app);
    delete win;
}

static void SystemOnlyDeliveryShowsNoCard() {
    NotificationListState s;
    NotificationItem it = Item(0, "in-app");
    utassert(NotificationPush(&s, nullptr, it, 1000) > 0);
    utassert(len(s.items) == 1);

    // The delivery that has no in-app half pushes nothing onto the stack —
    // and still answers with the id, which is what a later dismiss names.
    it = Item(0, "system only");
    it.hasDelivery = true;
    it.delivery = NotificationDelivery::System;
    int id = NotificationPush(&s, nullptr, it, 1000);
    utassert(id > 0);
    utassert(len(s.items) == 1);

    // The list's own delivery is what an item with none of its own takes.
    s.delivery = NotificationDelivery::System;
    utassert(NotificationPush(&s, nullptr, Item(0, "by default"), 1000) > 0);
    utassert(len(s.items) == 1);

    // And an item that overrides it the other way is still shown.
    it = Item(0, "override");
    it.hasDelivery = true;
    it.delivery = NotificationDelivery::InAppAndSystem;
    utassert(NotificationPush(&s, nullptr, it, 1000) > 0);
    utassert(len(s.items) == 2);
}

static void AutohideExpiryDoesNotRetractTheSystemHalf() {
    NotificationSystemDismissAll(kWinA);
    NotificationSystemEntry e;
    e.id = 11;
    e.win = kWinA;
    NotificationSystemInsert(e);

    NotificationListState s;
    NotificationItem it = Item(11, "both");
    NotificationPush(&s, nullptr, it, 100);
    // Long enough to animate in, count down and animate out.
    for (int i = 0; i < 20; i++) {
        NotificationAdvance(&s, 100);
    }
    utassert(len(s.items) == 0);
    // Gone from the screen, kept in the notification center: only an explicit
    // dismissal retracts one.
    utassert(NotificationSystemFind(11, kWinA) != nullptr);
    NotificationSystemDismissAll(kWinA);
}

static void MaxItemsLimitsVisibilityWithoutEvictingMountedToasts() {
    NotificationListState s;
    s.maxItems = 1;
    NotificationPush(&s, nullptr, Item(1, "one"), 0);
    NotificationPush(&s, nullptr, Item(2, "two"), 0);
    NotificationPush(&s, nullptr, Item(3, "three"), 0);
    // ToastManager::visible(1) chooses what renders. All three remain mounted
    // and addressable, which is how an ending older toast can finish exiting.
    utassert(len(s.items) == 3);
    utassert(len(s.stack.entries) == 3);
    NotificationDismiss(&s, nullptr, 1);
    utassert(s.stack.entries[0].status == ToastStatus::Ending);
    utassert(len(s.items) == 3);
}

namespace {
struct BuildNotice {};
struct DeployNotice {};
} // namespace

static ToastStatus StatusOf(const NotificationListState& s, int id) {
    for (int i = 0; i < len(s.stack.entries); i++) {
        if (s.stack.entries[i].id == id) {
            return s.stack.entries[i].status;
        }
    }
    return ToastStatus::Ending;
}

static void TypedIdentityReplacesAndRemovesLikeRust() {
    NotificationListState s;
    NotificationItem first = Item(0, "build one");
    first.Id1<BuildNotice>(1);
    int firstId = NotificationPush(&s, nullptr, first, 0);

    NotificationItem replacement = Item(0, "build one again");
    replacement.Id1<BuildNotice>(1);
    int replacementId = NotificationPush(&s, nullptr, replacement, 0);
    utassert(replacementId == firstId);
    utassert(len(s.items) == 1);

    NotificationItem second = Item(0, "build two");
    second.Id1<BuildNotice>(2);
    int secondId = NotificationPush(&s, nullptr, second, 0);
    NotificationItem broad = Item(0, "all builds");
    broad.Id<BuildNotice>();
    int broadId = NotificationPush(&s, nullptr, broad, 0);
    NotificationItem other = Item(0, "deploy");
    other.Id<DeployNotice>();
    int otherId = NotificationPush(&s, nullptr, other, 0);
    utassert(len(s.items) == 4);
    utassert(NotificationTypeOf<BuildNotice>() !=
             NotificationTypeOf<DeployNotice>());

    NotificationDismissByTypeKey(&s, nullptr, NotificationTypeOf<BuildNotice>(),
                                 2);
    utassert(StatusOf(s, secondId) == ToastStatus::Ending);
    utassert(StatusOf(s, firstId) != ToastStatus::Ending);
    utassert(StatusOf(s, broadId) != ToastStatus::Ending);

    NotificationDismissByType(&s, nullptr, NotificationTypeOf<BuildNotice>());
    utassert(StatusOf(s, firstId) == ToastStatus::Ending);
    utassert(StatusOf(s, broadId) == ToastStatus::Ending);
    utassert(StatusOf(s, otherId) != ToastStatus::Ending);
}

static void SystemRegistryBroadRemovalIncludesEveryKey() {
    NotificationSystemDismissAll(kWinA);
    NotificationSystemEntry one;
    one.id = 81;
    one.win = kWinA;
    one.identityType = NotificationTypeOf<BuildNotice>();
    one.identityHasKey = true;
    one.identityKey = 1;
    NotificationSystemInsert(one);
    NotificationSystemEntry two = one;
    two.id = 82;
    two.identityKey = 2;
    NotificationSystemInsert(two);
    NotificationSystemEntry other = one;
    other.id = 83;
    other.identityType = NotificationTypeOf<DeployNotice>();
    NotificationSystemInsert(other);

    NotificationSystemDismissByTypeKey(NotificationTypeOf<BuildNotice>(), 1,
                                       kWinA);
    utassert(NotificationSystemFind(81, kWinA) == nullptr);
    utassert(NotificationSystemFind(82, kWinA) != nullptr);
    NotificationSystemDismissByType(NotificationTypeOf<BuildNotice>(), kWinA);
    utassert(NotificationSystemFind(82, kWinA) == nullptr);
    utassert(NotificationSystemFind(83, kWinA) != nullptr);
    NotificationSystemDismissAll(kWinA);
}

struct NotificationOverModal {
    Bounds body = {};
    int clicks = 0;

    static void Click(NotificationOverModal* self, Ctx*, const ClickEvent*) {
        self->clicks++;
    }
    static El* Render(NotificationOverModal* self, Ctx* cx) {
        return Div(cx->a)->W(80)->H(32)->BoundsOut(&self->body);
    }
};

struct NotificationTestModal {
    static El* Render(NotificationTestModal*, Ctx* cx) {
        return gpui::Dialog::New(cx)
            ->Backdrop(Div(cx->a)->Absolute()->Inset0()->StopMouseDown())
            ->Popup(Div(cx->a)->W(180)->H(120))
            ->IntoEl();
    }
};

static void ANotificationStaysAboveTheModalBackdrop() {
    App* app = TestAppNew();
    component::Init(app);
    Window* win = WindowAlloc(app, WinOpts{});
    win->paint.dpi = 96;
    win->paint.viewW = 720;
    win->paint.viewH = 480;
    win->root = gpui::Root::New(app, win, {}).id;
    TestDraw(win);

    auto body = EntityNew<NotificationOverModal>(app);
    Ctx cx = {app, win, win->frameArena, body.id};
    WindowOpenDialog(&cx, EntityNew<NotificationTestModal>(app));
    Notification item = Notification::Info(StrL("Ready"));
    item.Content(body.id)
        .Autohide(false)
        .OnClick(Listen(&cx, &NotificationOverModal::Click));
    WindowPushNotification(&cx, item);
    TestAdvanceClock(app, 400);
    TestDraw(win);
    auto* probe = body.Get(app);
    utassert(probe->body.w > 0 && probe->body.h > 0);
    TestSimulateClick(win, {probe->body.CenterX(), probe->body.CenterY()});
    utassert(probe->clicks == 1);
    TestAppFree(app);
}

// crates/kit/tests/integration/overlays.rs:
// notification_close_button_reports_focus.
static void NotificationCloseButtonReportsFocus() {
    App* app = TestAppNew();
    component::Init(app);
    SetReduceMotionPreference(ReduceMotionPreference::Reduce, app);
    Window* win = WindowAlloc(app, WinOpts{});
    win->paint.dpi = 96;
    win->paint.viewW = 800;
    win->paint.viewH = 700;
    win->root = gpui::Root::New(app, win, {}).id;
    TestDraw(win);

    Ctx cx = {app, win, win->frameArena, win->root};
    WindowPushNotification(&cx, Notification::Info(StrL("Example"))
                                    .Autohide(false));
    TestDraw(win);

    // The headless accessibility projection reads the laid-out tree, so the
    // hover-only wrapper can skip paint without hiding the focus binding.
    const AccessibilityNode* close = nullptr;
    for (const auto& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::Button &&
            StrEq(node.info.label, StrL("Close"))) {
            close = &node;
            break;
        }
    }
    utassert(close && close->focusId != 0);
    if (close) {
        utassert(close->actions & AccessibilityActionFocus);
        utassert(!WindowFocusWithin(win, close->focusId));
    }
    TestAppFree(app);
}

// notification.rs an_icon_replaces_the_one_of_the_type.
static void AnIconReplacesTheOneOfTheType() {
    const Theme& th = ThemeNow(&gNotificationApp);
    Rgba color = {};
    Notification custom = Notification::Success(StrL("Saved"));
    custom.Icon(IconName::Star);
    utassert(custom.ShownIcon(th, &color) == IconName::Star);
    utassert(RgbaEq(color, th.foreground));
    Notification typed = Notification::New();
    typed.Icon(IconName::Star).WithType(NotificationType::Error);
    utassert(typed.ShownIcon(th, &color) == IconName::Star);

    utassert(Notification::Success(StrL("Saved"))
                 .ShownIcon(th, &color) == IconName::CircleCheck);
    utassert(RgbaEq(color, th.success));
    utassert(Notification::New().ShownIcon(th, &color) == IconName::None);
}

static El* FindNoteEl(El* e, const char* id) {
    if (!e) {
        return nullptr;
    }
    if (e->id.s && StrEq(e->id, Str(id))) {
        return e;
    }
    for (El* c = e->first; c; c = c->next) {
        if (El* hit = FindNoteEl(c, id)) {
            return hit;
        }
    }
    return nullptr;
}

// notification.rs a_toast_shadow_respects_the_callers_style.
static void AToastShadowRespectsTheCallersStyle() {
    App* app = TestAppNew();
    component::Init(app);
    Window* win = WindowAlloc(app, WinOpts{});
    win->paint.dpi = 96;
    win->paint.viewW = 720;
    win->paint.viewH = 480;
    win->root = gpui::Root::New(app, win, {}).id;
    TestDraw(win);

    BoxShadow custom[1] = {{0, 4, 7.f, -4, RgbaHsla(0, 0, 0, 0.1f), false}};
    for (int kind = 0; kind < 3; kind++) {
        Ctx cx = {app, win, win->frameArena, win->root};
        NotificationClear(WindowNotifications(&cx).Get(app), &cx);
        Notification note = Notification::New().Message(StrL("Saved"));
        note.Autohide(false);
        if (kind == 1) {
            note.Shadow(nullptr, 0);
        } else if (kind == 2) {
            note.Shadow(custom, 1);
        }
        WindowPushNotification(&cx, note);
        TestAdvanceClock(app, kToastTransitionMs);
        TestDraw(win);
        El* root = EntityRender(app, win, win->frameArena, win->root);
        const RuntimeStyle& th = RuntimeStyleNow(app);
        LayoutEl(&win->paint, root, 0, 0, win->paint.viewW, win->paint.viewH,
                 th.fontSize, th.foreground);
        El* card = FindNoteEl(root, "notification");
        utassert(card);
        if (!card) {
            continue;
        }
        if (kind == 0) {
            utassert(card->style.shadowCount == 2);
            if (card->style.shadowCount == 2) {
                utassertnear(card->style.shadows[0].blur, 7.5f);
                utassertnear(card->style.shadows[1].blur, 3.f);
            }
        } else if (kind == 1) {
            utassert(card->style.shadowCount == 0);
        } else {
            utassert(card->style.shadowCount == 1);
            if (card->style.shadowCount == 1) {
                utassertnear(card->style.shadows[0].blur, 7.f);
            }
        }
    }
    TestAppFree(app);
}

void TestNotification() {
    ANotificationStaysAboveTheModalBackdrop();
    NotificationCloseButtonReportsFocus();
    TestSuite("notification");
    gNotificationWinA.app = &gNotificationApp;
    gNotificationWinB.app = &gNotificationApp;
    NotificationInitSystem(&gNotificationApp);
    ADeliverySaysWhichHalvesRun();
    AnIconReplacesTheOneOfTheType();
    ATagIsNamespacedAndCarriesTheId();
    TheRegistryKeepsOneEntryPerIdAndWindow();
    ADismissLeavesAnotherWindowsNotificationAlone();
    TheOldestEntriesArePrunedPastTheCap();
    AResponseToAForeignTagIsIgnored();
    RegistriesAreIsolatedByApp();
    SettingsAndBuilderMatchThePublicSourceShape();
    PushOwnsItsTextAndHonorsBuilderAutohide();
    TheLastTimeoutAutohideOrActionCallDecidesWhenToClose();
    AShortToastCanExpireNextToAPersistentOne();
    CloseAndBodyClickFollowTheSourceLifecycle();
    OnCloseMayReenterTheNotificationApi();
    PerNotificationPlacementsBuildIndependentStableStacks();
    AnInactiveWindowDoesNotPauseAutohide();
    AnExpandedStackPausesOnlyTheTimeout();
    TheLifecycleClockRunsOnlyWhileANotificationIsMounted();
    TheLifecycleClockRestsOverPersistentNotifications();
    SystemOnlyDeliveryShowsNoCard();
    AutohideExpiryDoesNotRetractTheSystemHalf();
    MaxItemsLimitsVisibilityWithoutEvictingMountedToasts();
    TypedIdentityReplacesAndRemovesLikeRust();
    SystemRegistryBroadRemovalIncludesEveryKey();
    AToastShadowRespectsTheCallersStyle();
    AppGlobalClear(&gNotificationApp);
}
