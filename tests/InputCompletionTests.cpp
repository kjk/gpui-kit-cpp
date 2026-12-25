/* Ported from crates/story/src/stories/input_completion.rs.
   The story binary compiles that file on its own; this one includes it
   so the same menu can be driven here. */

#include "Test.h"

#include "../examples/story/input_completion.cpp"

static void trigger_opens_at_line_start_and_after_whitespace() {
    Str a = StrL("$HO");
    VariableQuery q = ActiveVariableQuery(a, 3);
    utassert(q.ok && q.tokenStart == 0 &&
             StrEq(VariableQueryText(a, q), StrL("HO")));

    Str b = StrL("echo $HO");
    q = ActiveVariableQuery(b, 8);
    utassert(q.ok && q.tokenStart == 5 &&
             StrEq(VariableQueryText(b, q), StrL("HO")));

    Str c = StrL("echo $");
    q = ActiveVariableQuery(c, 6);
    utassert(q.ok && q.tokenStart == 5 && q.queryBegin == q.queryEnd);

    utassert(!ActiveVariableQuery(StrL("a$b"), 3).ok);
    utassert(!ActiveVariableQuery(StrL("mail$x"), 6).ok);
    utassert(!ActiveVariableQuery(StrL("echo $HO "), 9).ok);
}

static void ranking_puts_prefix_matches_first() {
    int ix[8];
    int n = RankVariables(StrL("P"), ix, 8);
    utassert(n == 2);
    utassert(StrEq(Str(VariableName(ix[0])), StrL("PATH")));
    utassert(StrEq(Str(VariableName(ix[1])), StrL("PWD")));

    n = RankVariables(StrL("e"), ix, 8);
    utassert(n == 5);
    utassert(StrEq(Str(VariableName(ix[0])), StrL("EDITOR")));
    utassert(StrEq(Str(VariableName(ix[1])), StrL("HOME")));
    utassert(StrEq(Str(VariableName(ix[2])), StrL("SHELL")));
    utassert(StrEq(Str(VariableName(ix[3])), StrL("TERM")));
    utassert(StrEq(Str(VariableName(ix[4])), StrL("USER")));

    utassert(RankVariables(StrL("ZZZ"), ix, 8) == 0);
}

static CompletionExample* Mount(App* app, Window** winOut) {
    component::Init(app);
    ThemeSet(app, ThemeMode::Light);
    Entity<CompletionExample> page = EntityNew<CompletionExample>(app);
    Window* win = TestWindowOpen(app, page, 800, 400);
    CompletionExample* self = page.Get(app);
    InputFocus(&self->field, app, win);
    TestDraw(win);
    *winOut = win;
    return self;
}

static void keyboard_selects_and_accepts_a_candidate() {
    App* app = TestAppNew();
    Window* win = nullptr;
    CompletionExample* self = Mount(app, &win);
    TestSimulateInput(win, StrL("echo $P"));
    utassert(self->open && self->n == 2);
    utassert(StrEq(Str(VariableName(self->items[0])), StrL("PATH")));
    utassert(StrEq(Str(VariableName(self->items[1])), StrL("PWD")));

    TestSimulateKeystrokes(win, "down tab");
    utassert(StrEq(Str(InputCStr(&self->field)), StrL("echo $PWD ")));
    utassert(!self->open);

    TestSimulateInput(win, StrL("$HO"));
    TestSimulateKeystrokes(win, "enter");
    utassert(StrEq(Str(InputCStr(&self->field)), StrL("echo $PWD $HOME ")));
    TestAppFree(app);
}

static void leaving_the_token_without_editing_releases_the_keyboard() {
    App* app = TestAppNew();
    Window* win = nullptr;
    CompletionExample* self = Mount(app, &win);
    TestSimulateInput(win, StrL("echo $HO"));
    utassert(self->open && self->n == 1);
    utassert(StrEq(Str(VariableName(self->items[0])), StrL("HOME")));

    // No draw between the keys: Enter has to notice the caret left the
    // token. A flush would rescan in render and hide that check.
    WindowKeyDown(win, KeyHome, false, false, false, false, false);
    WindowKeyDown(win, KeyReturn, false, false, false, false, false);
    utassert(StrEq(Str(InputCStr(&self->field)), StrL("echo $HO")));
    utassert(!self->open);
    utassert(StrEq(Str(self->status), StrL("Submitted \"echo $HO\"")));
    TestAppFree(app);
}

struct EditorMenuActions {
    InputState editor;
    int parentDowns = 0;

    static void OnDown(EditorMenuActions* self, Ctx*, const ActionEvent*) {
        self->parentDowns++;
    }

    static El* Render(EditorMenuActions* self, Ctx* cx) {
        return Div(cx->a)
            ->SizeFull()
            ->OnAction(input::MoveDown(),
                       Listen(cx, &EditorMenuActions::OnDown))
            ->Child(component::Editor::New(cx, StrL("editor"), &self->editor)
                        ->IntoEl());
    }
};

