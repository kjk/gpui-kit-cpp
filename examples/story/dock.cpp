#include "Story.h"

// crates/story/src/stories/dock_story.rs: a DockArea with Explorer and
// Search in a left dock, the Editor beside Preview, Outline on the right,
// and Terminal and Problems in a collapsible bottom dock. The toolbar saves
// and restores that layout and opens the dock's options.
struct DockPanelData {
    // Panel::panel_name(): what a saved layout stores.
    const char* name;
    const char* title;
    const char* body;
    bool closable;
};

static DockPanelData kPanels[] = {
    {"DockStoryExplorer", "Explorer",
     "Drag this tab into the center to open it beside the editor.", true},
    {"DockStorySearch", "Search", "Two panels can share one tab group.", true},
    {"DockStoryOutline", "Outline",
     "Side docks resize from their inner edge and collapse from the tab bar.",
     true},
    {"DockStoryEditor", "Editor",
     "Drop a tab near an edge to split this group.", false},
    {"DockStoryPreview", "Preview",
     "Drag the divider to resize the two center groups.", true},
    {"DockStoryTerminal", "Terminal",
     "The bottom dock shares the workspace column.", true},
    {"DockStoryProblems", "Problems", "No problems detected.", true},
};

const int kNPanels = (int)(sizeof(kPanels) / sizeof(kPanels[0]));

enum {
    kExplorer = 0,
    kSearch,
    kOutline,
    kEditor,
    kPreview,
    kTerminal,
    kProblems,
};

enum {
    DockActCloseButtons = 3400,
    DockActCollapsedTabBar,
    DockActPanelStyleAuto,
    DockActPanelStyleTabBar,
    DockActLock,
    DockActBottomSpans,
    DockActSplitDivider,
    DockActToggleButtons,
    DockActVariantTab,
    DockActVariantOutline,
    DockActVariantPill,
    DockActVariantSegmented,
    DockActVariantUnderline,
    DockActVariantFolder,
};
static_assert((int)component::TabVariant::Tab == 0, "variant action ids");
static_assert((int)component::TabVariant::Folder ==
                  DockActVariantFolder - DockActVariantTab,
              "variant action ids");

struct DockStory {
    Entity<DockState> dock = {};
    bool seeded = false;
    // The Options menu's "Tab close buttons", off by default.
    bool closeButtonVisible = false;
    StoryToolbarState toolbar;
    // DockArea::dump. center < 0 means nothing has been saved yet, so
    // Restore stays disabled. Names point at the static panel table.
    DockAreaState saved;
    // Strings DockLoad copies for a panel the registry cannot rebuild.
    Arena* persist = nullptr;

    ~DockStory() { ArenaDelete(persist); }

    static El* Render(DockStory* self, Ctx* cx);
};

// DemoPanel::render: div().size_full().p_4().text_color(foreground).
static El* RenderPanel(Ctx* cx, void* data) {
    const Theme& th = ThemeNow(cx->app);
    const DockPanelData* d = (const DockPanelData*)data;
    return Div(cx->a)->SizeFull()->Pad(16)->Child(
        StoryTxt(cx, Str(d->body), 16, th.foreground)->Wrap());
}

// register_panel: a saved name with no live panel is built again from the
// same spec the first layout used.
static DockPanelDef BuildStoryPanel(const PanelBuildContext*, Window*, App*,
                                    void* data) {
    const DockPanelData* d = (const DockPanelData*)data;
    DockPanelDef def;
    def.name = Str(d->name);
    def.title = Str(d->title);
    def.render = RenderPanel;
    def.data = data;
    def.closable = d->closable;
    return def;
}

static void DockAct(DockStory* self, Ctx* cx, const ClickEvent*, int64_t act) {
    component::DockSkin skin = component::DockSkin::New(self->dock);
    DockState* s = self->dock.Get(cx);
    if (act == DockActCloseButtons) {
        self->closeButtonVisible = !self->closeButtonVisible;
        skin.SetCloseButtonVisible(cx->app, cx->win, self->closeButtonVisible);
    } else if (act == DockActCollapsedTabBar) {
        skin.SetCollapsedTabBarVisible(cx->app, cx->win,
                                       !skin.IsCollapsedTabBarVisible(cx->app));
    } else if (act == DockActPanelStyleAuto) {
        skin.SetPanelStyle(cx->app, cx->win, DockPanelStyle::Auto);
    } else if (act == DockActPanelStyleTabBar) {
        skin.SetPanelStyle(cx->app, cx->win, DockPanelStyle::TabBar);
    } else if (act == DockActLock && s) {
        s->locked = !s->locked;
    } else if (act == DockActBottomSpans && s) {
        DockSetBottomDockSpansSides(s, cx, !s->bottomDockSpansSides);
    } else if (act == DockActSplitDivider) {
        skin.SetSplitDividerLineVisible(
            cx->app, cx->win, !skin.IsSplitDividerLineVisible(cx->app));
    } else if (act == DockActToggleButtons) {
        skin.SetToggleButtonVisible(cx->app, cx->win,
                                    !skin.IsToggleButtonVisible(cx->app));
    } else if (act >= DockActVariantTab && act <= DockActVariantFolder) {
        skin.SetTabVariant(cx->app, cx->win,
                           (component::TabVariant)(act - DockActVariantTab));
    } else {
        StoryToolbarApply(&self->toolbar, nullptr, (int)act);
    }
    Notify(cx);
}

