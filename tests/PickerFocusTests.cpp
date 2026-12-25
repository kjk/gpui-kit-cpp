/* Ported from crates/kit/tests/integration/picker_focus.rs.
 *
 * Focus leaves an open Select or Combobox the way it leaves a closed one: Tab
 * and Shift-Tab reach the controls beside it, and its list goes away. */

#include "Test.h"

namespace {

enum FormButton {
    kFirst,
    kBefore,
    kAfter,
    kLast,
    kButtons
};

struct ClosedCount {
    int closed = 0;

    static void OnDismiss(ClosedCount* self, Ctx*, const DismissEvent*) {
        self->closed++;
    }
    static void OnCombobox(ClosedCount* self, Ctx*,
                           const component::ComboboxEvent* event) {
        if (event->kind == component::ComboboxEventKind::Confirm) {
            self->closed++;
        }
    }
};

// What a form draws around its picker.
struct FormLayout {
    bool before = true;
    bool after = true;
    bool footer = false;
};

struct PickerForm {
    Entity<component::SelectState> select = {};
    Entity<component::ComboboxState> combobox = {};
    component::SearchableItem items[3];
    FocusHandle buttons[kButtons];
    Bounds first = {};
    FormLayout layout;
    // The picker at the end of a form taller than its scroll area.
    bool tall = false;
    // Drawn inside a dialog.
    bool dialog = false;
    float scrollY = 0;
    int appTabs = 0;

    static void OnScroll(PickerForm* self, Ctx* cx, const ScrollEvent* ev) {
        if (self->scrollY != ev->offsetY) {
            self->scrollY = ev->offsetY;
            Notify(cx);
        }
    }
    static void OnAppTab(PickerForm* self, Ctx*, const ActionEvent*) {
        self->appTabs++;
    }

    El* Button(Ctx* cx, FormButton which) {
        static const char* const kLabels[] = {"First", "Before", "After",
                                              "Last"};
        Str label = Str(kLabels[which]);
        return component::Button::New(cx, label)
            ->Label(label)
            ->TrackFocus(buttons[which])
            ->IntoEl();
    }
    static El* Footer(Ctx* cx, void*) {
        return component::Button::New(cx, StrL("footer"))
            ->Label(StrL("Footer"))
            ->IntoEl();
    }
    El* Picker(Ctx* cx, bool footer) {
        if (!combobox.IsValid()) {
            return component::Select::New(cx, StrL("picker"), select)
                ->Items(items, dimof(items))
                ->W(200)
                ->IntoEl();
        }
        auto* box = component::Combobox::New(cx, StrL("picker"), combobox)
                        ->Items(items, dimof(items))
                        ->W(200);
        if (footer) box->RenderFooter(nullptr, &Footer);
        return box->IntoEl();
    }

    static El* Render(PickerForm* self, Ctx* cx) {
        El* form = Div(cx->a)->FlexCol();
        if (self->tall) {
            form->Child(self->Button(cx, kFirst)->BoundsOut(&self->first))
                ->Child(Div(cx->a)->H(400)->Shrink0())
                ->Child(self->Picker(cx, true));
            El* area =
                Scrollbar::Apply(cx, form, StrL("tall"), self->scrollY, 0,
                                 Listen(cx, &OnScroll), ScrollAxis::Vertical)
                    ->H(100)
                    ->W(300);
            return Div(cx->a)
                ->KeyContext(StrL("TallForm"))
                ->OnAction(ActionOf(StrL("picker_focus::AppTab")),
                           Listen(cx, &OnAppTab))
                ->Child(area);
        }
        if (self->layout.before) {
            form->Child(self->Button(cx, kFirst))
                ->Child(self->Button(cx, kBefore));
        }
        form->Child(self->Picker(cx, self->layout.footer));
        if (self->layout.after) {
            form->Child(self->Button(cx, kAfter))
                ->Child(self->Button(cx, kLast));
        }
        if (!self->dialog) {
            return form;
        }
        // The caller's own surface, so no default footer button is in the
        // tab order.
        return component::Dialog::New(cx)
            ->Open(true)
            ->Entrance(component::DialogEntrance::None)
            ->CloseButton(false)
            ->Surface(form)
            ->IntoEl(WindowSize(cx->win));
    }
};

// A window with a control of its own behind a dialog.
struct PickerBackground {
    FocusHandle button;

