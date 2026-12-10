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

void TestDriver() {
    TestSuite("driver");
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
