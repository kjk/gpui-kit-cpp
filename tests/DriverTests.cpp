/* Port of gpui-kit/src/driver and crates/kit/tests/integration/driver.rs. */
#include "Test.h"

struct DriverTestView {
    int clicks = 0;
    InputState input;

    static void Press(DriverTestView* self, Ctx* cx, const ClickEvent*) {
        self->clicks++;
        Notify(cx);
    }

    static El* Render(DriverTestView* self, Ctx* cx) {
        return Div(cx->a)
            ->FlexCol()
            ->Child(Div(cx->a)
                        ->W(120)
                        ->H(28)
                        ->PathClick(StrL("panel"))
                        ->Child(component::Button::New(cx, StrL("save"))
                                    ->Label(StrL("Save as"))
                                    ->OnClick(Listen(cx, &Press))
                                    ->IntoEl()))
            ->Child(component::Input::New(cx, StrL("name"), &self->input)
                        ->AriaLabel(StrL("Name"))
                        ->IntoEl());
    }
};

static const JsonValue* DriverRunTestLine(DriverSession* session, Arena* arena,
                                          Str command) {
    StrBuilder reply;
    session->Execute(command, &reply);
    return JsonParse(arena, Str(reply.els, len(reply)), true);
}

static void ReleaseBuildsStartOnlyWithTheOptIn() {
    DriverBuildFacts off = {false, false, false};
    DriverBuildFacts release = {true, false, false};
    DriverBuildFacts opted = {true, false, true};
    utassert(DriverLaunchDecide(off, StrL("stdin"))
                 .kind == DriverLaunchKind::Disabled);
    utassert(DriverLaunchDecide(release, StrL("stdin"))
                 .kind == DriverLaunchKind::Refused);
    utassert(DriverLaunchDecide(opted, StrL("stdin"))
                 .kind == DriverLaunchKind::Stdin);
    utassert(DriverLaunchDecide(opted, Str{})
                 .kind == DriverLaunchKind::Disabled);

    const char* bad[] = {"socket:", "socket", "pipe", "stdin:x"};
    DriverBuildFacts debug = {true, true, false};
    DriverBuildFacts noDriver = {false, true, false};
    for (const char* mode : bad) {
        utassert(DriverLaunchDecide(debug, Str(mode))
                     .kind == DriverLaunchKind::Invalid);
        utassert(DriverLaunchDecide(opted, Str(mode))
                     .kind == DriverLaunchKind::Invalid);
        utassert(DriverLaunchDecide(release, Str(mode))
                     .kind == DriverLaunchKind::Refused);
        utassert(DriverLaunchDecide(noDriver, Str(mode))
                     .kind == DriverLaunchKind::Disabled);
    }

    DriverLaunchResult socket =
        DriverLaunchDecide(debug, StrL(" socket:/tmp/app.sock "));
    utassert(socket.kind == DriverLaunchKind::Socket &&
             StrEq(socket.socketPath, StrL("/tmp/app.sock")));
    utassert(DriverLaunchDecide(debug, StrL(" stdin "))
                 .kind == DriverLaunchKind::Stdin);
    utassert(DriverLaunchDecide(release, StrL("stdin"))
                 .kind == DriverLaunchKind::Refused);
}

void TestDriver() {
    TestSuite("driver");
    ReleaseBuildsStartOnlyWithTheOptIn();
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<DriverTestView>(app);
    Window* win = TestWindowOpen(app, entity, 300, 180);
    DriverSession session;
    session.app = app;
    Arena* arena = ArenaNew();
    auto run = [&](Str command) {
        return DriverRunTestLine(&session, arena, command);
    };

    const auto* windows = JsonGet(run(StrL("windows")), "windows");
    utassert(JsonLen(windows) == 1);
    utassert(JsonBool(JsonGet(JsonAt(windows, 0), "target")));
    const auto* elements =
        JsonGet(run(StrL("find role:button label:\"Save as\" within=panel")),
                "elements");
    utassert(JsonLen(elements) == 1);
    const auto* button = JsonAt(elements, 0);
    utassert(StrEq(JsonString(JsonGet(button, "label")), StrL("Save as")));
    utassert(JsonBool(JsonGet(run(StrL("click id:save")), "ok")));
    utassert(entity.Get(app)->clicks == 1);

    utassert(JsonBool(JsonGet(run(StrL("click label:Name")), "ok")));
    const auto* typed = run(StrL("type Ada Lovelace"));
    utassert(JsonNumber(JsonGet(typed, "characters")) == 12);
    utassert(StrEq(InputValue(&entity.Get(app)->input), StrL("Ada Lovelace")));

    DriverDenyInput(win);
    utassert(!JsonBool(JsonGet(run(StrL("click id:save")), "ok")));
    utassert(entity.Get(app)->clicks == 1);
    utassert(JsonBool(JsonGet(run(StrL("find id:save")), "ok")));
    utassert(!JsonBool(JsonGet(run(StrL("find label:\"unclosed")), "ok")));
    utassert(JsonBool(JsonGet(run(StrL("quit")), "ok")));
    utassert(session.quit && session.failed);
    ArenaDelete(arena);
    TestAppFree(app);
}