    static El* Render(PickerBackground* self, Ctx* cx) {
        return Div(cx->a)->Child(component::Button::New(cx, StrL("background"))
                                     ->Label(StrL("Background"))
                                     ->TrackFocus(self->button)
                                     ->IntoEl());
    }
};

struct PickerFixture {
    App* app;
    Window* win = nullptr;
    Entity<PickerForm> entity;
    PickerForm* form;
    ClosedCount* count;
    component::SearchableListState* list;

    PickerFixture(bool combobox, bool searchable) {
        app = TestAppNew();
        component::Init(app);
        entity = EntityNew<PickerForm>(app);
        form = entity.Get(app);
        const Str names[] = {StrL("Apple"), StrL("Banana"), StrL("Cherry")};
        for (int i = 0; i < dimofi(names); i++) {
            form->items[i].title = form->items[i].value = names[i];
        }
        for (FocusHandle& button : form->buttons) button = FocusHandleNew(app);
        auto sink = EntityNewState<ClosedCount>(app);
        count = sink.Get(app);
        IndexPath apple = IndexPathNew(0);
        Ctx cx = {app, nullptr};
        if (combobox) {
            form->combobox = component::ComboboxState::New(app);
            auto* state = form->combobox.Get(app);
            state->Searchable(searchable);
            state->SetItems(form->items, dimofi(form->items));
            state->SetSelectedIndices(&apple, 1, &cx);
            list = state->List();
            SubscribeTo(app, form->combobox, sink, &ClosedCount::OnCombobox);
        } else {
            form->select = component::SelectState::New(app);
            auto* state = form->select.Get(app);
            state->Searchable(searchable);
            state->SetItems(form->items, dimofi(form->items));
            state->SetSelectedIndex(&apple, &cx);
            list = state->List();
            SubscribeTo(app, form->select, sink, &ClosedCount::OnDismiss);
        }
    }
    ~PickerFixture() { TestAppFree(app); }