static void OnSaveLayout(DockStory* self, Ctx* cx, const ClickEvent*) {
    DockState* s = self->dock.Get(cx);
    if (!s) {
        return;
    }
    DockDump(s, &self->saved);
    Notify(cx);
}

static void OnRestoreLayout(DockStory* self, Ctx* cx, const ClickEvent*) {
    if (self->saved.center < 0) {
        return;
    }
    DockState* s = self->dock.Get(cx);
    if (!s) {
        return;
    }
    if (!self->persist) {
        self->persist = ArenaNew();
    }
    if (!DockLoad(s, &self->saved, self->persist,
                  component::DockInvalidPanelRender, cx->app, cx->win,
                  self->dock)) {
        logf("Failed to restore dock layout");
    }
    Notify(cx);
}

// A Dock's item is a split holding the group, which gives the group the
// parent that lets its tabs move.
static int SideGroup(DockState* s, int panelA, int panelB) {
    int tabs = DockNewTabs(s);
    DockTabsAdd(s, tabs, panelA);
    if (panelB >= 0) {
        DockTabsAdd(s, tabs, panelB);
    }
    int split = DockNewSplit(s, Axis::Vertical);
    DockSplitAdd(s, split, tabs, 0);
    return split;
}

// DockStory::new_view.
static void Seed(DockStory* self, Ctx* cx) {
    self->dock = EntityNewState<DockState>(cx->app);
    DockState* s = self->dock.Get(cx);
    if (!s) {
        return;
    }
    for (int i = 0; i < kNPanels; i++) {
        register_panel(cx->app, Str(kPanels[i].name), BuildStoryPanel,
                       &kPanels[i]);
    }
    // DockSkin::dock_area("dock-story", Some(1), ..)
    s->hasVersion = true;
    s->version = 1;
    int panel[kNPanels];
    for (int i = 0; i < kNPanels; i++) {
        DockPanelDef def =
            BuildStoryPanel(nullptr, nullptr, nullptr, &kPanels[i]);
        panel[i] = DockAddPanelDef(s, def);
    }

    // h_split: Editor takes the rest, Preview is 320px.
    int editor = DockNewTabs(s);
    DockTabsAdd(s, editor, panel[kEditor]);
    int preview = DockNewTabs(s);
    DockTabsAdd(s, preview, panel[kPreview]);
    int split = DockNewSplit(s, Axis::Horizontal);
    DockSplitAdd(s, split, editor, 0);
    DockSplitAdd(s, split, preview, 320);
    s->center = split;

    s->left.node = SideGroup(s, panel[kExplorer], panel[kSearch]);
    s->left.SetSize(220);
    DockSetCollapsible(s, DockPlacement::Left, true);
    s->right.node = SideGroup(s, panel[kOutline], -1);
    s->right.SetSize(200);
    DockSetCollapsible(s, DockPlacement::Right, true);
    s->bottom.node = SideGroup(s, panel[kTerminal], panel[kProblems]);
    s->bottom.SetSize(160);
    DockSetCollapsible(s, DockPlacement::Bottom, true);
    component::DockSkin::New(self->dock)
        .SetToggleButtonVisible(cx->app, cx->win, true);
}