static void OneDownIsConsumedByTheEditorMenu(bool completion) {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<EditorMenuActions>(app);
    EditorMenuActions* view = entity.Get(app);
    view->editor.kind = InputKind::Editor;
    view->editor.mode.kind = LayoutModeKind::CodeEditor;
    Window* win = TestWindowOpen(app, entity, 800, 400);
    InputFocus(&view->editor, app, win);
    if (completion) {
        CompletionItem items[3];
        items[0].label = StrL("alpha");
        items[1].label = StrL("beta");
        items[2].label = StrL("gamma");
        InputPresentCompletionItems(&view->editor, 0, StrL(""), items,
                                    dimofi(items));
    } else {
        CodeActionItem item;
        item.title = StrL("Fix");
        InputPresentCodeActions(&view->editor, &item, 1);
    }
    TestDraw(win);

    TestSimulateKeystrokes(win, "down");
    utassert(view->parentDowns == 0);
    if (completion) {
        TestSimulateKeystrokes(win, "enter");
        utassert(StrEq(Str(InputCStr(&view->editor)), StrL("beta")));
    }
    TestAppFree(app);
}

// completion_menu.rs: one_down_selects_the_next_completion.
static void OneDownSelectsTheNextCompletion() {
    OneDownIsConsumedByTheEditorMenu(true);
}

// completion_menu.rs: one_down_does_not_propagate_from_the_code_action_menu.
static void OneDownDoesNotPropagateFromTheCodeActionMenu() {
    OneDownIsConsumedByTheEditorMenu(false);
}

static App* EditorMenuFixture(Window** win, InputState** editor) {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<EditorMenuActions>(app);
    InputState* s = &entity.Get(app)->editor;
    s->kind = InputKind::Editor;
    s->mode.kind = LayoutModeKind::CodeEditor;
    *win = TestWindowOpen(app, entity, 800, 400);
    InputFocus(s, app, *win);
    *editor = s;
    return app;
}

static bool OnlyWhitespace(Str text) {
    return len(text) > 0 && len(StrTrim(text)) == 0;
}

// completion_menu.rs: tab_accepts_the_selected_completion.
static void TabAcceptsTheSelectedCompletion() {
    Window* win = nullptr;
    InputState* editor = nullptr;
    App* app = EditorMenuFixture(&win, &editor);
    CompletionItem items[2];
    items[0].label = StrL("alpha");
    items[1].label = StrL("beta");
    InputPresentCompletionItems(editor, 0, StrL(""), items, dimofi(items));
    TestDraw(win);
    TestSimulateKeystrokes(win, "down tab");
    utassert(StrEq(InputValue(editor), StrL("beta")));
    utassert(!editor->completion.open);

    // With no menu open, Tab indents as before.
    InputSetValue(editor, StrL(""));
    TestSimulateKeystrokes(win, "tab");
    utassert(OnlyWhitespace(InputValue(editor)));
    TestAppFree(app);
}

// completion_menu.rs: tab_indents_with_the_code_action_menu_open. Tab only
// confirms the completion menu.
static void TabIndentsWithTheCodeActionMenuOpen() {
    Window* win = nullptr;
    InputState* editor = nullptr;
    App* app = EditorMenuFixture(&win, &editor);
    CodeActionItem item;
    item.title = StrL("Fix");
    InputPresentCodeActions(editor, &item, 1);
    TestDraw(win);
    TestSimulateKeystrokes(win, "tab");
    utassert(OnlyWhitespace(InputValue(editor)));
    TestAppFree(app);
}

// kit input/completions.rs: tab_accepts_the_visible_completion.
static void TabAcceptsTheVisibleCompletion() {
    Window* win = nullptr;
    InputState* editor = nullptr;
    App* app = EditorMenuFixture(&win, &editor);
    InputSetValue(editor, StrL("p"));
    InputSetSelectedRange(editor, app, win, 1, 1);
    CompletionItem item;
    item.label = StrL("print");
    InputPresentCompletionItems(editor, 0, StrL("p"), &item, 1);
    TestDraw(win);
    TestSimulateKeystrokes(win, "tab");
    utassert(StrEq(InputValue(editor), StrL("print")));
    // The menu is closed, so Enter goes to the text.
    TestSimulateKeystrokes(win, "enter");
    utassert(StrEq(InputValue(editor), StrL("print\n")));
    TestAppFree(app);
}

// kit input/completions.rs DisabledActions: offers the titled actions; a
// title with a reason is disabled, as a server marks an action that cannot be
// applied now.
struct DisabledActions {
    CodeActionItem items[4];
    int n = 0;
    Str performed[4];
    int nPerformed = 0;

    void Add(Str title, Str reason) {
        items[n].title = title;
        items[n].disabled = reason.s != nullptr;
        items[n].disabledReason = reason;
        n++;
    }

    static int Provide(void* data, Arena*, Str, Selection, CodeActionItem* out,
                       int cap) {
        auto* self = (DisabledActions*)data;
        for (int i = 0; i < self->n && i < cap; i++) {
            out[i] = self->items[i];
        }
        return self->n;
    }