    void Draw() {
        TestRunUntilParked(app);
        TestDraw(win);
    }
    void Keys(const char* keys) {
        const char* p = keys;
        while (*p) {
            char one[24];
            int n = 0;
            while (*p == ' ') p++;
            while (*p && *p != ' ' && n < 23) one[n++] = *p++;
            one[n] = 0;
            TestSimulateKeystrokes(win, one);
            if (StrEq(Str(one), "enter")) {
                WindowKeyUp(win, KeyReturn, false, false, false, false, false);
                TestFlushEffects(app);
            }
            Draw();
        }
    }
    // Opens the picker's list, from the keyboard.
    void Open(const char* keys) {
        win = TestWindowOpen(app, entity, 800, 600, 1);
        Draw();
        Keys(keys);
        utassert(IsOpen());
        count->closed = 0;
    }
    // Whether the last frame drew the picker open.
    bool IsOpen() const {
        for (const auto& node : win->accessibility) {
            if (node.info.role == AccessibilityRole::ListBox) return true;
        }
        return false;
    }
    bool Focused(FormButton which) const {
        return FocusHandleIsFocused(win, form->buttons[which]);
    }
};

// tab_and_shift_tab_leave_an_open_picker_for_the_controls_beside_it.
void TabAndShiftTabLeaveAnOpenPickerForTheControlsBesideIt() {
    for (bool combobox : {false, true}) {
        for (bool searchable : {false, true}) {
            for (bool backward : {false, true}) {
                PickerFixture fixture(combobox, searchable);
                fixture.Open("tab tab tab enter");
                fixture.Keys(backward ? "shift-tab" : "tab");
                utassert(fixture.Focused(backward ? kBefore : kAfter));
                utassert(!fixture.IsOpen() && !fixture.list->open);
                utassert(fixture.count->closed == 1);
            }
        }
    }
}

// a_picker_that_loses_focus_draws_its_list_closed.
void APickerThatLosesFocusDrawsItsListClosed() {
    for (bool combobox : {false, true}) {
        for (bool searchable : {false, true}) {
            PickerFixture fixture(combobox, searchable);
            fixture.Open("tab tab tab enter");
            // The application moves focus, so no key closes the list first.
            fixture.win->dirty = false;
            // FocusNext would reach the query field of an open list.
            FocusHandleFocus(fixture.win, fixture.form->buttons[kAfter]);
            TestRunUntilParked(fixture.app);
            utassert(fixture.win->dirty || !fixture.IsOpen());
            TestDraw(fixture.win);
            utassert(!fixture.IsOpen());
        }
    }
}

// leaving_an_open_picker_at_the_end_of_the_window_wraps_around.
void LeavingAnOpenPickerAtTheEndOfTheWindowWrapsAround() {
    for (bool combobox : {false, true}) {
        for (bool searchable : {false, true}) {
            for (bool footer : {false, true}) {
                if (footer && !combobox) continue;
                for (bool backward : {false, true}) {
                    PickerFixture fixture(combobox, searchable);
                    fixture.form->layout = {!backward, backward, footer};
                    fixture.Open(backward ? "tab enter" : "tab tab tab enter");
                    fixture.Keys(backward ? "shift-tab" : "tab");
                    utassert(fixture.Focused(backward ? kLast : kFirst));
                    utassert(!fixture.IsOpen());
                    utassert(fixture.count->closed == 1);
                }
            }
        }
    }
}

// leaving_an_open_picker_at_the_end_of_a_dialog_stays_in_the_dialog.
void LeavingAnOpenPickerAtTheEndOfADialogStaysInTheDialog() {
    for (bool combobox : {false, true}) {
        for (bool searchable : {false, true}) {
            for (bool footer : {false, true}) {
                if (footer && !combobox) continue;
                for (bool backward : {false, true}) {
                    PickerFixture fixture(combobox, searchable);
                    fixture.form->layout = {!backward, backward, footer};
                    fixture.form->dialog = true;
                    App* app = fixture.app;
                    auto page = EntityNew<PickerBackground>(app);
                    page.Get(app)->button = FocusHandleNew(app);
                    Window* win = WindowAlloc(app, WinOpts{});
                    win->paint.dpi = 96;
                    win->paint.viewW = 800;
                    win->paint.viewH = 600;
                    win->root = gpui::Root::New(app, win, page.id).id;
                    fixture.win = win;
                    fixture.Draw();
                    Ctx cx = {app, win};
                    WindowOpenDialog(&cx, fixture.entity);
                    TestDraw(win);
                    fixture.Draw();
                    fixture.Draw();
                    FocusHandleFocus(win, fixture.list->triggerFocus);
                    fixture.Keys("enter");
                    utassert(fixture.IsOpen());
                    fixture.Keys(backward ? "shift-tab" : "tab");
                    utassert(fixture.Focused(backward ? kLast : kFirst));
                    utassert(!fixture.IsOpen());
                }
            }
        }
    }
}

// leaving_an_open_picker_scrolls_to_the_control_it_wraps_around_to.
void LeavingAnOpenPickerScrollsToTheControlItWrapsAroundTo() {
    for (bool combobox : {false, true}) {
        PickerFixture fixture(combobox, true);
        fixture.form->tall = true;
        fixture.Open("shift-tab enter");
        utassert(!fixture.Focused(kFirst) && fixture.form->scrollY > 0);
        fixture.Keys("tab");
        utassert(fixture.Focused(kFirst));
        // Scroll offsets land on device pixels.
        utassert(fixture.form->scrollY < 1.f);
    }
}

// an_open_picker_keeps_the_focus_when_the_application_takes_tab.
void AnOpenPickerKeepsTheFocusWhenTheApplicationTakesTab() {
    for (bool combobox : {false, true}) {
        PickerFixture fixture(combobox, true);
        KeyBinding bindings[] = {
            {"tab", ActionOf(StrL("picker_focus::AppTab")), "TallForm"},
        };
        KeymapBind(bindings, dimofi(bindings));
        fixture.form->tall = true;
        fixture.Open("shift-tab enter");
        fixture.Keys("tab");
        utassert(fixture.form->appTabs == 1);
        utassert(FocusHandleIsFocused(fixture.win, fixture.list->triggerFocus));
        utassert(!fixture.IsOpen());
        KeymapClear();
    }
}

} // namespace

void TestPickerFocus() {
    TabAndShiftTabLeaveAnOpenPickerForTheControlsBesideIt();
    APickerThatLosesFocusDrawsItsListClosed();
    LeavingAnOpenPickerAtTheEndOfTheWindowWrapsAround();
    LeavingAnOpenPickerAtTheEndOfADialogStaysInTheDialog();
    LeavingAnOpenPickerScrollsToTheControlItWrapsAroundTo();
    AnOpenPickerKeepsTheFocusWhenTheApplicationTakesTab();
}