static El* OptionsMenu(DockStory* self, Ctx* cx) {
    component::DockSkin skin = component::DockSkin::New(self->dock);
    DockState* s = self->dock.Get(cx);
    DockPanelStyle style = skin.GetPanelStyle(cx->app);
    bool locked = s && s->locked;
    component::PopupMenu* styles =
        component::PopupMenu::New(cx, StrL("dock-panel-style"));
    styles->MenuWithCheck(StrL("Auto"), style == DockPanelStyle::Auto)
        ->OnClick(Listen(cx, &DockAct, DockActPanelStyleAuto));
    styles->MenuWithCheck(StrL("Tab bar"), style == DockPanelStyle::TabBar)
        ->OnClick(Listen(cx, &DockAct, DockActPanelStyleTabBar));
    component::PopupMenu* menu =
        component::PopupMenu::New(cx, StrL("dock-options-menu"));
    menu->Submenu(StrL("Panel style"), styles);
    component::TabVariant variant = skin.GetTabVariant(cx->app);
    component::PopupMenu* variants =
        component::PopupMenu::New(cx, StrL("dock-tab-variant"));
    variants->MenuWithCheck(StrL("Tab"), variant == component::TabVariant::Tab)
        ->OnClick(Listen(cx, &DockAct, DockActVariantTab));
    variants
        ->MenuWithCheck(StrL("Outline"),
                        variant == component::TabVariant::Outline)
        ->OnClick(Listen(cx, &DockAct, DockActVariantOutline));
    variants
        ->MenuWithCheck(StrL("Pill"), variant == component::TabVariant::Pill)
        ->OnClick(Listen(cx, &DockAct, DockActVariantPill));
    variants
        ->MenuWithCheck(StrL("Segmented"),
                        variant == component::TabVariant::Segmented)
        ->OnClick(Listen(cx, &DockAct, DockActVariantSegmented));
    variants
        ->MenuWithCheck(StrL("Underline"),
                        variant == component::TabVariant::Underline)
        ->OnClick(Listen(cx, &DockAct, DockActVariantUnderline));
    variants
        ->MenuWithCheck(StrL("Folder"),
                        variant == component::TabVariant::Folder)
        ->OnClick(Listen(cx, &DockAct, DockActVariantFolder));
    menu->Submenu(StrL("Tab variant"), variants);
    menu->MenuWithCheck(StrL("Lock layout"), locked)
        ->OnClick(Listen(cx, &DockAct, DockActLock));
    menu->MenuWithCheck(StrL("Bottom dock spans sides"),
                        s && s->bottomDockSpansSides)
        ->OnClick(Listen(cx, &DockAct, DockActBottomSpans));
    menu->Separator();
    menu->MenuWithCheck(StrL("Tab close buttons"), self->closeButtonVisible)
        ->OnClick(Listen(cx, &DockAct, DockActCloseButtons));
    menu->MenuWithCheck(StrL("Collapsed bottom tab bar"),
                        skin.IsCollapsedTabBarVisible(cx->app))
        ->OnClick(Listen(cx, &DockAct, DockActCollapsedTabBar));
    menu->MenuWithCheck(StrL("Split divider lines"),
                        skin.IsSplitDividerLineVisible(cx->app))
        ->OnClick(Listen(cx, &DockAct, DockActSplitDivider));
    menu->MenuWithCheck(StrL("Dock toggle buttons"),
                        skin.IsToggleButtonVisible(cx->app))
        ->OnClick(Listen(cx, &DockAct, DockActToggleButtons));
    return component::DropdownMenu::New(cx, StrL("dock-options"))
        ->Trigger(StoryToolbarButton(cx, StrL("dock-options-btn"),
                                     IconName::None, StrL("Options"), {}))
        ->AnchorRight()
        ->Menu(menu)
        ->IntoEl();
}

El* DockStory::Render(DockStory* self, Ctx* cx) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    if (!self->seeded) {
        self->seeded = true;
        Seed(self, cx);
    }
    El* page = Div(a)->FlexCol()->SizeFull();
    // story_toolbar_group().p_2(): Save, Restore, then Options.
    El* group = StoryToolbarGroup(cx);
    group->Child(StoryToolbarButton(cx, StrL("dock-save-layout"),
                                    IconName::None, StrL("Save layout"),
                                    Listen(cx, &OnSaveLayout)));
    group->Child(StoryToolbarButton(
        cx, StrL("dock-restore-layout"), IconName::None, StrL("Restore layout"),
        Listen(cx, &OnRestoreLayout), self->saved.center < 0));
    group->Child(OptionsMenu(self, cx));
    page->Child(Div(a)->Pad(8)->W(kFill)->Child(group));
    page->Child(
        Div(a)
            ->FlexCol()
            ->Flex1()
            ->MinH(0)
            ->W(kFill)
            ->BorderT(1, th.border)
            ->Child(component::DockArea::New(cx, StrL("dock-story"), self->dock)
                        ->IntoEl()));
    return page;
}

STORY_PAGE(StoryDock, DockStory);