    static bool Perform(void* data, InputState*, App*, Window*,
                        const CodeActionItem* item) {
        auto* self = (DisabledActions*)data;
        if (self->nPerformed < dimofi(self->performed)) {
            self->performed[self->nPerformed++] = item->title;
        }
        return true;
    }
};

static App* DisabledActionFixture(DisabledActions* provider, Window** win,
                                  InputState** editor) {
    App* app = TestAppNew();
    component::Init(app);
    auto entity = EntityNew<EditorMenuActions>(app);
    InputState* s = &entity.Get(app)->editor;
    s->kind = InputKind::Editor;
    s->mode.kind = LayoutModeKind::CodeEditor;
    InputAddCodeActionProvider(s, &DisabledActions::Provide, provider,
                               &DisabledActions::Perform);
    InputSetValue(s, StrL("value"));
    *win = TestWindowOpen(app, entity, 800, 400);
    InputFocus(s, app, *win);
    TestDraw(*win);
    *editor = s;
    return app;
}

// kit input/completions.rs
// disabled_code_actions_are_passed_over_and_never_performed.
static void DisabledCodeActionsArePassedOverAndNeverPerformed() {
    DisabledActions provider;
    provider
        .Add(StrL("Extract function"), StrL("Select an expression to extract"));
    provider.Add(StrL("Rename"), {});
    provider.Add(StrL("Inline variable"), StrL("No variable at the cursor"));
    provider.Add(StrL("Organize imports"), {});
    Window* win = nullptr;
    InputState* editor = nullptr;
    App* app = DisabledActionFixture(&provider, &win, &editor);

    // The menu opens on the first action that can be performed.
    TestSimulateKeystrokes(win, "secondary-.");
    utassert(editor->codeActions.open);
    TestSimulateKeystrokes(win, "enter");
    utassert(provider.nPerformed == 1);
    utassert(StrEq(provider.performed[0], StrL("Rename")));

    // Down passes over the disabled action below it.
    TestSimulateKeystrokes(win, "secondary-. down enter");
    utassert(provider.nPerformed == 2);
    utassert(StrEq(provider.performed[1], StrL("Organize imports")));
    utassert(StrEq(InputValue(editor), StrL("value")));
    TestAppFree(app);
}

// kit input/completions.rs
// enter_performs_nothing_when_every_code_action_is_disabled.
static void EnterPerformsNothingWhenEveryCodeActionIsDisabled() {
    DisabledActions provider;
    provider
        .Add(StrL("Extract function"), StrL("Select an expression to extract"));
    provider.Add(StrL("Inline variable"), StrL("No variable at the cursor"));
    Window* win = nullptr;
    InputState* editor = nullptr;
    App* app = DisabledActionFixture(&provider, &win, &editor);

    TestSimulateKeystrokes(win, "secondary-. down enter");
    utassert(editor->codeActions.open);
    utassert(provider.nPerformed == 0);
    TestSimulateKeystrokes(win, "escape");
    utassert(!editor->codeActions.open);
    utassert(StrEq(InputValue(editor), StrL("value")));
    TestAppFree(app);
}

// input/overlay.rs: a_reopened_completion_inserts_over_the_new_trigger.
static void AReopenedCompletionInsertsOverTheNewTrigger() {
    Arena* arena = ArenaNew();
    Ctx cx = {nullptr, nullptr, arena, {}};
    InputState editor;
    editor.kind = InputKind::Editor;
    InputSetValue(&editor, StrL("foo bar"));
    InputSetSelectedRange(&editor, nullptr, nullptr, 3, 3);
    auto* menu = component::CompletionMenu::New(&cx, &editor);
    CompletionItem first = {};
    first.label = StrL("first");
    menu->UpdateQuery(0, StrL("foo"))->Show(3, &first, 1);
    utassert(editor.completion.open);

    // Replace the visible menu directly, as when the provider replies
    // before the overlay has rendered a closed frame.
    InputSetSelectedRange(&editor, nullptr, nullptr, 7, 7);
    CompletionItem second = {};
    second.label = StrL("second");
    menu->UpdateQuery(4, StrL("bar"))->Show(7, &second, 1);
    utassert(editor.completion.open);
    utassert(menu->HandleAction(InputAction::Enter));
    utassert(StrEq(InputValue(&editor), StrL("foo second")));
    ArenaDelete(arena);
}

void TestInputCompletion() {
    TestSuite("input_completion");
    trigger_opens_at_line_start_and_after_whitespace();
    ranking_puts_prefix_matches_first();
    keyboard_selects_and_accepts_a_candidate();
    leaving_the_token_without_editing_releases_the_keyboard();
    OneDownSelectsTheNextCompletion();
    OneDownDoesNotPropagateFromTheCodeActionMenu();
    TabAcceptsTheSelectedCompletion();
    TabIndentsWithTheCodeActionMenuOpen();
    TabAcceptsTheVisibleCompletion();
    DisabledCodeActionsArePassedOverAndNeverPerformed();
    EnterPerformsNothingWhenEveryCodeActionIsDisabled();
    AReopenedCompletionInsertsOverTheNewTrigger();
}
