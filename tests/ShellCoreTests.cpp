/* Engine-independent shell semantics, ported from crates/shell/src/{value,
 * metrics, capability, policy, scope, spec, snapshot}.rs. */

#include "Test.h"

#include "quickjs/quickjs.h"

#include <stdio.h>
#include <string.h>
#if !GPUI_OS_WINDOWS
#include <unistd.h>
#endif

using namespace gpui::shell;

// ExecWaitIdle drains the C++ pool. cx.spawn's Promise.then lives on the
// QuickJS job queue, so a host call that settled on a worker can leave the
// script's live tasks queued until those jobs run.
static bool ShellSettle(ShellRuntime* runtime, int timeoutMs) {
    for (int waited = 0; waited <= timeoutMs; waited++) {
        ExecDrain();
        if (runtime) {
            ShellError jobs = {};
            runtime->DrainJobs(1024, &jobs);
            ShellErrorClear(&jobs);
        }
        if (ExecPending() == 0 && ExecQueued() == 0 &&
            (!runtime || runtime->LiveTasks() == 0)) {
            return true;
        }
        PlatSleepMs(1);
    }
    return false;
}

static void BridgedValuesMatchJavaScriptConversions() {
    utassert(!BridgedIsTruthy(Bridged::Nil()));
    utassert(!BridgedIsTruthy(Bridged::Bool(false)));
    utassert(BridgedIsTruthy(Bridged::Bool(true)));
    utassert(!BridgedIsTruthy(Bridged::Number(0)));
    utassert(!BridgedIsTruthy(Bridged::Number(NAN)));
    utassert(BridgedIsTruthy(Bridged::Number(-2)));
    utassert(!BridgedIsTruthy(Bridged::String(StrL(""))));
    utassert(BridgedIsTruthy(Bridged::String(StrL("0"))));

    Hsla color = {};
    utassert(BridgedAsColor(Bridged::String(StrL("#123")), &color));
    Rgba rgb = HslaToRgba(color);
    utassert(rgb.r <= 0x11 && 0x11 - rgb.r <= 1);
    utassert(rgb.g <= 0x22 && 0x22 - rgb.g <= 1);
    utassert(rgb.b <= 0x33 && 0x33 - rgb.b <= 1 && rgb.a == 0xff);
    utassert(BridgedAsColor(Bridged::String(StrL("#10203080")), &color));
    rgb = HslaToRgba(color);
    utassert(rgb.r <= 0x10 && 0x10 - rgb.r <= 1);
    utassert(rgb.g <= 0x20 && 0x20 - rgb.g <= 1);
    utassert(rgb.b <= 0x30 && 0x30 - rgb.b <= 1);
    utassert(rgb.a == 0x80);

    ShellError error = {};
    utassert(!BridgedAsColor(Bridged::String(StrL("#12")), &color, &error));
    utassert(error.IsSet());
    ShellErrorClear(&error);
    // value.rs: signed strings are invalid even at a valid hex length.
    utassert(!BridgedAsColor(Bridged::String(StrL("#+abcde")), &color));
    utassert(!BridgedAsColor(Bridged::String(StrL("#+abcdef0")), &color));
    utassert(!BridgedAsF32(Bridged::Bool(true), nullptr, &error));
    utassert(StrStartsWith(error.message, StrL("expected a number")));
    ShellErrorClear(&error);
}

static void RuntimeMetricsSeparateScriptNativeAndFrames() {
    Metrics metrics = {};
    MetricsAdd(&metrics, MetricsTimerKind::ScriptRender, 100);
    MetricsAdd(&metrics, MetricsTimerKind::ScriptRender, 300);
    MetricsAdd(&metrics, MetricsTimerKind::Native, 80);
    MetricsAdd(&metrics, MetricsTimerKind::Materialize, 40);
    MetricsAdd(&metrics, MetricsTimerKind::FrameScript, 10);
    RuntimeMetrics reading = MetricsRead(&metrics);
    utassert(reading.scriptRenders == 2);
    utassert(reading.MeanScriptRenderNanos() == 200);
    utassert(reading.MeanNativeNanos() == 40);
    utassert(reading.MeanScriptOnlyNanos() == 160);
    utassert(reading.slowestScriptRenderNanos == 300);
    utassert(reading.materializations == 1);
    utassert(reading.MeanMaterializeNanos() == 50);
    // A frame script call adds its time to the materialize total without
    // moving the materialize count, and is counted on its own.
    utassert(reading.frameScriptCalls == 1);

    RuntimeMetrics earlier = {};
    earlier.scriptRenders = 1;
    earlier.scriptRenderNanos = 120;
    earlier.nativeNanos = 100; // Later counter is smaller: saturate.
    earlier.materializations = 4;
    RuntimeMetrics delta = reading.Since(earlier);
    utassert(delta.scriptRenders == 1);
    utassert(delta.scriptRenderNanos == 280);
    utassert(delta.nativeNanos == 0);
    utassert(delta.materializations == 0);
    utassert(delta.slowestScriptRenderNanos == 300);
}

static void CapabilitiesAreDenyFirstAndScoped() {
    utassert(IsOpenableUrl(StrL("http://example.com/docs")));
    utassert(IsOpenableUrl(StrL("HTTPS://example.com:8443/docs")));
    utassert(IsOpenableUrl(StrL("https://[::1]/")));
    utassert(!IsOpenableUrl(StrL("file:///tmp/document")));
    utassert(!IsOpenableUrl(StrL("test:example")));
    utassert(!IsOpenableUrl(StrL("/docs")));
    utassert(!IsOpenableUrl(StrL("https://")));
    utassert(!IsOpenableUrl(StrL("https://example.com:bad")));
    utassert(!IsOpenableUrl(StrL("https://example.com\\docs")));

    Capabilities denied;
    utassert(!denied.HasReadAccess());
    utassert(!denied.HasWriteAccess());
    utassert(!denied.HasStorage());
    utassert(!denied.MayReach(StrL("example.com")));
    utassert(!denied.MayRun(StrL("git")));
    utassert(!denied.IsClipboardReadable());
    utassert(!denied.IsClipboardWritable());
    utassert(!denied.MayExit());

    Str commands[] = {StrL("git"), StrL("bun")};
    ExecuteGrant execute = ExecuteGrant::Allowed(commands, 2);
    Capabilities allowed;
    allowed.SetExecute(execute)
        .AddNetworkHost(StrL("EXAMPLE.COM"))
        .Storage(true)
        .ClipboardRead(true)
        .ClipboardWrite(true)
        .Exit(true);
    utassert(allowed.MayRun(StrL("git")));
    utassert(!allowed.MayRun(StrL("Git")));
    utassert(allowed.MayReach(StrL("example.com")));
    utassert(allowed.MayRequest(StrL("https"), StrL("example.com"), 443, true,
                                StrL("DELETE"), StrL("/anything")));
    utassert(allowed.HasStorage() && allowed.IsClipboardReadable());
    utassert(allowed.IsClipboardWritable() && allowed.MayExit());

    HttpRequestGrant api(StrL("api.example.com"));
    api.AddMethod(StrL("get"))
        .AddMethod(StrL("POST"))
        .AddPath(StrL("/health"))
        .AddPathPrefix(StrL("/v1/items"));
    Capabilities scoped;
    scoped.AddHttpRequest(api);
    utassert(scoped.MayRequest(StrL("HTTPS"), StrL("API.EXAMPLE.COM"), 0, false,
                               StrL("GET"), StrL("/health")));
    utassert(scoped.MayRequest(StrL("https"), StrL("api.example.com"), 443,
                               true, StrL("post"), StrL("/v1/items/7")));
    utassert(!scoped.MayRequest(StrL("https"), StrL("api.example.com"), 444,
                                true, StrL("GET"), StrL("/health")));
    utassert(!scoped.MayRequest(StrL("https"), StrL("api.example.com"), 443,
                                true, StrL("PATCH"), StrL("/health")));
    utassert(!scoped.MayRequest(StrL("https"), StrL("api.example.com"), 443,
                                true, StrL("GET"), StrL("/v1/itemset")));
}

// capability.rs a_get_needs_a_grant_for_its_scheme_host_port_and_path
static void AGetNeedsAGrantForItsSchemeHostPortAndPath() {
    HttpRequestGrant docs(StrL("docs.example.com"));
    docs.AddMethod(StrL("GET")).AddPathPrefix(StrL("/guide/"));
    Capabilities capabilities;
    capabilities.AddNetworkHost(StrL("gpui-kit.com")).AddHttpRequest(docs);
    const char* allowed[] = {"https://gpui-kit.com/",
                             "http://GPUI-Kit.com:8080/any",
                             "https://docs.example.com/guide/intro"};
    for (const char* url : allowed) {
        utassert(capabilities.MayGet(Str(url)));
    }
    const char* denied[] = {"https://docs.example.com/admin",
                            "https://docs.example.com/guide/../admin",
                            "https://docs.example.com/guide/%2E%2e/admin",
                            "http://docs.example.com/guide/intro",
                            "https://docs.example.com:8443/guide/intro",
                            "http://127.0.0.1/",
                            "file:///etc/passwd",
                            "gpui-kit.com"};
    for (const char* url : denied) {
        utassert(!capabilities.MayGet(Str(url)));
    }
}

static void FilesystemGrantsReturnRootRelativeAuthority() {
#if GPUI_OS_WINDOWS
    Str root = StrL("C:/safe");
    Str absolute = StrL("c:\\safe\\dir\\file.txt");
#else
    Str root = StrL("/safe");
    Str absolute = StrL("/safe/dir/file.txt");
#endif
    Capabilities capabilities;
    capabilities.AddReadRoot(root).AddWriteRoot(root);
    CapabilityPath path = {};
    CapabilityError error = {};
    utassert(capabilities
                 .ResolvePath(absolute, CapabilityAccess::Read, &path, &error));
    utassert(StrEq(path.root, root));
    utassert(StrEq(path.relative, StrL("dir/file.txt")));
    path.Free();
    utassert(capabilities.ResolvePath(StrL("inside/../file.txt"),
                                      CapabilityAccess::Write, &path, &error));
    utassert(StrEq(path.root, root));
    utassert(StrEq(path.relative, StrL("file.txt")));
    path.Free();
    utassert(!capabilities.ResolvePath(StrL("../escape.txt"),
                                       CapabilityAccess::Read, &path, &error));
    utassert(error.kind == CapabilityErrorKind::OutsideRoots);
    CapabilityErrorFree(&error);

    Capabilities none;
    utassert(!none.ResolvePath(StrL("file.txt"), CapabilityAccess::Read, &path,
                               &error));
    utassert(error.kind == CapabilityErrorKind::NotGranted);
    Arena* arena = ArenaNew();
    utassert(StrStartsWith(CapabilityErrorMessage(arena, error),
                           StrL("filesystem read is not granted")));
    ArenaDelete(arena);
    CapabilityErrorFree(&error);
}

static void PoliciesFreezeCapabilityGrants() {
    PolicySetDefault(nullptr);
    Policy* old = PolicyDefault();
    utassert(!PolicyCapabilities(old).HasStorage());

    Capabilities wider;
    wider.Storage(true).ClipboardRead(true);
    PolicyUpdateDefaultCapabilities(wider);
    Policy* fresh = PolicyDefault();
    utassert(!PolicyCapabilities(old).HasStorage());
    utassert(PolicyCapabilities(fresh).HasStorage());
    utassert(PolicyCapabilities(fresh).IsClipboardReadable());
    PolicyRelease(old);
    PolicyRelease(fresh);
    PolicySetDefault(nullptr);
}

static void ScopeGenerationsExpireAdoptAndRefuseReentry() {
    App app;
    Window window;
    uint64_t first = 0;
    {
        CallScopeGuard outer = ScopeEnter(&window, &app, ScopePhase::Render);
        first = outer.Generation();
        utassert(first != 0 && ScopeCurrentGeneration() == first);
        utassert(ScopeCurrentPhase() == ScopePhase::Render);
        utassert(!ScopePhaseAllowsNotify(ScopeCurrentPhase()));
        ScopeHostContext host = ScopeHostForGeneration(first);
        utassert(host.IsSet() && host.GetWindow() == &window &&
                 host.GetApp() == &app);
        utassert(!ScopeCurrentHost().IsSet());
        ShellError error = {};
        utassert(!ScopeHostForGeneration(first, &error).IsSet());
        utassert(error.IsSet());
        ShellErrorClear(&error);
    }
    ShellError stale = {};
    utassert(!ScopeHostForGeneration(first, &stale).IsSet());
    utassert(StrEq(stale.message, ScopeStaleContextMessage()));
    ShellErrorClear(&stale);

    {
        CallScopeGuard layout = ScopeEnter(&window, &app, ScopePhase::Layout);
        utassert(layout.Generation() != first);
        ScopeAdopt(first);
        ScopeHostContext adopted = ScopeHostForGeneration(first);
        utassert(adopted.IsSet());
    }
    utassert(!ScopeHasCurrent());

    // The borrow belongs to the frame, not the thread: a frame entered while
    // an outer frame's host is held borrows its own, and giving it back does
    // not give back the outer one.
    {
        CallScopeGuard outer = ScopeEnter(&window, &app, ScopePhase::Event);
        ScopeHostContext held = ScopeCurrentHost();
        utassert(held.IsSet());
        {
            CallScopeGuard inner =
                ScopeEnter(&window, &app, ScopePhase::Layout);
            ScopeHostContext own = ScopeCurrentHost();
            utassert(own.IsSet());
            utassert(!ScopeCurrentHost().IsSet());
        }
        utassert(!ScopeCurrentHost().IsSet());
        utassert(ScopeCurrentGeneration() == outer.Generation());
    }
    utassert(!ScopeHasCurrent());

    // A guard assigned over leaves its old frame from under the new one,
    // rather than leaving it on the stack for good.
    {
        CallScopeGuard moved = ScopeEnter(&window, &app, ScopePhase::Event);
        uint64_t old = moved.Generation();
        moved = ScopeEnter(&window, &app, ScopePhase::Task);
        utassert(moved.Generation() != old);
        utassert(ScopeCurrentGeneration() == moved.Generation());
        utassert(ScopeCurrentPhase() == ScopePhase::Task);
    }
    utassert(!ScopeHasCurrent());
}

static Component Kind(ComponentKind kind, Str text = {}) {
    Component component = {};
    component.kind = kind;
    component.text = text;
    return component;
}

static void SpecElementsAreSingleUseValues() {
    SpecArena arena;
    SpecId parent = arena.Push(Kind(ComponentKind::Div));
    SpecId other = arena.Push(Kind(ComponentKind::Div));
    SpecId child = arena.Push(Kind(ComponentKind::Text, StrL("hi")));
    SpecError error = {};
    utassert(arena.Attach(parent, child));
    utassert(!arena.Attach(other, child, &error));
    utassert(error.kind == SpecErrorKind::AlreadyParented);
    utassert(StrEq(error.component, StrL("text")));
    SpecOp style = {};
    style.kind = SpecOpKind::NullaryStyle;
    style.name = StrL("flex");
    utassert(!arena.PushOp(child, style, &error));
    utassert(error.kind == SpecErrorKind::AlreadyParented);

    SpecId detached = arena.Push(Kind(ComponentKind::Div));
    utassert(arena.Claim(detached));
    utassert(arena.PushOp(detached, style));
    utassert(!arena.Attach(parent, detached, &error));
    utassert(error.kind == SpecErrorKind::Claimed);
    utassert(!arena.Claim(detached, &error));
    utassert(error.kind == SpecErrorKind::Claimed);
    utassert(!arena.Attach(parent, parent, &error));
    utassert(error.kind == SpecErrorKind::SelfParent);

    Component view = Kind(ComponentKind::ChildView);
    view.handle = 42;
    SpecId mounted = 0;
    utassert(arena.PushChildView(view, &mounted));
    utassert(!arena.PushChildView(view, nullptr, &error));
    utassert(error.kind == SpecErrorKind::DuplicateChildView);
    utassert(arena.ClaimVirtualItems(8, 10));
    utassert(!arena.ClaimVirtualItems(3, 10));

    SpecId expired = parent;
    arena.Reset();
    utassert(arena.IsEmpty());
    utassert(!arena.PushOp(expired, style, &error));
    utassert(error.kind == SpecErrorKind::Expired);
}

static SpecId DepthChain(SpecArena* arena, int levels) {
    SpecId node = arena->Push(Kind(ComponentKind::Div));
    for (int i = 1; i < levels; i++) {
        SpecId parent = arena->Push(Kind(ComponentKind::Div));
        utassert(arena->Attach(parent, node));
        node = parent;
    }
    return node;
}

// spec.rs tests added with the description depth bound, and depth.rs's
// child-chain script: the call that would pass 64 levels throws, and the
// refused call records nothing.
static void SpecDescriptionDepthIsBounded() {
    {
        SpecArena arena;
        SpecId deep = DepthChain(&arena, SpecArena::kMaxDescriptionDepth);
        SpecId holder = arena.Push(Kind(ComponentKind::Collapsible));
        SpecError error = {};
        utassert(!arena.FillSlot(holder, StrL("content"), deep, &error));
        utassert(error.kind == SpecErrorKind::TooDeep);
        utassert(arena.Node(holder)->ops.len == 0);
        utassert(arena.Height(holder) == 1);
        utassert(arena.Holder(deep) == SpecArena::kNoHolder);
        utassert(arena.CanClaim(deep));
        Arena* messages = ArenaNew();
        Str text = SpecErrorMessage(messages, error);
        utassert(StrContains(text, StrL("more than 64 levels")));
        ArenaDelete(messages);
    }
    {
        SpecArena arena;
        SpecId root = arena.Push(Kind(ComponentKind::Collapsible));
        SpecId tip = root;
        for (int i = 1; i < SpecArena::kMaxDescriptionDepth; i++) {
            SpecId next = arena.Push(Kind(ComponentKind::Collapsible));
            utassert(arena.FillSlot(tip, StrL("content"), next));
            tip = next;
        }
        SpecId leaf = arena.Push(Kind(ComponentKind::Div));
        SpecError error = {};
        utassert(!arena.Attach(tip, leaf, &error));
        utassert(error.kind == SpecErrorKind::TooDeep);
        utassert(arena.Height(root) == SpecArena::kMaxDescriptionDepth);
    }
    {
        SpecArena arena;
        SpecId root = arena.Push(Kind(ComponentKind::Div));
        SpecId tall = DepthChain(&arena, 4);
        utassert(arena.Attach(root, tall));
        SpecId slot = arena.Push(Kind(ComponentKind::Collapsible));
        utassert(arena.FillSlot(root, StrL("content"), slot));
        SpecId content = arena.Push(Kind(ComponentKind::Div));
        utassert(arena.FillSlot(slot, StrL("content"), content));
        utassert(arena.Height(slot) == 2);
        utassert(arena.Height(root) == 5);
    }
    {
        SpecArena arena;
        SpecId outer = arena.Push(Kind(ComponentKind::Collapsible));
        SpecId inner = arena.Push(Kind(ComponentKind::Div));
        utassert(arena.FillSlot(outer, StrL("content"), inner));
        SpecError error = {};
        utassert(!arena.Attach(inner, outer, &error));
        utassert(error.kind == SpecErrorKind::Cycle);
        utassert(!arena.FillSlot(outer, StrL("content"), outer, &error));
        utassert(error.kind == SpecErrorKind::Cycle);
    }
    {
        SpecArena* source = new SpecArena();
        SpecId root = DepthChain(source, 3);
        Template* tmpl = new Template();
        tmpl->arena = source;
        tmpl->root = root;
        SpecArena arena;
        SpecId before = arena.Push(Kind(ComponentKind::Div));
        SpecId grafted = arena.Graft(*tmpl);
        utassert(arena.Height(grafted) == 3);
        utassert(arena.Holder(grafted) == SpecArena::kNoHolder);
        const SpecNode* node = arena.Node(grafted);
        utassert(node && len(node->children) >= 1);
        utassert(arena.Holder(node->children[0]) == grafted);
        utassert(arena.Attach(before, grafted));
        utassert(arena.Height(before) == 4);
        delete tmpl;
    }

    App app;
    Window window;
    window.app = &app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    ViewType* type =
        runtime
            ? runtime->LoadSource(
                  StrL("depth.js"),
                  StrL("import { View, div } from 'gpui';\n"
                       "export default class Deep extends View { render() {\n"
                       "  let node = div();\n"
                       "  let levels = 1;\n"
                       "  try {\n"
                       "    for (let i = 0; i < 100000; i++) {\n"
                       "      node = div().child(node);\n"
                       "      levels += 1;\n"
                       "    }\n"
                       "    return div().child('never');\n"
                       "  } catch (error) {\n"
                       "    return div().child(String(levels) + '|' + "
                       "error.message);\n"
                       "  }\n"
                       "} }\n"),
                  &error)
            : nullptr;
    ViewObject* object =
        type && runtime
            ? runtime->Instantiate(type, &window, &app, nullptr, &error)
            : nullptr;
    Arena* output = ArenaNew();
    Str spec = object && runtime
                   ? runtime->RenderToSpec(output, object, &window, &app, {},
                                           nullptr, &error)
                   : Str{};
    utassert(!error.IsSet());
    utassert(StrContains(spec, StrL("64|")));
    utassert(StrContains(spec, StrL("more than 64 levels")));
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    ArenaDelete(output);
    AppGlobalClear(&app);
}

static void SpecsAndSnapshotsDumpWithoutEnteringTheVm() {
    SpecArena* specs = new SpecArena();
    SpecId root = specs->Push(Kind(ComponentKind::VFlex));
    SpecOp flex = {};
    flex.kind = SpecOpKind::NullaryStyle;
    flex.name = StrL("flex");
    utassert(specs->PushOp(root, flex));
    SpecId label = specs->Push(Kind(ComponentKind::Text, StrL("Save")));
    utassert(specs->Attach(root, label));
    SpecId collapsible = specs->Push(Kind(ComponentKind::Collapsible));
    SpecId body = specs->Push(Kind(ComponentKind::Text, StrL("body")));
    utassert(specs->Claim(body));
    SpecOp slot = {};
    slot.kind = SpecOpKind::Slot;
    slot.name = StrL("content");
    slot.node = body;
    utassert(specs->PushOp(collapsible, slot));
    utassert(specs->Attach(root, collapsible));

    struct LeaseState {
        int refs = 0;
        int retired = 0;
        uint64_t generation = 0;
    } lease;
    SnapshotRuntimeLease runtime = {};
    runtime.state = &lease;
    runtime.retain = [](void* state) { ((LeaseState*)state)->refs++; };
    runtime.release = [](void* state) { ((LeaseState*)state)->refs--; };
    runtime.retireCallbacks = [](void* state, uint64_t generation) {
        LeaseState* lease = (LeaseState*)state;
        lease->retired++;
        lease->generation = generation;
    };
    RenderSnapshot* snapshot = new RenderSnapshot(77, root, specs, runtime);
    utassert(snapshot->Len() == 4 && !snapshot->IsEmpty());
    utassert(lease.refs == 1 && lease.retired == 0);
    Arena* output = ArenaNew();
    Str tree = snapshot->DebugTree(output);
    utassert(StrEq(tree, StrL("v_flex .flex\n"
                              "  text \"Save\"\n"
                              "  Collapsible\n"
                              "    @content\n"
                              "      text \"body\"\n")));
    ArenaDelete(output);
    delete snapshot;
    utassert(lease.refs == 0 && lease.retired == 1);
    utassert(lease.generation == 77);
}

static void ThemeTokenNamesAndValuesComeFromTheTheme() {
    utassert(SeqStrCount(ThemeColorTokenNames()) == 17);
    utassert(SeqStrCount(ThemeSpacingTokenNames()) == 7);
    utassert(SeqStrCount(ThemeRadiusTokenNames()) == 6);
    App app;
    component::Init(&app);
    ThemeTokensSync(&app);
    float value = -1;
    utassert(ThemeTokenSpacing(StrL("md"), &value));
    utassert(value >= 0);
    utassert(!ThemeTokenSpacing(StrL("middle"), &value));
    Hsla color = {};
    utassert(ThemeTokenColor(StrL("background"), &color));
    utassert(!ThemeTokenColor(StrL("not_a_token"), &color));
    AppGlobalClear(&app);
}

static void RenderContextExposesFrozenGenerationBoundTheme() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    ViewType* type =
        runtime
            ? runtime->LoadSource(
                  StrL("context-theme.js"),
                  StrL("import { div, View } from 'gpui-kit'; export default "
                       "class Themed extends View { render(cx) { const "
                       "theme = cx.theme(); if (!Object.isFrozen(theme) || "
                       "!Object.isFrozen(theme.colors) || "
                       "!Object.isFrozen(theme.spacing) || "
                       "!Object.isFrozen(theme.radius)) throw new "
                       "Error('theme snapshot must be deeply frozen'); if "
                       "(this.savedTheme) this.savedTheme(); else "
                       "this.savedTheme = cx.theme; return "
                       "div().text_color(theme.foreground).bg(theme.colors."
                       "surface).p(theme.spacing.md).rounded(theme.radius."
                       "md).child('semantic'); } }"),
                  &error)
            : nullptr;
    ViewObject* object =
        type && runtime
            ? runtime->Instantiate(type, &window, &app, nullptr, &error)
            : nullptr;
    Arena* output = ArenaNew();
    Str first = object && runtime
                    ? runtime->RenderToSpec(output, object, &window, &app, {},
                                            nullptr, &error)
                    : Str{};
    utassert(!error.IsSet() && StrContains(first, StrL(".text_color(\"#")) &&
             StrContains(first, StrL(".p(12)")));
    output->Reset();
    Str second = object && runtime
                     ? runtime->RenderToSpec(output, object, &window, &app, {},
                                             nullptr, &error)
                     : Str{};
    (void)second;
    utassert(StrContains(error.message, StrL("cx is no longer valid")));
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    ArenaDelete(output);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static void ScriptThemesAndOpenUrlsFollowHostScopeRules() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    ViewType* type =
        runtime
            ? runtime->LoadSource(
                  StrL("set-theme.js"),
                  StrL(
                      "import { div, View } from 'gpui'; import { set_theme } "
                      "from 'gpui-base';\n"
                      "const colors = { background:'#010203', "
                      "foreground:'#fafafa', surface:'#111111', "
                      "surface_foreground:'#f0f0f0', primary:'#222222', "
                      "primary_foreground:'#eeeeee', secondary:'#333333', "
                      "secondary_foreground:'#dddddd', muted:'#444444', "
                      "muted_foreground:'#cccccc', accent:'#555555', "
                      "accent_foreground:'#bbbbbb', destructive:'#666666', "
                      "destructive_foreground:'#aaaaaa', border:'#777777', "
                      "input:'#888888', ring:'#999999' };\n"
                      "export default class Themed extends View {\n"
                      "  init() { set_theme({ appearance:'dark', tokens:{ "
                      "colors, "
                      "spacing:{xxs:1,xs:2,sm:3,md:13,lg:21,xl:34,xxl:55}, "
                      "radius:{none:0,sm:2,md:9,lg:12,xl:18,full:999} } }); }\n"
                      "  render(cx) { const t = cx.theme(); if (t.appearance "
                      "!== 'dark' || t.background !== '#010203' || "
                      "t.spacing.md !== 13 || t.radius.md !== 9) throw new "
                      "Error('installed theme was not returned'); return "
                      "div().p(t.spacing.md).rounded(t.radius.md); }\n"
                      "}"),
                  &error)
            : nullptr;
    ViewObject* object =
        type && runtime
            ? runtime->Instantiate(type, &window, &app, nullptr, &error)
            : nullptr;
    const BaseTheme* theme = BaseThemeGlobal(&app);
    utassert(!error.IsSet() && theme &&
             theme->appearance == BaseThemeAppearance::Dark &&
             theme->tokens.spacing.md == 13 && theme->tokens.radius.md == 9 &&
             theme->tokens.colors.background.r == 1 &&
             theme->tokens.colors.background.g == 2 &&
             theme->tokens.colors.background.b == 3);
    Arena* output = ArenaNew();
    Str spec = object && runtime
                   ? runtime->RenderToSpec(output, object, &window, &app, {},
                                           nullptr, &error)
                   : Str{};
    utassert(!error.IsSet() && StrContains(spec, StrL(".p(13)")) &&
             StrContains(spec, StrL(".rounded(9)")));
    ViewObjectRelease(object);
    ViewTypeRelease(type);

    type =
        runtime
            ? runtime->LoadSource(
                  StrL("theme-in-render.js"),
                  StrL(
                      "import { div, View } from 'gpui'; import { set_theme } "
                      "from 'gpui-base'; export default class BadTheme extends "
                      "View { render() { set_theme({}); return div(); } }"),
                  &error)
            : nullptr;
    object = type && runtime
                 ? runtime->Instantiate(type, &window, &app, nullptr, &error)
                 : nullptr;
    output->Reset();
    if (object && runtime) {
        runtime
            ->RenderToSpec(output, object, &window, &app, {}, nullptr, &error);
    }
    utassert(
        StrContains(error.message, StrL("cannot run during render or layout")));
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    ShellErrorClear(&error);

    type = runtime
               ? runtime->LoadSource(
                     StrL("bad-url.js"),
                     StrL("import { div, View } from 'gpui'; export default "
                          "class BadUrl extends View { render(cx) { "
                          "cx.open_url('file:///tmp/no'); return div(); } }"),
                     &error)
               : nullptr;
    object = type && runtime
                 ? runtime->Instantiate(type, &window, &app, nullptr, &error)
                 : nullptr;
    output->Reset();
    if (object && runtime) {
        runtime
            ->RenderToSpec(output, object, &window, &app, {}, nullptr, &error);
    }
    utassert(StrContains(error.message, StrL("absolute HTTP(S) URL")));
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    ShellErrorClear(&error);

    const char* refusedHrefs[] = {
        "file:///etc/passwd", "javascript:alert(1)",
        "smb://server/share", "docs/intro.html",
        "https://",           "/relative",
    };
    for (const char* url : refusedHrefs) {
        ShellErrorClear(&error);
        TempStr source = fmt(
            "import { View } from 'gpui'; import { Link } from 'gpui-base'; "
            "export default class BadHref extends View { render() { return "
            "Link.new('bad').href('%s'); } }",
            Str(url));
        type = runtime
                   ? runtime->LoadSource(StrL("bad-href.js"), source, &error)
                   : nullptr;
        object = type && runtime ? runtime->Instantiate(type, &window, &app,
                                                        nullptr, &error)
                                 : nullptr;
        output->Reset();
        if (object && runtime) {
            runtime->RenderToSpec(output, object, &window, &app, {}, nullptr,
                                  &error);
        }
        utassert(StrContains(
            error.message,
            StrL("Link.href(url) expects an absolute HTTP(S) URL")));
        ViewObjectRelease(object);
        ViewTypeRelease(type);
    }
    ShellErrorClear(&error);
    type = runtime
               ? runtime->LoadSource(
                     StrL("good-href.js"),
                     StrL("import { View } from 'gpui'; import { Link } from "
                          "'gpui-base'; export default class GoodHref extends "
                          "View { render() { return "
                          "Link.new('notes').href('https://gpui-kit.com/"
                          "docs'); } }"),
                     &error)
               : nullptr;
    object = type && runtime
                 ? runtime->Instantiate(type, &window, &app, nullptr, &error)
                 : nullptr;
    output->Reset();
    if (object && runtime) {
        runtime
            ->RenderToSpec(output, object, &window, &app, {}, nullptr, &error);
    }
    utassert(!error.IsSet());
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    ArenaDelete(output);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static shell::CallbackId FirstCallback(const RenderSnapshot* snapshot) {
    if (!snapshot || !snapshot->Specs()) return UINT64_MAX;
    const SpecNode* root = snapshot->Specs()->Node(snapshot->Root());
    if (!root) return UINT64_MAX;
    for (SpecId childId : root->children) {
        const SpecNode* child = snapshot->Specs()->Node(childId);
        if (!child) continue;
        for (const SpecOp& op : child->ops) {
            if (op.kind == SpecOpKind::Callback) return op.callback;
        }
    }
    return UINT64_MAX;
}

static void RuntimeLoadsRendersAndRetiresCallbacks() {
    App app;
    Window window;
    window.app = &app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr && !error.IsSet());
    if (!runtime) return;

    Str source = StrL(
        "import { View } from 'gpui';\n"
        "import { v_flex, Button } from 'gpui-base';\n"
        "export default class Main extends View {\n"
        "  render(cx) {\n"
        "    return v_flex().id('root').p(12).items_center()\n"
        "      .child('hello')\n"
        "      .child(Button.new('save')\n"
        "        .on_click((event) => { globalThis.shellClicks = "
        "event.click_count; })\n"
        "        .child('Save'));\n"
        "  }\n"
        "}\n");
    ViewType* type = runtime
                         ->LoadSource(StrL("runtime-test.js"), source, &error);
    utassert(type != nullptr && !error.IsSet());
    ViewObject* object =
        type ? runtime->Instantiate(type, &window, &app, nullptr, &error)
             : nullptr;
    utassert(object != nullptr && !error.IsSet());
    RenderSnapshot* snapshot =
        object
            ? runtime->BuildSnapshot(object, &window, &app, {}, nullptr, &error)
            : nullptr;
    utassert(snapshot != nullptr && !error.IsSet());
    if (snapshot) {
        Arena* arena = ArenaNew();
        Str tree = snapshot->DebugTree(arena);
        utassert(StrEq(tree, StrL("v_flex :id(\"root\") .p(12) .items_center\n"
                                  "  text \"hello\"\n"
                                  "  Button \"save\" :on_click(fn)\n"
                                  "    text \"Save\"\n")));
        ArenaDelete(arena);
        utassert(runtime->LiveCallbacks() == 1);
        shell::CallbackId callback = FirstCallback(snapshot);
        utassert(callback != UINT64_MAX);
        if (callback != UINT64_MAX) {
            ClickEvent event = {};
            event.clickCount = 3;
            runtime->DispatchClick(callback, event, &window, &app);
            utassert(runtime
                         ->Eval(StrL("if (globalThis.shellClicks !== 3) throw "
                                     "new Error('callback did not run')"),
                                StrL("callback-check.js"), &error));
            utassert(!error.IsSet());
        }
        delete snapshot;
        utassert(runtime->LiveCallbacks() == 0);
    }

    ViewObjectRelease(object);
    ViewTypeRelease(type);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static void RuntimeAbortsFailedSnapshotTransactions() {
    App app;
    Window window;
    window.app = &app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (!runtime) return;
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "export default class Main extends View {\n"
        "  render(cx) {\n"
        "    const child = div();\n"
        "    return div().on_click(() => {}).child(child).child(child);\n"
        "  }\n"
        "}\n");
    ViewType* type = runtime
                         ->LoadSource(StrL("failed-render.js"), source, &error);
    ViewObject* object =
        type ? runtime->Instantiate(type, &window, &app, nullptr, &error)
             : nullptr;
    RenderSnapshot* snapshot =
        object
            ? runtime->BuildSnapshot(object, &window, &app, {}, nullptr, &error)
            : nullptr;
    utassert(snapshot == nullptr);
    utassert(error.IsSet());
    utassert(StrFind(error.message, StrL("already added to a parent")) >= 0);
    utassert(StrFind(error.message, StrL("failed-render.js")) >= 0);
    utassert(runtime->LiveCallbacks() == 0);
    delete snapshot;
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static bool WriteTestModule(const char* name, const char* source) {
    FILE* file = fopen(name, "wb");
    if (!file) return false;
    size_t len = strlen(source);
    bool ok = fwrite(source, 1, len, file) == len;
    fclose(file);
    return ok;
}

// runtime.rs
// callback_arena_generation_index_skips_empty_commits_and_stays_in_sync_with_retain.
static void CallbackArenaRetiresOnlyIndexedGenerations() {
    App app;
    Window window;
    window.app = &app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr && !error.IsSet());
    if (!runtime) return;

    Str source = StrL(
        "import { View, div } from 'gpui'; "
        "export default class Main extends View { render() { "
        "  const root = div(); "
        "  for (let i = 0; i < (globalThis.handlerCount || 0); ++i) "
        "    root.child(div().on_click(() => { globalThis.lastSlot = i; })); "
        "  return root; "
        "} }");
    Str filename = StrL("shell_callback_generation_owner.js");
    FILE* file = PlatFileOpen(filename, "wb");
    utassert(file != nullptr);
    bool written = false;
    if (file) {
        size_t size = (size_t)len(source);
        written = fwrite(source.s, 1, size, file) == size;
        utassert(fclose(file) == 0 && written);
        if (!written) PlatFileRemove(filename);
    }
    ViewType* ownedType =
        written ? runtime->LoadApp(StrL("."), filename, &error) : nullptr;
    ViewType* otherType =
        runtime->LoadSource(StrL("callback-index-other.js"), source, &error);
    ViewObject* owned = ownedType ? runtime->Instantiate(ownedType, &window,
                                                         &app, nullptr, &error)
                                  : nullptr;
    ViewObject* other = otherType ? runtime->Instantiate(otherType, &window,
                                                         &app, nullptr, &error)
                                  : nullptr;
    utassert(owned && other && !error.IsSet());
    if (owned && other) {
        auto build = [&](ViewObject* object) {
            return runtime
                ->BuildSnapshot(object, &window, &app, {}, nullptr, &error);
        };
        RenderSnapshot* empty = build(other);
        utassert(empty && runtime->LiveCallbacks() == 0 &&
                 runtime->LiveCallbackGenerations() == 0);
        utassert(runtime
                     ->Eval(StrL("globalThis.handlerCount = 2"), {}, &error));
        RenderSnapshot* first = build(owned);
        utassert(runtime
                     ->Eval(StrL("globalThis.handlerCount = 1"), {}, &error));
        RenderSnapshot* second = build(other);
        utassert(first && second && runtime->LiveCallbacks() == 3 &&
                 runtime->LiveCallbackGenerations() == 2);
        if (first && second) {
            shell::CallbackId retired = FirstCallback(first);
            shell::CallbackId live = FirstCallback(second);
            runtime->ReleaseApplicationState(owned);
            utassert(runtime->LiveCallbacks() == 1 &&
                     runtime->LiveCallbackGenerations() == 1);
            delete first;
            first = nullptr;
            utassert(runtime->LiveCallbacks() == 1 &&
                     runtime->LiveCallbackGenerations() == 1);
            ClickEvent event = {};
            runtime->DispatchClick(retired, event, &window, &app);
            utassert(runtime->Eval(
                StrL("if ('lastSlot' in globalThis) throw 'stale'"), {},
                &error));
            runtime->DispatchClick(live, event, &window, &app);
            utassert(runtime->Eval(StrL("if (lastSlot !== 0) throw 'missing'"),
                                   {}, &error));
        }
        delete first;
        delete empty;
        delete second;
        utassert(runtime->LiveCallbacks() == 0 &&
                 runtime->LiveCallbackGenerations() == 0);
        // Keep enough generations alive to grow both indices. Removing
        // alternate snapshots leaves their neighbors callable.
        RenderSnapshot* retained[24] = {};
        for (auto& snapshot : retained) snapshot = build(other);
        for (int i = 0; i < dimofi(retained); i += 2) {
            delete retained[i];
            retained[i] = nullptr;
        }
        utassert(runtime->LiveCallbacks() == 12 &&
                 runtime->LiveCallbackGenerations() == 12);
        for (auto* snapshot : retained) {
            if (!snapshot) continue;
            utassert(runtime
                         ->Eval(StrL("globalThis.lastSlot = -1"), {}, &error));
            runtime->DispatchClick(FirstCallback(snapshot), ClickEvent{},
                                   &window, &app);
            utassert(runtime->Eval(StrL("if (lastSlot !== 0) throw 'missing'"),
                                   {}, &error));
            delete snapshot;
        }
        utassert(runtime->LiveCallbacks() == 0 &&
                 runtime->LiveCallbackGenerations() == 0);
    }
    ViewObjectRelease(other);
    ViewObjectRelease(owned);
    ViewTypeRelease(otherType);
    ViewTypeRelease(ownedType);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
    if (written) PlatFileRemove(filename);
}

static void ShellSourceWatchReloadsAtomically() {
    const char* mainName = "shell_watch_main.js";
    const char* notesName = "shell_watch_notes.md";
    remove(mainName);
    remove(notesName);
    utassert(WriteTestModule(
        mainName,
        "import { View, div } from 'gpui'; export default class Main extends "
        "View { render() { return div().child('old'); } }\n"));

    SourceWatcher watcher;
    ShellError error = {};
    utassert(watcher.Init(StrL("."), &error, 0));
    utassert(!error.IsSet());
    utassert(WriteTestModule(notesName, "not source\n"));
    bool changed = true;
    utassert(watcher.PollAt(1, &changed, &error));
    utassert(!changed);
    utassert(WriteTestModule(
        mainName,
        "import { View, div } from 'gpui'; export default class Main extends "
        "View { render() { return div().child('old but changed'); } }\n"));
    utassert(watcher.PollAt(2, &changed, &error));
    utassert(changed);
    utassert(watcher.PollAt(3, &changed, &error));
    utassert(!changed);

    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    ViewType* type =
        runtime ? runtime->LoadApp(StrL("."), Str(mainName), &error) : nullptr;
    Entity<ScriptView> entity =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    El* initial = entity.IsValid()
                      ? EntityRender(&app, &window, frame, entity.id)
                      : nullptr;
    utassert(initial != nullptr);
    ScriptView* view = entity.Get(&app);
    Arena* text = ArenaNew();
    utassert(view && view->snapshot);
    utassert(
        StrFind(view->snapshot->DebugTree(text), StrL("old but changed")) >= 0);

    utassert(WriteTestModule(mainName, "export default class { render( {\n"));
    Ctx cx = {&app, &window, frame, entity.id};
    utassert(!ScriptView::Reload(view, &cx, StrL("."), Str(mainName), &error));
    utassert(error.IsSet());
    utassert(view->snapshot != nullptr);
    text->Reset();
    utassert(
        StrFind(view->snapshot->DebugTree(text), StrL("old but changed")) >= 0);

    utassert(WriteTestModule(
        mainName,
        "import { View, div } from 'gpui'; export default class Main extends "
        "View { render() { return div().child('new live view'); } }\n"));
    utassert(ScriptView::Reload(view, &cx, StrL("."), Str(mainName), &error));
    utassert(!error.IsSet());
    frame->Reset();
    utassert(EntityRender(&app, &window, frame, entity.id) != nullptr);
    text->Reset();
    utassert(StrFind(view->snapshot->DebugTree(text), StrL("new live view")) >=
             0);

    EntityDrop(&app, entity.id);
    if (runtime) runtime->Release();
    ArenaDelete(text);
    ArenaDelete(frame);
    ShellErrorClear(&error);
    AppGlobalClear(&app);
    remove(mainName);
    remove(notesName);
}

static void HostIncrement(HostCall* call) {
    double value = 0;
    if (!call || !call->arguments ||
        !call->arguments->Number(0, &value, &call->error))
        return;
    call->result.SetNumber(value + 1);
}

static void HostEcho(HostCall* call) {
    const HostValue* value = nullptr;
    if (!call || !call->arguments ||
        !call->arguments->Value(0, &value, &call->error))
        return;
    if (!call->result.CopyFrom(*value))
        call->error.Set(StrL("copying the host value failed"));
}

static void HostDouble(HostCall* call) {
    double value = 0;
    if (!call || !call->arguments ||
        !call->arguments->Number(0, &value, &call->error))
        return;
    call->result.SetNumber(value * 2);
}

static void HostZero(HostCall* call) {
    call->result.SetNumber(call->arguments ? call->arguments->Len() : -1);
}

static bool ShellFixtureFs(FsOperation operation, Str root, Str relative,
                           Str input = {}, bool recursive = false);

static void ShellHostModulesBridgePlainDataAndPromises() {
    ShellClearExportedModules();
    HostError hostError;
    HostModule* reserved = HostModule::New(StrL("path"));
    utassert(!ShellExportModule(reserved, &hostError));
    utassert(hostError.IsSet());
    hostError.Clear();
    reserved->Release();

    HostModule* mismatched =
        HostModule::New(StrL("bad-types"))
            ->Function(StrL("actual"), MkFunc1Void(HostIncrement))
            ->Declarations(StrL("export function declared(): number;"));
    utassert(!ShellExportModule(mismatched, &hostError));
    utassert(StrFind(hostError.message, StrL("actual")) >= 0);
    utassert(StrFind(hostError.message, StrL("declared")) >= 0);
    hostError.Clear();
    mismatched->Release();

    HostModule* module =
        HostModule::New(StrL("calculator"))
            ->Function(StrL("increment"), MkFunc1Void(HostIncrement))
            ->Function(StrL("echo"), MkFunc1Void(HostEcho))
            ->Function(StrL("zero"), MkFunc1Void(HostZero))
            ->AsyncFunction(StrL("double"), MkFunc1Void(HostDouble))
            ->Declarations(StrL(
                "export function increment(value: number): number;\n"
                "export function echo(value: unknown): unknown;\n"
                "export function zero(): number;\n"
                "export function double(value: number): Promise<number>;\n"));
    utassert(ShellExportModule(module, &hostError));
    utassert(!hostError.IsSet());
    module->Release();

    App app;
    Window window;
    window.app = &app;
    VecAppend(app.windows, &window);
    component::Init(&app);
    ExecInit();
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "import { increment, echo, double, zero } from 'calculator';\n"
        "globalThis.hostAsync = 'pending';\n"
        "globalThis.hostSync = JSON.stringify(echo({answer:[increment(41), "
        "true, 'ok', zero()]}));\n"
        "export default class Main extends View {\n"
        "  init(props, cx) { cx.spawn(async cx => { hostAsync = String(await "
        "double(21)); cx.notify(); }); }\n"
        "  render(cx) { let live; try { live = increment(1); } catch (e) { "
        "live = 'refused:' + e.message; } return div().child(hostSync + '|' + "
        "hostAsync + '|' + live); }\n"
        "}\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("host-module.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    window.frameArena = frame;
    utassert(view.IsValid() &&
             EntityRender(&app, &window, frame, view.id) != nullptr);
    utassert(!error.IsSet());
    utassert(runtime &&
             runtime->Eval(
                 StrL("if (hostSync !== '{\"answer\":[42,true,\"ok\",0]}') "
                      "throw new Error(hostSync)"),
                 StrL("host-sync-check.js"), &error));
    utassert(ShellSettle(runtime, 5000));
    utassert(runtime &&
             runtime->Eval(
                 StrL("if (hostAsync !== '42') throw new Error(hostAsync)"),
                 StrL("host-async-check.js"), &error));

    ShellClearExportedModules();
    ScriptView* live = view.Get(&app);
    Ctx cx = {&app, &window, frame, view.id};
    ScriptView::Refresh(live, &cx);
    frame->Reset();
    utassert(EntityRender(&app, &window, frame, view.id) != nullptr);
    Arena* text = ArenaNew();
    utassert(live && live->snapshot &&
             StrFind(live->snapshot->DebugTree(text), StrL("refused:")) >= 0);
    utassert(
        StrFind(live->snapshot->DebugTree(text), StrL("registered none")) >= 0);

    EntityDrop(&app, view.id);
    app.windows.len = 0;
    ArenaDelete(text);
    ArenaDelete(frame);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
    ShellClearExportedModules();
}

static void ShellTypeDeclarationsMatchRuntimeAndRefreshImportDirectories() {
    HostModules* modules = HostModulesNew();
    HostModule* workspace =
        HostModule::New(StrL("workspace"))
            ->Function(StrL("open"), MkFunc1Void(HostEcho))
            ->AsyncFunction(StrL("search"), MkFunc1Void(HostEcho));
    utassert(HostModulesInsert(modules, workspace));
    workspace->Release();

    StrBuilder declarations;
    ShellTypeDeclarations(&declarations, modules);
    Str text = declarations.TakeStr();
    utassert(len(text) > 600000);
    utassert(StrContains(text, StrL("declare module \"gpui-kit\"")) &&
             StrContains(text, StrL("declare module \"gpui\"")) &&
             StrContains(text, StrL("export const Link: ComponentType;")) &&
             StrContains(text, StrL("declare module \"gpui-base\"")) &&
             StrContains(text, StrL("declare module \"gpui-shell\"")) &&
             StrContains(text, StrL("declare module \"gpui-fps\"")));
    utassert(StrContains(text, StrL("export interface LoopPolicy {")));
    utassert(StrContains(
        text, StrL("loop<Self extends Element>(this: Self, property: "
                   "import(\"gpui-shell\").MotionProperty, policy: "
                   "import(\"gpui-shell\").LoopPolicy): Self;")));
    utassert(
        StrContains(text, StrL("declare module \"workspace\"")) &&
        StrContains(
            text,
            StrL("export function open(...args: HostValue[]): HostValue;")) &&
        StrContains(text, StrL("export function search(...args: HostValue[]): "
                               "Promise<HostValue>;")));

#if GPUI_OS_WASM
    // Browsers have no writable application directory to refresh. The
    // declarations themselves are still generated and checked above.
    StrFree(text);
    HostModulesRelease(modules);
    return;
#endif

    const char* rootName = "shell_types_test_root";
    remove("shell_types_test_root/gpui-kit.d.ts");
    remove("shell_types_test_root/jsconfig.json");
    remove("shell_types_test_root/nested/gpui-kit.d.ts");
    remove("shell_types_test_root/nested/main.js");
#if GPUI_OS_WINDOWS
    RemoveDirectoryA("shell_types_test_root/nested");
    RemoveDirectoryA(rootName);
#else
    rmdir("shell_types_test_root/nested");
    rmdir(rootName);
#endif
    utassert(ShellFixtureFs(FsOperation::MakeDirectory, Str(rootName),
                            StrL("nested"), {}, true));
    utassert(ShellFixtureFs(FsOperation::Write, Str(rootName),
                            StrL("nested/main.js"),
                            StrL("import { fps_monitor } from 'gpui-fps'; "
                                 "export default fps_monitor();")));

    ShellError error = {};
    int written = 0;
    utassert(
        ShellWriteTypeDeclarations(Str(rootName), modules, &written, &error));
    // ad216356: the root also gets a jsconfig.json, scaffolded once, so an
    // inferred moduleResolution cannot land on the one that never looks in
    // node_modules and the browser's default `lib` cannot collide with
    // gpui-kit.d.ts.
    utassert(!error.IsSet() && written == 3);
    FsResult result;
    Str fsError;
    utassert(FsRun(FsOperation::Read, Str(rootName), StrL("gpui-kit.d.ts"), {},
                   false, &result, &fsError));
    utassert(StrEq(result.bytes, text));
    result.Free();
    utassert(FsRun(FsOperation::Read, Str(rootName),
                   StrL("nested/gpui-kit.d.ts"), {}, false, &result, &fsError));
    utassert(StrEq(result.bytes, text));
    result.Free();
    written = -1;
    utassert(
        ShellWriteTypeDeclarations(Str(rootName), modules, &written, &error));
    utassert(written == 0);
    StrFree(fsError);
    ShellErrorClear(&error);

    utassert(ShellFixtureFs(FsOperation::RemoveFile, Str(rootName),
                            StrL("nested/gpui-kit.d.ts")));
    utassert(ShellFixtureFs(FsOperation::RemoveFile, Str(rootName),
                            StrL("nested/main.js")));
    utassert(ShellFixtureFs(FsOperation::RemoveFile, Str(rootName),
                            StrL("gpui-kit.d.ts")));
    // `an_existing_editor_configuration_is_never_replaced`: the scaffold is
    // written once and then belongs to whoever opens it.
    utassert(FsRun(FsOperation::Read, Str(rootName), StrL("jsconfig.json"), {},
                   false, &result, &fsError));
    utassert(
        StrContains(result.bytes, StrL("\"moduleResolution\": \"bundler\"")) &&
        StrContains(result.bytes, StrL("\"strictNullChecks\": false")));
    result.Free();
    utassert(ShellFixtureFs(FsOperation::Write, Str(rootName),
                            StrL("jsconfig.json"), StrL("{}")));
    written = -1;
    utassert(
        ShellWriteTypeDeclarations(Str(rootName), modules, &written, &error) &&
        written == 1);
    utassert(FsRun(FsOperation::Read, Str(rootName), StrL("jsconfig.json"), {},
                   false, &result, &fsError));
    utassert(StrEq(result.bytes, StrL("{}")));
    result.Free();
    utassert(ShellFixtureFs(FsOperation::RemoveFile, Str(rootName),
                            StrL("gpui-kit.d.ts")));
    utassert(ShellFixtureFs(FsOperation::RemoveFile, Str(rootName),
                            StrL("jsconfig.json")));
    utassert(ShellFixtureFs(FsOperation::RemoveDirectory, Str(rootName),
                            StrL("nested")));
#if GPUI_OS_WINDOWS
    utassert(RemoveDirectoryA(rootName) != 0);
#else
    utassert(rmdir(rootName) == 0);
#endif
    StrFree(text);
    HostModulesRelease(modules);
}

static void RuntimeLoadsOnlyModulesInsideTheApplicationRoot() {
#if GPUI_OS_WASM
    // LoadApp is a hosted filesystem entry point. Browser scripts enter
    // through LoadSource instead, which the surrounding runtime tests cover.
    return;
#endif
    const char* depName = "shell_runtime_dep.js";
    const char* mainName = "shell_runtime_main.js";
    const char* badName = "shell_runtime_bad.js";
    const char* outsideName = "../shell_runtime_outside.js";
    utassert(
        WriteTestModule(depName, "export const label = 'from dependency';\n"));
    utassert(WriteTestModule(mainName,
                             "import { View, div } from 'gpui';\n"
                             "import { label } from './shell_runtime_dep.js';\n"
                             "export default class Main extends View { "
                             "render(cx) { return div().child(label); } }\n"));
    utassert(WriteTestModule(outsideName, "export const escaped = true;\n"));
    utassert(WriteTestModule(
        badName,
        "import { View, div } from 'gpui';\n"
        "import { escaped } from '../shell_runtime_outside.js';\n"
        "export default class Main extends View { render(cx) { return div(); } "
        "}\n"));

    App app;
    Window window;
    window.app = &app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    ViewType* type =
        runtime ? runtime->LoadApp(StrL("."), Str(mainName), &error) : nullptr;
    utassert(type != nullptr && !error.IsSet());
    ViewObject* object =
        type ? runtime->Instantiate(type, &window, &app, nullptr, &error)
             : nullptr;
    Arena* arena = ArenaNew();
    Str tree = object ? runtime->RenderToSpec(arena, object, &window, &app, {},
                                              nullptr, &error)
                      : Str{};
    utassert(StrEq(tree, StrL("div\n  text \"from dependency\"\n")));

    ViewType* escaped =
        runtime ? runtime->LoadApp(StrL("."), Str(badName), &error) : nullptr;
    utassert(escaped == nullptr && error.IsSet());
    utassert(
        StrFind(error.message, StrL("outside the application directory")) >= 0);

    ViewTypeRelease(escaped);
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    ArenaDelete(arena);
    AppGlobalClear(&app);
    remove(depName);
    remove(mainName);
    remove(badName);
    remove(outsideName);
}

// render.rs an_import_without_js_keeps_the_dots_in_its_name: `./chart.config`
// is `chart.config.js`. Another extension is still replaced.
static void AnImportWithoutJsKeepsTheDotsInItsName() {
#if GPUI_OS_WASM
    // The browser host has no application directory.
    return;
#endif
    struct File {
        const char* name;
        const char* source;
    };
    const File files[] = {
        {"shell_dotted_main.js",
         "import { View, div } from 'gpui';\n"
         "import { caption } from './shell_dotted';\n"
         "import { config } from './shell_dotted.config';\n"
         "import { theme } from './shell_dotted.theme.js';\n"
         "import { view } from './shell_dotted.ts';\n"
         "export default class Main extends View { render(cx) { return "
         "div().child(`${caption} ${config} ${theme} ${view}`); } }\n"},
        {"shell_dotted.js",
         "export const caption = 'the chart', config = 'wrong', view = 'its "
         "view';\n"},
        {"shell_dotted.config.js", "export const config = 'its config';\n"},
        {"shell_dotted.theme.js", "export const theme = 'its theme';\n"},
    };
    for (const File& file : files) {
        utassert(WriteTestModule(file.name, file.source));
    }
    App app;
    Window window;
    window.app = &app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    ViewType* type =
        runtime ? runtime->LoadApp(StrL("."), Str(files[0].name), &error)
                : nullptr;
    utassert(type != nullptr && !error.IsSet());
    ViewObject* object =
        type ? runtime->Instantiate(type, &window, &app, nullptr, &error)
             : nullptr;
    Arena* arena = ArenaNew();
    Str tree = object ? runtime->RenderToSpec(arena, object, &window, &app, {},
                                              nullptr, &error)
                      : Str{};
    utassert(
        StrEq(tree, StrL("div\n  text \"the chart its config its theme its "
                         "view\"\n")));
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    ArenaDelete(arena);
    AppGlobalClear(&app);
    for (const File& file : files) remove(file.name);
}

static void PublishedSnapshotsMaterializeToNativeElements() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View } from 'gpui';\n"
        "import { v_flex, Button } from 'gpui-base';\n"
        "export default class Main extends View { render(cx) {\n"
        "  return "
        "v_flex().role('list_box').aria_active_descendant().w(320).h(80).gap_2("
        ").p(12).bg('#123456').rounded(8)\n"
        "    .child('native')\n"
        "    .child(Button.new('disabled').disabled(true).child('No'));\n"
        "} }\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("materialize.js"), source, &error)
                : nullptr;
    ViewObject* object =
        type ? runtime->Instantiate(type, &window, &app, nullptr, &error)
             : nullptr;
    RenderSnapshot* snapshot =
        object
            ? runtime->BuildSnapshot(object, &window, &app, {}, nullptr, &error)
            : nullptr;
    Arena* frame = ArenaNew();
    Ctx cx = {&app, &window, frame, {}};
    El* root =
        snapshot ? ShellMaterialize(&cx, runtime, snapshot, &error) : nullptr;
    utassert(root != nullptr && !error.IsSet());
    if (root) {
        utassert(root->style.display == Display::Flex);
        utassert(root->style.dir == FlexDir::Col);
        utassertnear(root->style.width, 320);
        utassertnear(root->style.height, 80);
        utassertnear(root->style.gapX, 8);
        utassertnear(root->style.gapY, 8);
        utassertnear(root->style.pad.top, 12);
        utassertnear(root->style.radius, 8);
        utassert(root->style.hasBg);
        utassert(root->accessibility.role == AccessibilityRole::ListBox);
        utassert(root->accessibility.activeDescendant);
        utassert(abs((int)root->style.bg.color.r - 0x12) <= 1);
        utassert(abs((int)root->style.bg.color.g - 0x34) <= 1);
        utassert(abs((int)root->style.bg.color.b - 0x56) <= 1);
        utassert(root->first && root->first->kind == ElKind::Text);
        utassert(StrEq(root->first->text, StrL("native")));
        utassert(root->first->next != nullptr);
        utassert(root->first->next->accessibility.disabled);
    }
    ArenaDelete(frame);
    delete snapshot;
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static El* FindShellText(El* element, Str text) {
    if (!element) return nullptr;
    if (element->kind == ElKind::Text && StrEq(element->text, text)) {
        return element;
    }
    for (El* child = element->first; child; child = child->next) {
        if (El* found = FindShellText(child, text)) return found;
    }
    return nullptr;
}

static void ShellHostsHtmlAndMarkdownTextViews() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "import { TextView } from 'gpui-base';\n"
        "globalThis.link = '';\n"
        "export default class Main extends View { render() { return div()\n"
        "  .child(TextView.markdown('doc', '[site](file:///tmp/document)')\n"
        "    .selectable(false).scrollable(false)\n"
        "    .on_link_click(url => { globalThis.link = url; }))\n"
        "  .child(TextView.html('html', '<b>bold</b>'))\n"
        "  .child(TextView.markdown('default', "
        "'[blocked](file:///tmp/blocked)')); } }\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("text-view.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    window.frameArena = frame;
    El* root =
        view.IsValid() ? EntityRender(&app, &window, frame, view.id) : nullptr;
    utassert(root != nullptr && !error.IsSet());
    window.paint.app = &app;
    window.paint.window = &window;
    TestPrepareTextStyles(&window.paint, root,
                          RuntimeStyleNow(&app).foreground);
    El* site = FindShellText(root, StrL("site"));
    El* bold = FindShellText(root, StrL("bold"));
    El* blocked = FindShellText(root, StrL("blocked"));
    utassert(site && site->listener.IsValid());
    utassert(bold != nullptr);
    utassert(blocked && blocked->listener.IsValid());
    ClickEvent click = {};
    if (site && site->listener.IsValid()) {
        ListenerCall(&app, &window, site->listener, &click);
    }
    utassert(runtime &&
             runtime
                 ->Eval(StrL("if (globalThis.link !== "
                             "'file:///tmp/document') throw new Error('link')"),
                        StrL("text-link-check.js"), &error));
    if (blocked && blocked->listener.IsValid()) {
        ListenerCall(&app, &window, blocked->listener, &click);
    }
    EntityDrop(&app, view.id);
    ArenaDelete(frame);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

// materialize/text_view/tests.rs. The transport is the fetch test hook, which
// the image walk goes through; every request it sees is recorded, and it
// asserts the redirect-free transport the Rust tests pin with
// RedirectPolicy::NoFollow.
static const uint8_t kTextViewPng[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00,
    0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00,
    0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0xf4, 0x22, 0x7f, 0x8a,
    0x00, 0x00, 0x00, 0x11, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63,
    0x14, 0x32, 0x09, 0xfb, 0xcf, 0xc0, 0xc0, 0xc0, 0x00, 0x00, 0x09,
    0x0d, 0x01, 0x9d, 0xf7, 0x66, 0xcd, 0x15, 0x00, 0x00, 0x00, 0x00,
    0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

enum class TvReply : uint8_t {
    Png,
    // A 302 to gTvRedirect from every URL.
    Redirect,
    // A 302 from /image.png to /final.png, the PNG from anywhere else.
    RedirectToFinal,
    // gTvStatus with a gTvBodyLen-byte body.
    Status,
};

static TvReply gTvReply = TvReply::Png;
static const char* gTvRedirect = nullptr;
static int gTvRedirectStatus = 302;
static int gTvStatus = 200;
static int gTvBodyLen = 0;
static Vec<Str> gTvRequests;
static bool gTvFollowed = false;
// How long each hop takes to answer, on the executor worker.
static int gTvDelayMs = 0;

static void TvRequestsClear() {
    for (int i = 0; i < len(gTvRequests); i++) StrFree(gTvRequests[i]);
    VecClear(gTvRequests);
}

static void TvPng(HttpRsp* out) {
    out->status = 200;
    memcpy(VecAppendBlanks(out->body, (int)sizeof(kTextViewPng)), kTextViewPng,
           sizeof(kTextViewPng));
}

static bool TvTransport(const HttpReq& req, HttpRsp* out) {
    if (!req.noRedirect ||
        (len(req.method) > 0 && !StrEq(req.method, StrL("GET")))) {
        gTvFollowed = true;
    }
    VecAppend(gTvRequests, StrDup(req.url));
    if (gTvDelayMs > 0) PlatSleepMs(gTvDelayMs);
    switch (gTvReply) {
        case TvReply::Png:
            TvPng(out);
            return true;
        case TvReply::Redirect:
            out->status = gTvRedirectStatus;
            out->redirectUrl = gTvRedirect ? StrDup(Str(gTvRedirect)) : Str{};
            return true;
        case TvReply::RedirectToFinal:
            if (StrEndsWith(req.url, StrL("/image.png"))) {
                out->status = gTvRedirectStatus;
                out->redirectUrl =
                    StrDup(StrL("https://images.example/final.png"));
            } else {
                TvPng(out);
            }
            return true;
        case TvReply::Status:
            out->status = gTvStatus;
            if (gTvBodyLen > 0) {
                memset(VecAppendBlanks(out->body, gTvBodyLen), 0,
                       (size_t)gTvBodyLen);
            }
            return true;
    }
    return false;
}

static Capabilities TvGetGrant(const char* path, const char* second = nullptr) {
    HttpRequestGrant grant(StrL("images.example"));
    grant.AddMethod(StrL("GET")).AddPath(Str(path));
    if (second) grant.AddPath(Str(second));
    Capabilities capabilities;
    capabilities.AddHttpRequest(grant);
    return capabilities;
}

struct TvFetch {
    bool called = false;
    bool ok = false;
    int bytesLen = 0;
    bool png = false;
};

static void TvFetched(TvFetch* fetch, TextViewImageResponse response) {
    fetch->called = true;
    fetch->ok = response.ok;
    fetch->bytesLen = len(response.bytes);
    fetch->png =
        len(response.bytes) == (int)sizeof(kTextViewPng) &&
        memcmp(response.bytes.s, kTextViewPng, sizeof(kTextViewPng)) == 0;
}

// request_image over the recording transport: false when it never started
// (image_url refused it), else whether it answered bytes.
static bool TvFetchOnce(const Capabilities& capabilities, Str url,
                        TvFetch* fetch) {
    *fetch = {};
    if (!TextViewImageRequest(capabilities, url, MkFunc1(TvFetched, fetch))) {
        return false;
    }
    utassert(ExecWaitIdle(5000));
    utassert(fetch->called);
    return fetch->ok;
}

// document_image_urls_obey_get_grants.
static void TextViewDocumentImageUrlsObeyGetGrants() {
    ExecInit();
    FetchSetHttpSendForTests(TvTransport);
    gTvReply = TvReply::Png;
    Capabilities exact = TvGetGrant("/image.png");
    Capabilities none;
    struct {
        const char* url;
        bool allowed;
    } cases[] = {
        {"https://images.example/image.png", true},
        {"https://images.example:443/image.png?size=small#preview", true},
        {"https://images.example/other.png", false},
        {"https://other.example/image.png", false},
        {"https://images.example:8443/image.png", false},
        {"http://images.example/image.png", false},
        {"data:image/png;base64,AAAA", false},
        {"file:///image.png", false},
        {"custom:image.png", false},
        {"//images.example/image.png", false},
        {"/image.png", false},
        {"image.png", false},
        {"https://", false},
        {"https://user:password@images.example/image.png", false},
    };
    for (const auto& c : cases) {
        Str url = Str(c.url);
        utassert(TextViewImageUrl(exact, url) == c.allowed);
        utassert(!TextViewImageUrl(none, url));
        TvRequestsClear();
        TvFetch fetch;
        utassert(TvFetchOnce(exact, url, &fetch) == c.allowed);
        utassert(len(gTvRequests) == (c.allowed ? 1 : 0));
        if (c.allowed) {
            utassert(fetch.png);
            // The fragment stays with the document.
            utassert(!StrContains(gTvRequests[0], StrL("#")));
        }
    }
    HttpRequestGrant postGrant(StrL("images.example"));
    postGrant.AddMethod(StrL("POST")).AddPath(StrL("/image.png"));
    Capabilities postOnly;
    postOnly.AddHttpRequest(postGrant);
    utassert(
        !TextViewImageUrl(postOnly, StrL("https://images.example/image.png")));
    TvRequestsClear();
    TvFetch fetch;
    utassert(!TvFetchOnce(postOnly, StrL("https://images.example/image.png"),
                          &fetch));
    utassert(len(gTvRequests) == 0);
    utassert(!gTvFollowed);
    TvRequestsClear();
    FetchSetHttpSendForTests(nullptr);
}

// document_image_redirects_reauthorize_each_hop.
static void TextViewDocumentImageRedirectsReauthorizeEachHop() {
    ExecInit();
    FetchSetHttpSendForTests(TvTransport);
    gTvReply = TvReply::Redirect;
    gTvRedirectStatus = 302;
    for (const char* target : {
             "https://other.example/image.png",
             "https://images.example/not-granted.png",
             "https://images.example:8443/image.png",
             "file:///image.png",
             "data:image/png;base64,AAAA",
             "custom:image.png",
             "https://user:password@images.example/image.png",
         }) {
        gTvRedirect = target;
        TvRequestsClear();
        TvFetch fetch;
        utassert(!TvFetchOnce(TvGetGrant("/image.png"),
                              StrL("https://images.example/image.png"),
                              &fetch));
        utassert(len(gTvRequests) == 1);
    }
    // Even a legacy grant to both protocols must not allow HTTPS downgrade.
    gTvRedirect = "http://images.example/image.png";
    Capabilities legacy;
    legacy.AddNetworkHost(StrL("images.example"));
    TvRequestsClear();
    TvFetch fetch;
    utassert(
        !TvFetchOnce(legacy, StrL("https://images.example/image.png"), &fetch));
    utassert(len(gTvRequests) == 1);
    gTvRedirect = nullptr;
    TvRequestsClear();
    FetchSetHttpSendForTests(nullptr);
}

// document_image_redirects_preserve_authorized_get. The decode half is the
// image cache's (ImageCacheTests); what is pinned here is that the bytes
// arrive intact and the walk stays a GET.
static void TextViewDocumentImageRedirectsPreserveAuthorizedGet() {
    ExecInit();
    FetchSetHttpSendForTests(TvTransport);
    gTvReply = TvReply::RedirectToFinal;
    for (int status : {301, 302, 303, 307, 308}) {
        gTvRedirectStatus = status;
        gTvFollowed = false;
        TvRequestsClear();
        TvFetch fetch;
        utassert(TvFetchOnce(TvGetGrant("/image.png", "/final.png"),
                             StrL("https://images.example/image.png"), &fetch));
        utassert(fetch.png && !gTvFollowed);
        utassert(
            len(gTvRequests) == 2 &&
            StrEq(gTvRequests[0], StrL("https://images.example/image.png")) &&
            StrEq(gTvRequests[1], StrL("https://images.example/final.png")));
    }
    gTvRedirectStatus = 302;
    TvRequestsClear();
    FetchSetHttpSendForTests(nullptr);
}

// document_image_requests_bound_bodies_and_redirects.
static void TextViewDocumentImageRequestsBoundBodiesAndRedirects() {
    ExecInit();
    FetchSetHttpSendForTests(TvTransport);
    gTvReply = TvReply::Status;
    struct {
        int status;
        int body;
        bool allowed;
    } cases[] = {
        {200, kFetchMaxBody, true},
        {200, kFetchMaxBody + 1, false},
        {404, 0, false},
        // A missing Location must not trigger a fallback.
        {302, 0, false},
    };
    for (const auto& c : cases) {
        gTvStatus = c.status;
        gTvBodyLen = c.body;
        TvRequestsClear();
        TvFetch fetch;
        utassert(TvFetchOnce(TvGetGrant("/image.png"),
                             StrL("https://images.example/image.png"),
                             &fetch) == c.allowed);
        utassert(len(gTvRequests) == 1);
    }
    gTvBodyLen = 0;
    gTvReply = TvReply::Redirect;
    gTvRedirect = "https://images.example/image.png";
    TvRequestsClear();
    TvFetch fetch;
    utassert(!TvFetchOnce(TvGetGrant("/image.png"),
                          StrL("https://images.example/image.png"), &fetch));
    utassert(len(gTvRequests) == kFetchMaxRedirects + 1);
    gTvRedirect = nullptr;
    TvRequestsClear();
    FetchSetHttpSendForTests(nullptr);
}

// IMAGE_TIMEOUT is one deadline over the whole load, not one per request:
// every hop here answers well inside any per-request limit, and the walk
// still ends once the hops together pass the deadline, long before the
// redirect limit would have ended it.
static void TextViewDocumentImageDeadlineCoversEveryRedirect() {
    ExecInit();
    FetchSetHttpSendForTests(TvTransport);
    gTvReply = TvReply::Redirect;
    gTvRedirect = "https://images.example/image.png";
    gTvDelayMs = 40;
    TvRequestsClear();
    TvFetch fetch;
    // Every hop sleeps at least 40ms, so 0.3s holds at most eight hops —
    // below the redirect limit — while leaving a slow CI runner room to land
    // the second one.
    utassert(TextViewImageRequest(TvGetGrant("/image.png"),
                                  StrL("https://images.example/image.png"),
                                  MkFunc1(TvFetched, &fetch), TimeNow() + 0.3));
    utassert(ExecWaitIdle(5000));
    utassert(fetch.called && !fetch.ok);
    utassert(len(gTvRequests) >= 2 && len(gTvRequests) < kFetchMaxRedirects);
    // A deadline already gone fails the first hop that lands.
    TvRequestsClear();
    gTvDelayMs = 0;
    fetch = {};
    gTvReply = TvReply::Png;
    utassert(TextViewImageRequest(TvGetGrant("/image.png"),
                                  StrL("https://images.example/image.png"),
                                  MkFunc1(TvFetched, &fetch), TimeNow() - 1));
    utassert(ExecWaitIdle(5000));
    utassert(fetch.called && !fetch.ok && len(gTvRequests) == 1);
    // The default is IMAGE_TIMEOUT from now, which a prompt answer beats.
    static_assert(shell::kTextViewImageTimeoutSecs == 30, "IMAGE_TIMEOUT");
    utassert(TvFetchOnce(TvGetGrant("/image.png"),
                         StrL("https://images.example/image.png"), &fetch));
    gTvRedirect = nullptr;
    TvRequestsClear();
    FetchSetHttpSendForTests(nullptr);
}

// document_svg_images_cannot_read_local_files.
static void TextViewDocumentSvgImagesCannotReadLocalFiles() {
    utassert(TextViewSvgReferencesFile(
        StrL("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"2\" "
             "height=\"1\"><image href=\"/tmp/gpui-shell-svg.png\" "
             "width=\"2\" height=\"1\"/></svg>")));
    utassert(TextViewSvgReferencesFile(
        StrL("<svg><image width='2' xlink:href='C:\\image.png'/></svg>")));
    // An SVG that references no file still decodes.
    utassert(!TextViewSvgReferencesFile(
        StrL("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"2\" "
             "height=\"1\"><rect width=\"2\" height=\"1\"/></svg>")));
    utassert(!TextViewSvgReferencesFile(
        StrL("<svg><image href=\"data:image/png;base64,AAAA\"/></svg>")));
}

static void TvCollectImages(El* element, Vec<El*>* out) {
    if (!element) return;
    if (element->kind == ElKind::Image) VecAppend(*out, element);
    for (El* child = element->first; child; child = child->next) {
        TvCollectImages(child, out);
    }
}

// Renders `document` as a script TextView under `capabilities` twice over,
// letting the loads land in between, and answers the images of the last
// frame.
struct TvMounted {
    App app;
    Window window;
    ShellRuntime* runtime = nullptr;
    Vec<Entity<ScriptView>> views;
    Arena* frame = nullptr;
};

static void TvMount(TvMounted* m, const char* format, const char* document,
                    bool scrollable, const Capabilities* capabilities,
                    int count) {
    m->window.app = &m->app;
    component::Init(&m->app);
    ShellError error = {};
    m->runtime = ShellRuntime::New(&m->app, &error);
    Str source = StrDup(
        fmt("import { View } from 'gpui-kit';\n"
            "import { TextView } from 'gpui-base';\n"
            "export default class Document extends View { render() {\n"
            "  return TextView.%s('document', %s).scrollable(%s); } }\n",
            Str(format), Str(document), Str(scrollable ? "true" : "false")));
    ViewType* type =
        m->runtime
            ? m->runtime->LoadSource(StrL("document-images.js"), source, &error)
            : nullptr;
    utassert(type != nullptr);
    for (int i = 0; type && i < count; i++) {
        Policy* policy = PolicyNew(capabilities[i]);
        VecAppend(m->views, ScriptView::New(&m->app, m->runtime, type, policy));
        PolicyRelease(policy);
    }
    ViewTypeRelease(type);
    StrFree(source);
    ShellErrorClear(&error);
}

static void TvDraw(TvMounted* m, Vec<El*>* images) {
    for (int pass = 0; pass < 4; pass++) {
        if (m->frame) ArenaDelete(m->frame);
        m->frame = ArenaNew();
        m->window.frameArena = m->frame;
        VecClear(*images);
        for (int i = 0; i < len(m->views); i++) {
            El* root =
                EntityRender(&m->app, &m->window, m->frame, m->views[i].id);
            m->window.paint.app = &m->app;
            m->window.paint.window = &m->window;
            const RuntimeStyle& style = RuntimeStyleNow(&m->app);
            LayoutEl(&m->window.paint, root, 0, 0, 320, 200, style.fontSize,
                     style.foreground);
            TvCollectImages(root, images);
        }
        utassert(ExecWaitIdle(5000));
    }
}

static void TvUnmount(TvMounted* m) {
    for (int i = 0; i < len(m->views); i++) EntityDrop(&m->app, m->views[i].id);
    WindowKeyedFree(&m->window);
    if (m->frame) ArenaDelete(m->frame);
    if (m->runtime) m->runtime->Release();
    AppGlobalClear(&m->app);
}

// text_view_document_images_require_policy.
static void TextViewDocumentImagesRequirePolicy() {
    ExecInit();
    FetchSetHttpSendForTests(TvTransport);
    gTvReply = TvReply::Png;
    const char* documents[][2] = {
        {"markdown", "'![image](https://images.example/image.png)'"},
        {"markdown",
         "'Before ![image](https://images.example/image.png) after'"},
        {"markdown",
         "'| Image |\\n| --- |\\n| ![image](https://images.example/image.png) "
         "|'"},
        {"html", "'<img src=\"https://images.example/image.png\">'"},
        {"html",
         "'<p>Before <img width=\"2\" height=\"1\" "
         "src=\"https://images.example/image.png\"> after</p>'"},
        {"html",
         "'<table><tr><td><img "
         "src=\"https://images.example/image.png\"></td></tr></table>'"},
    };
    for (const auto& document : documents) {
        for (bool scrollable : {false, true}) {
            for (bool allowed : {false, true}) {
                Capabilities capabilities =
                    allowed ? TvGetGrant("/image.png") : Capabilities();
                TvRequestsClear();
                TvMounted* m = new TvMounted();
                TvMount(m, document[0], document[1], scrollable, &capabilities,
                        1);
                Vec<El*> images;
                TvDraw(m, &images);
                utassert(len(gTvRequests) == (allowed ? 1 : 0));
                utassert(len(images) == 1);
                if (len(images) == 1) {
                    // The fetched bytes once granted; never the URL itself.
                    ImageSourceKind kind = images[0]->imageSource.kind;
                    utassert(kind == (allowed ? ImageSourceKind::Image
                                              : ImageSourceKind::Custom));
                }
                // Repainting must use this document's cache, not refetch or
                // fall back.
                TvDraw(m, &images);
                utassert(len(gTvRequests) == (allowed ? 1 : 0));
                TvUnmount(m);
                delete m;
            }
        }
    }
    TvRequestsClear();
    FetchSetHttpSendForTests(nullptr);
}

// The owner of a document's images belongs to the view, the way GPUI's keyed
// element state does: kept by every frame that builds the view, dropped by
// the first frame that does not, and with it the loads. A view that comes
// back loads again rather than finding what it had.
static void TextViewDocumentImagesGoWithTheView() {
    ExecInit();
    FetchSetHttpSendForTests(TvTransport);
    gTvReply = TvReply::Png;
    Capabilities capabilities = TvGetGrant("/image.png");
    TvRequestsClear();
    TvMounted* m = new TvMounted();
    TvMount(m, "markdown", "'![image](https://images.example/image.png)'",
            false, &capabilities, 1);
    Vec<El*> images;
    // Frames that build the view keep its owner, so nothing loads twice.
    for (int frame = 0; frame < 3; frame++) {
        TvDraw(m, &images);
        WindowKeyedSweep(&m->window);
        m->window.frameSeq++;
    }
    utassert(len(gTvRequests) == 1);
    utassert(len(images) == 1 &&
             images[0]->imageSource.kind == ImageSourceKind::Image);
    int kept = len(m->window.keyed);
    // A frame without the view drops the owner.
    WindowKeyedSweep(&m->window);
    m->window.frameSeq++;
    utassert(len(m->window.keyed) < kept);
    // Back on screen, it is a new owner and a new load.
    TvDraw(m, &images);
    utassert(len(gTvRequests) == 2);
    TvUnmount(m);
    delete m;
    TvRequestsClear();
    FetchSetHttpSendForTests(nullptr);
}

// text_view_data_images_cannot_bypass_policy.
static void TextViewDataImagesCannotBypassPolicy() {
    ExecInit();
    FetchSetHttpSendForTests(TvTransport);
    const char* data =
        "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAIAAAABCAYAAAD0In+"
        "KAAAAEUlEQVR4nGMUMgn7z8DAwAAACQ0BnfdmzRUAAAAASUVORK5CYII=";
    Str markdown = StrDup(fmt("'Before ![image](%s) after'", Str(data)));
    Str html = StrDup(fmt("'<img src=\"%s\">'", Str(data)));
    const char* documents[][2] = {{"markdown", markdown.s}, {"html", html.s}};
    for (const auto& document : documents) {
        Capabilities none;
        TvRequestsClear();
        TvMounted* m = new TvMounted();
        TvMount(m, document[0], document[1], false, &none, 1);
        Vec<El*> images;
        TvDraw(m, &images);
        utassert(len(gTvRequests) == 0);
        // Not handed to the image cache as a resource it would decode.
        utassert(len(images) == 1 &&
                 images[0]->imageSource.kind == ImageSourceKind::Custom);
        TvUnmount(m);
        delete m;
    }
    StrFree(markdown);
    StrFree(html);
    FetchSetHttpSendForTests(nullptr);
}

// text_view_document_images_keep_policies_separate.
static void TextViewDocumentImagesKeepPoliciesSeparate() {
    ExecInit();
    FetchSetHttpSendForTests(TvTransport);
    gTvReply = TvReply::RedirectToFinal;
    gTvRedirectStatus = 302;
    Capabilities grants[3] = {TvGetGrant("/image.png", "/final.png"),
                              TvGetGrant("/image.png"), Capabilities()};
    TvRequestsClear();
    TvMounted* m = new TvMounted();
    TvMount(m, "markdown", "'![image](https://images.example/image.png)'",
            false, grants, 3);
    Vec<El*> images;
    TvDraw(m, &images);
    // Only the first document may follow the redirect; none may borrow
    // another's cache.
    int finals = 0;
    int starts = 0;
    for (int i = 0; i < len(gTvRequests); i++) {
        if (StrEq(gTvRequests[i], StrL("https://images.example/final.png"))) {
            finals++;
        } else if (StrEq(gTvRequests[i],
                         StrL("https://images.example/image.png"))) {
            starts++;
        }
    }
    utassert(len(gTvRequests) == 3 && finals == 1 && starts == 2);
    TvUnmount(m);
    delete m;
    TvRequestsClear();
    FetchSetHttpSendForTests(nullptr);
}

// Mounts one script view under `capabilities` and draws it the way the
// document-image tests do.
static void ImageMount(TvMounted* m, Str source,
                       const Capabilities& capabilities) {
    m->window.app = &m->app;
    component::Init(&m->app);
    ShellError error = {};
    m->runtime = ShellRuntime::New(&m->app, &error);
    ViewType* type =
        m->runtime ? m->runtime->LoadSource(StrL("images.js"), source, &error)
                   : nullptr;
    utassert(type != nullptr);
    if (type) {
        Policy* policy = PolicyNew(capabilities);
        VecAppend(m->views, ScriptView::New(&m->app, m->runtime, type, policy));
        PolicyRelease(policy);
    }
    ViewTypeRelease(type);
    ShellErrorClear(&error);
}

// text_view/tests.rs image_elements_require_policy.
static void ImageElementsRequirePolicy() {
    ExecInit();
    FetchSetHttpSendForTests(TvTransport);
    gTvReply = TvReply::RedirectToFinal;
    const char* elements[] = {
        "image(\"https://images.example/image.png\")",
        "Avatar.new().image(AvatarImage.new(\"https://images.example/"
        "image.png\"))",
    };
    for (const char* element : elements) {
        const char* grants[][2] = {{nullptr, nullptr},
                                   {"/image.png", nullptr},
                                   {"/image.png", "/final.png"}};
        const int expected[] = {0, 1, 2};
        for (int g = 0; g < 3; g++) {
            Capabilities capabilities =
                grants[g][0] ? TvGetGrant(grants[g][0], grants[g][1])
                             : Capabilities();
            TvRequestsClear();
            TvMounted* m = new TvMounted();
            Str source =
                StrDup(fmt("import { View, image, div } from 'gpui-kit';\n"
                           "import { Avatar, AvatarImage } from 'gpui-base';\n"
                           "export default class Picture extends View {\n"
                           "  render() { return div().child(%s); }\n"
                           "}\n",
                           Str(element)));
            ImageMount(m, source, capabilities);
            Vec<El*> images;
            TvDraw(m, &images);
            utassert(len(gTvRequests) == expected[g]);
            if (expected[g] >= 1) {
                utassert(StrEq(gTvRequests[0],
                               StrL("https://images.example/image.png")));
            }
            if (expected[g] == 2) {
                utassert(StrEq(gTvRequests[1],
                               StrL("https://images.example/final.png")));
            }
            TvDraw(m, &images);
            utassert(len(gTvRequests) == expected[g]);
            TvUnmount(m);
            delete m;
            StrFree(source);
        }
    }
    TvRequestsClear();
    FetchSetHttpSendForTests(nullptr);
}

// text_view/tests.rs application_images_keep_loading_from_assets.
static void ApplicationImagesKeepLoadingFromAssets() {
    const char* paths[] = {"avatars/ada.png", "/icons/logo.svg", "a b.png"};
    for (const char* path : paths) {
        utassert(!StrStartsWithI(Str(path), "http://") &&
                 !StrStartsWithI(Str(path), "https://"));
        TvMounted* m = new TvMounted();
        Str source =
            StrDup(fmt("import { View, image, div } from 'gpui-kit';\n"
                       "export default class Picture extends View {\n"
                       "  render() { return div().child(image('%s')); }\n"
                       "}\n",
                       Str(path)));
        ImageMount(m, source, Capabilities());
        Vec<El*> images;
        TvDraw(m, &images);
        utassert(len(images) == 1);
        if (len(images) == 1) {
            utassert(images[0]->imageSource.kind == ImageSourceKind::Resource);
        }
        TvUnmount(m);
        delete m;
        StrFree(source);
    }
}

// path.rs the_last_dash_array_call_wins.
static void TheLastDashArrayCallWins() {
    Arena* a = ArenaNew();
    auto dashes = [&](const double (*calls)[2], const int* counts, int n,
                      float* out) {
        shell::SpecNode node;
        for (int i = 0; i < n; i++) {
            shell::SpecOp op;
            op.name = StrL("dash_array");
            op.argCount = counts[i];
            op.args = (Bridged*)Alloc(a, 2 * (int)sizeof(Bridged));
            for (int k = 0; k < counts[i]; k++) {
                op.args[k] = Bridged::Number(calls[i][k]);
            }
            node.ops.Append(a, op);
        }
        ArenaVec<float> found;
        shell::PathDashArray(a, &node, &found);
        for (int i = 0; i < len(found) && i < 2; i++) out[i] = found[i];
        return len(found);
    };
    float got[2] = {};
    const double twice[2][2] = {{1, 1}, {8, 4}};
    const int two[2] = {2, 2};
    utassert(dashes(twice, two, 2, got) == 2 && got[0] == 8 && got[1] == 4);
    // An empty array after a dash makes the stroke solid again.
    const int cleared[2] = {2, 0};
    utassert(dashes(twice, cleared, 2, got) == 0);
    utassert(dashes(twice, two, 0, got) == 0);
    ArenaDelete(a);
}

static void ShellMaterializesStateTemplatesInputsAndPaths() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div, PathBuilder, Background } from 'gpui';\n"
        "import { InputState, NumberInput, OtpState, OtpInput } from "
        "'gpui-base';\n"
        "globalThis.numberStep = '';\n"
        "export default class Main extends View {\n"
        "  init() { this.number = InputState.new({ value: '4' }); "
        "this.number.set_step(2); this.otp = OtpState.new(3, { value: '1' }); "
        "}\n"
        "  render(cx) {\n"
        "    const path = PathBuilder.fill().move_to(0, 0).line_to('100%', "
        "0).curve_to('100%', '100%', '50%', '50%').close().build();\n"
        "    return div().children([\n"
        "      div().id('states').w(100).transition('width', { duration: 0 "
        "}).hover(s => s.bg('#112233').p(4)).active(s => "
        "s.bg('#223344')).focus(s => s.opacity(0.5)),\n"
        "      "
        "NumberInput.new(this.number).controls_right().decrement_button(div()."
        "size(10).child('-')).increment_button(div().size(10).child('+')).on_"
        "step(action => { globalThis.numberStep = action; }),\n"
        "      OtpInput.new(this.otp).cell_style(cell => "
        "cell.size(20).bg('#334455')).cell_active_style(cell => "
        "cell.border(2)),\n"
        "      window.paint_path(path, Background.linear_gradient(90, "
        "Background.stop('#000000', 0.25), '#ffffff')).w(100).h(80),\n"
        "    ]);\n"
        "  }\n"
        "}\n");
    ViewType* type = runtime
                         ? runtime->LoadSource(StrL("material-components.js"),
                                               source, &error)
                         : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    window.frameArena = frame;
    El* root =
        view.IsValid() ? EntityRender(&app, &window, frame, view.id) : nullptr;
    utassert(root != nullptr && !error.IsSet());
    El* states = root ? root->first : nullptr;
    El* number = states ? states->next : nullptr;
    El* otp = number ? number->next : nullptr;
    El* path = otp ? otp->next : nullptr;
    utassert(states && states->StyleStates()->hoverSet & StyleFieldBg);
    utassert(states && states->StyleStates()->hoverSet & StyleFieldPad);
    utassert(states && states->StyleStates()->activeSet & StyleFieldBg);
    utassert(states && states->StyleStates()->focusSet & StyleFieldOpacity);
    utassert(states && states->style.width == 100);
    utassert(number && number->accessibility
                               .role == AccessibilityRole::SpinButton);
    El* controls = number && number->first ? number->first->next : nullptr;
    El* increment = controls ? controls->first : nullptr;
    utassert(increment && increment->onClick.IsValid());
    if (increment && increment->onClick.IsValid()) increment->onClick.Call();
    utassert(runtime &&
             runtime
                 ->Eval(StrL("if (globalThis.numberStep !== 'increment') throw "
                             "new Error('number step was not dispatched')"),
                        StrL("number-step-check.js"), &error));
    utassert(otp && otp->first && otp->first->next && otp->first->next->next);
    utassert(otp && otp->first && otp->first->style.hasBg);
    utassert(path && path->customPaint != nullptr);
    utassert(path && path->style.width == 100 && path->style.height == 80);
    EntityDrop(&app, view.id);
    ArenaDelete(frame);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

// A runtime built without a component catalog declares no gpui-component
// module at all, as Rust's does: the import is refused like any unknown one.
// render.rs `the_component_module_without_a_catalog_names_the_host_that_has_it`
// loads an application, because a specifier with no application is refused
// before the catalog sentence.
static void ShellWithoutCatalogRefusesGpuiComponent() {
    const char* mainName = "shell_no_catalog_main.js";
    remove(mainName);
    utassert(WriteTestModule(mainName,
                             "import { View } from 'gpui';\n"
                             "import { InputGroup } from 'gpui-component';\n"
                             "export default class Main extends View {\n"
                             "  render() { return null; }\n"
                             "}\n"));
    App app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    ViewType* type =
        runtime ? runtime->LoadApp(StrL("."), Str(mainName), &error) : nullptr;
    utassert(runtime != nullptr);
    utassert(type == nullptr && error.IsSet());
    utassert(StrContains(error.message, StrL("`components`")));
    utassert(!StrContains(error.message, StrL("built-in modules are")));
    ViewTypeRelease(type);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
    remove(mainName);
}

// inline_tokens_host.rs's gpui-base half: the same token operations on
// gpui-base's InputState and TextareaState, and gpui-base's Input rendering
// and activating a token. The gpui-component half is in ComponentShellTests.
static void ShellHostsInlineTokenOperationsAndRenderers() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "import { Input, InputState, Textarea, TextareaState } from "
        "'gpui-base';\n"
        "function assert(value, message) { if (!value) throw new "
        "Error(message); }\n"
        "function exercise(state) {\n"
        "  state.set_value('🙂 @a!');\n"
        "  state.replace_range_with_token({start: 3, end: 5}, {id: 'a', text: "
        "'@a', label: 'Alice'});\n"
        "  const saved = state.content();\n"
        "  assert(saved.tokens[0].range.start === 3, 'UTF-16 range');\n"
        "  let code = '';\n"
        "  try { state.replace_range_with_token({start: 1, end: 2}, {id: "
        "'bad', "
        "text: 'x'}); } catch (error) { code = error.code; }\n"
        "  assert(code === 'InvalidBoundary', 'surrogate boundary must fail "
        "with code');\n"
        "  assert(JSON.stringify(state.content()) === JSON.stringify(saved), "
        "'failure must be atomic');\n"
        "  state.set_selected_range({start: 4, end: 5}); state.replace('');\n"
        "  assert(state.value() === '🙂 !' && state.tokens().length === 0, "
        "'partial token deletion');\n"
        "  state.set_value(saved);\n"
        "  state.set_value(state.value());\n"
        "  assert(state.tokens().length === 0, 'explicit same value clears "
        "identity');\n"
        "  state.set_value(saved);\n"
        "  return state;\n"
        "}\n"
        "export default class TokenHost extends View {\n"
        "  init() {\n"
        "    this.input = exercise(InputState.new());\n"
        "    this.textarea = exercise(TextareaState.new());\n"
        "    this.status = 'verified';\n"
        "  }\n"
        "  render() {\n"
        "    return div().w(400).h(80)\n"
        "      .child(Input.new(this.input).w(350).aria_label('Token input')\n"
        "        .token(token => div().w(80).h(20).child(token.token.label))\n"
        "        .on_token_click((event, cx) => {\n"
        "          assert(event.token.id === 'a', 'current identity');\n"
        "          this.input.set_value('opened');\n"
        "          this.status = 'clicked';\n"
        "          cx.notify();\n"
        "        }))\n"
        "      .child(div().child(`${this.status}:${this.input.value()}:`"
        " + `${this.input.tokens().length}`));\n"
        "  }\n"
        "}\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("inline-tokens.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    window.frameArena = frame;
    El* root =
        view.IsValid() ? EntityRender(&app, &window, frame, view.id) : nullptr;
    utassert(root != nullptr && !error.IsSet());
    utassert(FindShellText(root, StrL("verified:🙂 @a!:1")) != nullptr);
    utassert(FindShellText(root, StrL("Alice")) != nullptr);
    struct Walk {
        static bool Click(El* el) {
            if (!el) return false;
            if (el->onClick.IsValid()) {
                el->onClick.Call();
                return true;
            }
            for (El* child = el->first; child; child = child->next) {
                if (Click(child)) return true;
            }
            return false;
        }
    };
    utassert(Walk::Click(root));
    if (view.IsValid()) {
        ScriptView* script = view.Get(&app);
        if (script) script->dirty = true;
    }
    frame->Reset();
    root = EntityRender(&app, &window, frame, view.id);
    utassert(FindShellText(root, StrL("clicked:opened:0")) != nullptr);
    EntityDrop(&app, view.id);
    ArenaDelete(frame);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static void ShellRootHostsDialogsSheetsAndToasts() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "import { Button } from 'gpui-base';\n"
        "export default class Main extends View {\n"
        "  render() { return div().children([\n"
        "    Button.new('open-dialog').on_click(() => window.open_dialog(() => "
        "div().id('dialog-content').child('Dialog'))),\n"
        "    Button.new('close-dialog').on_click(() => "
        "window.close_dialog()),\n"
        "    Button.new('open-sheet').on_click(() => "
        "window.open_sheet_at('left', () => "
        "div().id('sheet-content').child('Sheet'))),\n"
        "    Button.new('close-sheet').on_click(() => window.close_sheet()),\n"
        "    Button.new('toast').on_click(() => window.push_toast({ title: "
        "'Saved', description: 'One file', level: 'success', id: 'save', "
        "timeout: null })),\n"
        "    Button.new('remove-toast').on_click(() => "
        "window.remove_toast('save')),\n"
        "  ]); }\n"
        "}\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("shell-root.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Entity<ShellRoot> shellRoot =
        view.IsValid() ? ShellRoot::New(&app, view.id) : Entity<ShellRoot>{};
    window.root = shellRoot.id;
    Arena* frame = ArenaNew();
    window.frameArena = frame;
    El* root = shellRoot.IsValid()
                   ? EntityRender(&app, &window, frame, shellRoot.id)
                   : nullptr;
    // The ShellRoot's surface: the window text-selection layer, then the
    // content, then its own overlays.
    El* script = root && root->first ? root->first->next : nullptr;
    El* openDialog = script ? script->first : nullptr;
    El* closeDialog = openDialog ? openDialog->next : nullptr;
    El* openSheet = closeDialog ? closeDialog->next : nullptr;
    El* closeSheet = openSheet ? openSheet->next : nullptr;
    El* toast = closeSheet ? closeSheet->next : nullptr;
    El* removeToast = toast ? toast->next : nullptr;
    utassert(root && ShellRootOf(&window, &app) != nullptr);
    utassert(openDialog && openDialog->listener.IsValid());
    ClickEvent click = {};
    if (openDialog && openDialog->listener.IsValid())
        ListenerCall(&app, &window, openDialog->listener, &click);
    Ctx rootCx = {&app, &window, frame, shellRoot.id};
    utassert(ShellRootHasDialog(&rootCx));
    utassert(runtime && runtime->LiveNestedViews() == 0);
    frame->Reset();
    root = EntityRender(&app, &window, frame, shellRoot.id);
    utassert(root && root->first && root->first->next &&
             root->first->next->next);
    script = root && root->first ? root->first->next : nullptr;
    openDialog = script ? script->first : nullptr;
    closeDialog = openDialog ? openDialog->next : nullptr;
    openSheet = closeDialog ? closeDialog->next : nullptr;
    closeSheet = openSheet ? openSheet->next : nullptr;
    toast = closeSheet ? closeSheet->next : nullptr;
    removeToast = toast ? toast->next : nullptr;
    if (closeDialog && closeDialog->listener.IsValid())
        ListenerCall(&app, &window, closeDialog->listener, &click);
    utassert(!ShellRootHasDialog(&rootCx));
    if (openSheet && openSheet->listener.IsValid())
        ListenerCall(&app, &window, openSheet->listener, &click);
    utassert(ShellRootHasSheet(&rootCx));
    if (closeSheet && closeSheet->listener.IsValid())
        ListenerCall(&app, &window, closeSheet->listener, &click);
    utassert(!ShellRootHasSheet(&rootCx));
    if (toast && toast->listener.IsValid())
        ListenerCall(&app, &window, toast->listener, &click);
    utassert(ShellRootToastCount(&rootCx) == 1);
    if (removeToast && removeToast->listener.IsValid())
        ListenerCall(&app, &window, removeToast->listener, &click);
    // The root's own toast stack: still mounted, playing its exit.
    ShellRoot* rootState = shellRoot.Get(&app);
    utassert(ShellRootToastCount(&rootCx) == 1 && rootState &&
             rootState->toasts.At(0) &&
             rootState->toasts.At(0)->status == ToastTransitionStatus::Ending);
    ShellRootClearToasts(&rootCx);
    EntityDrop(&app, shellRoot.id);
    ArenaDelete(frame);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static void ScriptViewsReuseSnapshotsUntilNotified() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "globalThis.scriptRenderCount = 0;\n"
        "export default class Main extends View { render(cx) {\n"
        "  globalThis.scriptRenderCount += 1;\n"
        "  return div().child(String(globalThis.scriptRenderCount));\n"
        "} }\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("cached-view.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    El* first = EntityRender(&app, &window, frame, view.id);
    utassert(first != nullptr);
    frame->Reset();
    El* second = EntityRender(&app, &window, frame, view.id);
    utassert(second != nullptr);
    utassert(runtime->Eval(StrL("if (globalThis.scriptRenderCount !== 1) throw "
                                "new Error('snapshot was rebuilt')"),
                           StrL("cached-check.js"), &error));
    runtime->InvalidateScriptView(view.id);
    frame->Reset();
    El* third = EntityRender(&app, &window, frame, view.id);
    utassert(third != nullptr);
    utassert(runtime->Eval(StrL("if (globalThis.scriptRenderCount !== 2) throw "
                                "new Error('dirty view was not rebuilt')"),
                           StrL("dirty-check.js"), &error));
    EntityDrop(&app, view.id);
    ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

struct ShellLoopHost {
    Entity<ScriptView> view;
    El* sampling = nullptr;
    bool visible = true;

    static El* Render(ShellLoopHost* self, Ctx* cx) {
        self->sampling =
            self->visible ? EntityRender(cx->app, cx->win, cx->a, self->view.id)
                          : Div(cx->a);
        return self->sampling;
    }
};

// shell materialize.rs: a_loop_swings_between_its_values_without_the_script.
// The same headless view exercises the render.rs snapshot declaration test.
static void ALoopSwingsBetweenItsValuesWithoutTheScript() {
    App* app = TestAppNew();
    component::Init(app);
    MotionSetReduced(false, app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "export default class Pulse extends View { render() {\n"
        "  return div().id('pulse').opacity(0.5).transition('opacity', 50)\n"
        "    .loop('opacity', {from: 0.2, to: 1, duration: 100, easing: "
        "'linear'})\n"
        "    .child(div().id('other').loop('opacity', {from: 0.4, to: 1, "
        "duration: 600}));\n"
        "} }\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("loop-motion.js"), source, &error)
                : nullptr;
    utassert(type != nullptr);
    if (type) {
        auto host = EntityNew<ShellLoopHost>(app);
        ShellLoopHost* state = host.Get(app);
        state->view = ScriptView::New(app, runtime, type);
        Window* win = TestWindowOpen(app, host, 100, 100, 1);
        TestRunUntilParked(app);
        ScriptView* view = state->view.Get(app);
        const RenderSnapshot* snapshot = view ? view->snapshot : nullptr;
        utassert(snapshot != nullptr);
        if (snapshot) {
            Str tree = snapshot->DebugTree(win->frameArena);
            utassert(StrContains(
                tree, StrL(":loop(opacity, 0.4..1, 600ms, ease-in-out)")));
        }

        utassertnear(state->sampling->style.opacity, 0.2f);
        uint64_t settledRenders = runtime->ReadMetrics().scriptRenders;
        utassert(settledRenders > 0);
        auto checkStep = [&](int ms, float opacity) {
            TestAdvanceClock(app, ms);
            TestDraw(win);
            utassertnear(state->sampling->style.opacity, opacity);
            utassert(win->animFrame);
        };
        checkStep(50, 0.6f);
        checkStep(40, 0.92f);
        checkStep(60, 0.6f);
        checkStep(1000, 0.6f);
        utassert(runtime->ReadMetrics().scriptRenders == settledRenders);
        MotionSetReduced(true, app);
        TestDraw(win);
        utassertnear(state->sampling->style.opacity, 1.f);
        utassert(!win->animFrame);
        MotionSetReduced(false, app);
        state->visible = false;
        TestDraw(win);
        utassert(!win->animFrame);
    }
    ViewTypeRelease(type);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    TestAppFree(app);
}

// shell tests/render.rs:
// motion_rejects_non_finite_or_physically_invalid_policies.
static void MotionRejectsInvalidRepeatingPolicies() {
    App app;
    Window window;
    window.app = &app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (!runtime) {
        ShellErrorClear(&error);
        return;
    }
    struct InvalidMotion {
        Str method;
        Str message;
    };
    const InvalidMotion cases[] = {
        {StrL("loop('opacity', {duration: 600})"),
         StrL("needs finite numbers for from and to")},
        {StrL("loop('opacity', {from: 0.4, to: 1, duration: 0})"),
         StrL("loop duration must be a finite positive number")},
        {StrL("frames([], 100)"), StrL("expects a non-empty array of strings")},
        {StrL("frames(['a'], 5)"), StrL("at least 16 milliseconds")},
        {StrL("spin(50)"), StrL("at least 100 milliseconds")},
    };
    for (const InvalidMotion& entry : cases) {
        Str source =
            fmt("import { View, div } from 'gpui'; "
                "export default class Pulse extends View { render() { "
                "return div().%s; } }",
                entry.method);
        ViewType* type =
            runtime->LoadSource(StrL("invalid-loop.js"), source, &error);
        ViewObject* object =
            type ? runtime->Instantiate(type, &window, &app, nullptr, &error)
                 : nullptr;
        RenderSnapshot* snapshot =
            object ? runtime->BuildSnapshot(object, &window, &app, {}, nullptr,
                                            &error)
                   : nullptr;
        utassert(!snapshot && StrContains(error.message, entry.message));
        if (snapshot) snapshot->Release();
        ViewObjectRelease(object);
        ViewTypeRelease(type);
        ShellErrorClear(&error);
    }
    runtime->Release();
    AppGlobalClear(&app);
}

// shell tests/render.rs: frames_and_spin_survive_the_script_render.
static void FramesAndSpinSurviveTheScriptRender() {
    App app;
    Window window;
    window.app = &app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(R"JS(
import { View, div, svg } from 'gpui';
export default class Busy extends View {
    render() {
        return div().child(div().frames(['a', 'b'], 80))
                    .child(svg('icons/loader.svg').spin(900));
    }
}
)JS");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("frames-spin.js"), source, &error)
                : nullptr;
    ViewObject* object =
        type ? runtime->Instantiate(type, &window, &app, nullptr, &error)
             : nullptr;
    RenderSnapshot* snapshot =
        object
            ? runtime->BuildSnapshot(object, &window, &app, {}, nullptr, &error)
            : nullptr;
    utassert(snapshot != nullptr);
    if (snapshot) {
        Arena* arena = ArenaNew();
        Str tree = snapshot->DebugTree(arena);
        utassert(StrContains(tree, StrL(":frames(80ms, a|b)")));
        utassert(StrContains(tree, StrL(":spin(900ms)")));
        ArenaDelete(arena);
        snapshot->Release();
    }
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

// shell tests/snapshot.rs: one simulated second of idle, inline spin,
// root-hosted spin and text frames, measured after the initial draw.
static void NativeRepeatingMotionCosts() {
    struct SpinnerCase {
        const char* element;
        int minMaterializations;
        int maxMaterializations;
        int minFrames;
    };
    const SpinnerCase cases[] = {
        {"div().child('idle')", 0, 0, 0},
        {"div().hover(el => el.opacity(0.9))"
         ".child(svg('icons/loader.svg').size(16).spin(1000))",
         25, 31, 25},
        {"div().child(svg('icons/loader.svg').size(16).spin(1000))", 0, 0, 25},
        {"div().id('dots').frames(['a', 'b', 'c', 'd'], 100)", 9, 11, 9},
    };
    for (const SpinnerCase& entry : cases) {
        App* app = TestAppNew();
        component::Init(app);
        ShellError error = {};
        ShellRuntime* runtime = ShellRuntime::New(app, &error);
        Str source =
            fmt("import { View, div, svg } from 'gpui'; "
                "export default class Busy extends View { render() { "
                "return %s; } }",
                Str(entry.element));
        ViewType* type =
            runtime ? runtime->LoadSource(StrL("repeat.js"), source, &error)
                    : nullptr;
        utassert(type != nullptr);
        if (type) {
            Entity<ScriptView> view = ScriptView::New(app, runtime, type);
            Entity<ShellRoot> root = ShellRoot::New(app, view.id);
            Window* win = TestWindowOpen(app, root, 120, 100, 1);
            TestRunUntilParked(app);
            RuntimeMetrics before = runtime->ReadMetrics();
            uint64_t frame = win->frameSeq;
            TestAdvanceClock(app, 1000);
            RuntimeMetrics after = runtime->ReadMetrics();
            uint64_t materializations =
                after.materializations - before.materializations;
            utassert(after.scriptRenders == before.scriptRenders);
            utassert(materializations >= (uint64_t)entry.minMaterializations &&
                     materializations <= (uint64_t)entry.maxMaterializations);
            utassert(win->frameSeq - frame >= (uint64_t)entry.minFrames);
        }
        ViewTypeRelease(type);
        if (runtime) runtime->Release();
        ShellErrorClear(&error);
        TestAppFree(app);
    }
}

// shell tests/render.rs: input_and_textarea_states_read_back_their_selection.
static void InputAndTextareaStatesReadBackTheirSelection() {
    App app;
    Window window;
    window.app = &app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(R"JS(
import { View, div } from 'gpui-kit';
import { InputState, TextareaState } from 'gpui-base';
const range = r => `${r.start}-${r.end}`;
export default class Format extends View {
    init() {
        this.title = InputState.new({value: '\u{1f642} bold'});
        this.body = TextareaState.new({value: 'one\ntwo'});
        this.caret = range(this.title.selected_range());
        this.title.set_selected_range({start: 3, end: 7});
        const picked = this.title.selected_range();
        this.picked = range(picked);
        this.title.replace(`**${this.title.value().slice(picked.start, picked.end)}**`);
        this.body.set_selected_range({start: 4, end: 7});
        this.lines = range(this.body.selected_range());
    }
    render() {
        return div().child(`caret ${this.caret} picked ${this.picked} after ${range(this.title.selected_range())} value ${this.title.value()} lines ${this.lines}`);
    }
}
)JS");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("selection.js"), source, &error)
                : nullptr;
    ViewObject* object =
        type ? runtime->Instantiate(type, &window, &app, nullptr, &error)
             : nullptr;
    RenderSnapshot* snapshot =
        object
            ? runtime->BuildSnapshot(object, &window, &app, {}, nullptr, &error)
            : nullptr;
    utassert(snapshot != nullptr);
    if (snapshot) {
        Arena* arena = ArenaNew();
        Str tree = snapshot->DebugTree(arena);
        utassert(
            StrContains(tree, StrL("caret 7-7 picked 3-7 after 11-11 value ")));
        utassert(StrContains(tree, StrL("**bold** lines 4-7")));
        ArenaDelete(arena);
        snapshot->Release();
    }
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static void RetainedScriptStateSurvivesFramesAndDispatchesEvents() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View } from 'gpui';\n"
        "import { v_flex, InputState, Input, SliderState, Slider, OtpState, "
        "OtpInput } from 'gpui-base';\n"
        "globalThis.retainedEvents = 0;\n"
        "export default class Main extends View {\n"
        "  init(props, cx) {\n"
        "    this.input = InputState.new({ value: 'first', placeholder: 'type' "
        "});\n"
        "    this.slider = SliderState.new({ min: 1, max: 1000, step: 1, "
        "scale: 'logarithmic', value: [10, 100] });\n"
        "    this.otp = OtpState.new(6, { value: '12' });\n"
        "    this.input.on('change', () => { globalThis.retainedEvents += 1; "
        "this.input.set_value('second'); });\n"
        "    globalThis.retainedSliderValue = this.slider.value();\n"
        "    this.slider.on('change', (value) => { "
        "globalThis.retainedSliderChange = value; });\n"
        "    this.slider.on('release', (value) => { globalThis.retainedEvents "
        "+= 10; globalThis.retainedSliderRelease = value; });\n"
        "    this.otp.on('complete', () => { globalThis.retainedEvents += 100; "
        "});\n"
        "    globalThis.retainedInput = this.input;\n"
        "  }\n"
        "  render(cx) { return v_flex().children([\n"
        "    Input.new(this.input), Slider.new(this.slider), "
        "OtpInput.new(this.otp)\n"
        "  ]); }\n"
        "}\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("retained-state.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    El* root =
        view.IsValid() ? EntityRender(&app, &window, frame, view.id) : nullptr;
    utassert(root != nullptr && !error.IsSet());
    utassert(runtime && runtime->LiveEntities() == 3);
    InputState* input = root && root->first ? root->first->input : nullptr;
    utassert(input != nullptr && StrEq(InputValue(input), StrL("first")));
    utassert(input && input->onChange.IsValid());
    if (input) {
        InputEvent changed = {InputEventKind::Change};
        ListenerCall(&app, &window, input->onChange, &changed);
    }
    utassert(runtime
                 ->Eval(StrL("if (globalThis.retainedEvents !== 1) throw new "
                             "Error('retained event was not dispatched')"),
                        StrL("retained-event-check.js"), &error));
    utassert(input && StrEq(InputValue(input), StrL("second")));
    El* sliderEl = root && root->first ? root->first->next : nullptr;
    SliderState* slider = sliderEl ? sliderEl->slider : nullptr;
    utassert(slider && slider->mapping.IsLogarithmic());
    if (slider) {
        utassertnear(slider->pctLo, 1.f / 3.f);
        utassertnear(slider->pctHi, 2.f / 3.f);
        SliderEvent changed = {SliderEventKind::Change, slider->value};
        ListenerCall(&app, &window, slider->onChange, &changed);
        SliderSetValue(slider, SliderSingle(20.f));
        SliderEvent released = {SliderEventKind::Release, slider->value};
        ListenerCall(&app, &window, slider->onChange, &released);
    }
    utassert(runtime->Eval(
        StrL("if (String(retainedSliderValue) !== '10,100' || "
             "!Array.isArray(retainedSliderChange) || "
             "String(retainedSliderChange) !== '10,100' || "
             "retainedSliderRelease !== 20 || retainedEvents !== 11) "
             "throw new Error('unexpected mapped slider event or value')"),
        StrL("mapped-slider-check.js"), &error));
    utassert(runtime->Eval(StrL("globalThis.retainedInput.release()"),
                           StrL("retained-release.js"), &error));
    utassert(runtime->LiveEntities() == 2);
    EntityDrop(&app, view.id);
    utassert(runtime->LiveEntities() == 0);
    ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static void NestedScriptViewsRetainUpdateRollbackAndRelease() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "import { Button, InputState } from 'gpui-base';\n"
        "globalThis.nestedAction = 'none';\n"
        "globalThis.nestedNext = undefined;\n"
        "class Leaf extends View {\n"
        "  init(props) { this.label = props.label; }\n"
        "  render(cx) { globalThis.nestedLeafRendered = this.label; return "
        "div().child(this.label); }\n"
        "}\n"
        "class Child extends View {\n"
        "  init(props, cx) {\n"
        "    this.label = props.label;\n"
        "    this.model = Array.from({ length: 12000 }, () => ({ value: 0 "
        "}));\n"
        "    this.leaf = cx.new(Leaf, { label: 'leaf' });\n"
        "  }\n"
        "  update(props) {\n"
        "    if (props.append) this.label += props.append;\n"
        "    else this.label = props.label;\n"
        "    if (props.fail) {\n"
        "      this.model[0].value = 1;\n"
        "      this.temporary = InputState.new({ value: 'temporary' });\n"
        "      throw new Error('nested update failed');\n"
        "    }\n"
        "  }\n"
        "  render(cx) {\n"
        "    globalThis.nestedRendered = this.label;\n"
        "    globalThis.nestedModelValue = this.model[0].value;\n"
        "    globalThis.nestedTemporary = Object.hasOwn(this, 'temporary');\n"
        "    return div().children([this.label, this.leaf]);\n"
        "  }\n"
        "}\n"
        "export default class Main extends View {\n"
        "  init(props, cx) { this.child = cx.new(Child, { label: 'one' }); }\n"
        "  render(cx) {\n"
        "    return div().children([\n"
        "      Button.new('nested-action').on_click(() => {\n"
        "        if (globalThis.nestedAction === 'release')\n"
        "          globalThis.nestedReleased = this.child.release();\n"
        "        else this.child.set_props(globalThis.nestedNext);\n"
        "      }),\n"
        "      this.child,\n"
        "    ]);\n"
        "  }\n"
        "}\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("nested-view.js"), source, &error)
                : nullptr;
    Entity<ScriptView> parent =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    window.frameArena = frame;
    El* root = parent.IsValid() ? EntityRender(&app, &window, frame, parent.id)
                                : nullptr;
    ScriptView* parentView = parent.Get(&app);
    shell::CallbackId callback =
        parentView ? FirstCallback(parentView->snapshot) : UINT64_MAX;
    utassert(root != nullptr && !error.IsSet());
    utassert(runtime && runtime->LiveNestedViews() == 2);
    utassert(callback != UINT64_MAX);
    utassert(
        runtime &&
        runtime->Eval(StrL("if (globalThis.nestedRendered !== 'one' || "
                           "globalThis.nestedLeafRendered !== 'leaf') throw "
                           "new Error('nested init props were not rendered')"),
                      StrL("nested-init-check.js"), &error));

    utassert(runtime &&
             runtime->Eval(StrL("globalThis.nestedNext = { label: 'two' }"),
                           StrL("nested-update-input.js"), &error));
    if (callback != UINT64_MAX) {
        ClickEvent click = {};
        runtime->DispatchClick(callback, click, &window, &app);
    }
    ArenaDelete(frame);
    frame = ArenaNew();
    window.frameArena = frame;
    root = EntityRender(&app, &window, frame, parent.id);
    utassert(root != nullptr);
    utassert(
        runtime &&
        runtime->Eval(StrL("if (globalThis.nestedRendered !== 'two') throw new "
                           "Error('set_props did not rebuild only the child')"),
                      StrL("nested-update-check.js"), &error));

    utassert(runtime &&
             runtime->Eval(
                 StrL("globalThis.nestedNext = { label: 'bad', fail: true }"),
                 StrL("nested-failure-input.js"), &error));
    if (callback != UINT64_MAX) {
        ClickEvent click = {};
        runtime->DispatchClick(callback, click, &window, &app);
    }
    utassert(runtime && runtime->LiveEntities() == 0);
    utassert(runtime && runtime->LiveNestedViews() == 2);
    utassert(runtime &&
             runtime->Eval(StrL("globalThis.nestedNext = { append: '!' }"),
                           StrL("nested-rollback-probe.js"), &error));
    if (callback != UINT64_MAX) {
        ClickEvent click = {};
        runtime->DispatchClick(callback, click, &window, &app);
    }
    ArenaDelete(frame);
    frame = ArenaNew();
    window.frameArena = frame;
    root = EntityRender(&app, &window, frame, parent.id);
    utassert(root != nullptr);
    utassert(runtime &&
             runtime->Eval(StrL("if (globalThis.nestedRendered !== 'two!' || "
                                "globalThis.nestedTemporary || "
                                "globalThis.nestedModelValue !== 1) "
                                "throw new Error('failed update did not roll "
                                "back own properties')"),
                           StrL("nested-rollback-check.js"), &error));

    utassert(runtime && runtime
                            ->Eval(StrL("globalThis.nestedAction = 'release'"),
                                   StrL("nested-release-input.js"), &error));
    if (callback != UINT64_MAX) {
        ClickEvent click = {};
        runtime->DispatchClick(callback, click, &window, &app);
    }
    utassert(runtime && runtime->LiveNestedViews() == 0);
    utassert(runtime &&
             runtime->Eval(StrL("if (globalThis.nestedReleased !== true) throw "
                                "new Error('release failed')"),
                           StrL("nested-release-check.js"), &error));
    EntityDrop(&app, parent.id);
    ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

// nested_view_lifecycle_tests
// a_script_catches_the_retained_entity_limit_of_a_view. C++ creates a nested
// view at cx.new rather than queueing it, so the limit is already a RangeError
// the script can catch, and a release makes room.
static void AScriptCatchesTheRetainedEntityLimitOfAView() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(R"JS(
import { div, View } from "gpui-kit";
class Child extends View { render() { return div(); } }
export default class Parent extends View {
  init(_props, cx) {
    this.first = cx.new(Child, {});
    this.handles = [];
    for (let i = 0; i < 9998; i++) this.handles.push(cx.focus_handle());
    this.last = cx.new(Child, {});
    let error;
    try { cx.new(Child, {}); } catch (thrown) { error = thrown; }
    if (!(error instanceof RangeError) || !error.message.includes("retained entity limit"))
      throw Error(`not refused: ${error}`);
    this.first.release();
    this.next = cx.new(Child, {});
  }
  render() { return div(); }
}
)JS");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("entity-limit.js"), source, &error)
                : nullptr;
    Entity<ScriptView> parent =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    window.frameArena = frame;
    El* root = parent.IsValid() ? EntityRender(&app, &window, frame, parent.id)
                                : nullptr;
    if (error.IsSet()) {
        fprintf(stderr, "entity limit: %.*s\n", len(error.message),
                error.message.s ? error.message.s : "");
    }
    utassert(root != nullptr && !error.IsSet());
    utassert(runtime && runtime->LiveEntities() == 9998);
    utassert(runtime && runtime->LiveNestedViews() == 2);
    ArenaDelete(frame);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
}

static void VirtualListsRenderOneVisibleBatch() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "import { v_virtual_list, VirtualListScrollHandle } from 'gpui-base';\n"
        "globalThis.virtualBatches = 0; globalThis.virtualClick = '';\n"
        "export default class Main extends View {\n"
        "  init(props, cx) { this.scroll = VirtualListScrollHandle.new(); }\n"
        "  render(cx) { return v_virtual_list('rows', 20, 24,\n"
        "    index => 'row-' + index,\n"
        "    range => { globalThis.virtualBatches += 1; const out = [];\n"
        "      for (let i = range.start; i < range.end; i++) "
        "out.push(div().child('row ' + i));\n"
        "      return out;\n"
        "    }).track_scroll(this.scroll).on_item_click(key => { "
        "globalThis.virtualClick = key; }); }\n"
        "}\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("virtual-list.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    window.paint.app = &app;
    window.paint.window = &window;
    El* root =
        view.IsValid() ? EntityRender(&app, &window, frame, view.id) : nullptr;
    if (root) LayoutEl(&window.paint, root, 0, 0, 300, 400, 14, Rgba{});
    utassert(root != nullptr && !error.IsSet());
    utassert(runtime
                 ->Eval(StrL("if (globalThis.virtualBatches !== 1) throw new "
                             "Error('virtual list did not render one range')"),
                        StrL("virtual-list-check.js"), &error));
    El* firstRow = root ? root->first : nullptr;
    utassert(firstRow && firstRow->listener.IsValid());
    if (firstRow && firstRow->listener.IsValid()) {
        ClickEvent click = {};
        ListenerCall(&app, &window, firstRow->listener, &click);
    }
    utassert(
        runtime->Eval(StrL("if (globalThis.virtualClick !== 'row-0') throw new "
                           "Error('virtual item key was not dispatched')"),
                      StrL("virtual-list-click-check.js"), &error));
    utassert(runtime->LiveEntities() == 1);
    EntityDrop(&app, view.id);
    utassert(runtime->LiveEntities() == 0);
    ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

// `list` and `uniform_list`: GPUI's own lazy lists, driven from script — the
// a_uniform_list_* and a_list_* tests of crates/shell/src/tests/render.rs.
// Upstream mounts the view in a 200px box and wheels it; here the tree is
// built, the list's own scroll listener is handed the offset a wheel would
// have produced, and the tree is built again.
struct LazyListFixture {
    App app;
    Window window;
    ShellError error = {};
    ShellRuntime* runtime = nullptr;
    Entity<ScriptView> view = {};
    Arena* frame = nullptr;
    El* root = nullptr;

    explicit LazyListFixture(Str source) {
        window.app = &app;
        window.paint.app = &app;
        window.paint.window = &window;
        component::Init(&app);
        runtime = ShellRuntime::New(&app, &error);
        ViewType* type =
            runtime ? runtime->LoadSource(StrL("rows.js"), source, &error)
                    : nullptr;
        if (type) view = ScriptView::New(&app, runtime, type);
        ViewTypeRelease(type);
    }

    ~LazyListFixture() {
        if (view.IsValid()) EntityDrop(&app, view.id);
        if (frame) ArenaDelete(frame);
        if (runtime) runtime->Release();
        ShellErrorClear(&error);
        AppGlobalClear(&app);
    }

    // One frame: the tree, laid out in the 300×400 box the script asks for.
    El* Draw() {
        if (frame) ArenaDelete(frame);
        frame = ArenaNew();
        root = view.IsValid() ? EntityRender(&app, &window, frame, view.id)
                              : nullptr;
        if (root) LayoutEl(&window.paint, root, 0, 0, 300, 400, 14, Rgba{});
        return root;
    }

    // v_flex > v_flex(h 200) > the list's scroll box.
    El* Box() { return root && root->first ? root->first->first : nullptr; }
    // The rows the box holds, bound in prePaint from the laid-out viewport.
    El* Row(int ix) {
        El* row = Box() ? Box()->first : nullptr;
        for (int i = 0; row && i < ix; i++) row = row->next;
        return row;
    }

    // What a wheel notch does: the box's own scroll listener is handed the
    // offset the window would have clamped to.
    void ScrollTo(float offset) {
        El* box = Box();
        utassert(box && box->onScroll.IsValid());
        if (!box || !box->onScroll.IsValid()) return;
        ScrollEvent event = {};
        event.id = box->scrollId;
        event.offsetY = offset;
        ListenerCall(&app, &window, box->onScroll, &event);
    }

    bool Check(Str script) {
        return runtime &&
               runtime->Eval(script, StrL("lazy-list-check.js"), &error);
    }
};

static const char kUniformListSource[] =
    "import { div, View, uniform_list } from 'gpui-kit';\n"
    "import { v_flex } from 'gpui-base';\n"
    "globalThis.uniformRange = [0, 0]; globalThis.uniformClicked = '';\n"
    "export default class Rows extends View {\n"
    "  render(cx) {\n"
    "    return v_flex().w(300).h(400).child(v_flex().h(200).child(\n"
    "      uniform_list('rows', 500, (index) => String(index), (range) => {\n"
    "        globalThis.uniformRange = [range.start, range.end];\n"
    "        const items = [];\n"
    "        for (let index = range.start; index < range.end; index++)\n"
    "          items.push(div().h(20).child('row ' + index));\n"
    "        return items;\n"
    "      }).on_item_click((key) => { globalThis.uniformClicked = key; })));\n"
    "  }\n"
    "}\n";

// Rows of two heights, so the list has to measure each one: a uniform guess
// from the first row would place every later row wrong.
static const char kMeasuredListSource[] =
    "import { div, View, list } from 'gpui-kit';\n"
    "import { v_flex } from 'gpui-base';\n"
    "globalThis.listLo = -1; globalThis.listHi = -1;\n"
    "globalThis.listClicked = '';\n"
    "export default class Rows extends View {\n"
    "  render(cx) {\n"
    "    return v_flex().w(300).h(400).child(v_flex().h(200).child(\n"
    "      list('rows', 500, (index) => String(index), (index) => {\n"
    "        if (globalThis.listLo < 0 || index < globalThis.listLo)\n"
    "          globalThis.listLo = index;\n"
    "        if (index > globalThis.listHi) globalThis.listHi = index;\n"
    "        return div().h(index % 2 === 0 ? 20 : 40).child('row ' + index);\n"
    "      }).on_item_click((key) => { globalThis.listClicked = key; })));\n"
    "  }\n"
    "}\n";

// A 200px box of 20px rows shows about ten of them, and scrolling moves which
// ten the script is asked for.
// shell tests/render.rs: a_virtual_list_scroll_handle_reports_its_position.
// The second child also exercises scroll.rs's overflow scrollbar mode.
static void AVirtualListScrollHandleReportsItsPosition() {
    App* app = TestAppNew();
    component::Init(app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(app, &error);
    Str source = StrL(R"JS(
import { View, div } from 'gpui';
import { v_flex, v_virtual_list, VirtualListScrollHandle } from 'gpui-base';
export default class Rows extends View {
    init() {
        const scroll = VirtualListScrollHandle.new();
        this.scroll = scroll;
        globalThis.readScroll = () => {
            const offset = scroll.offset();
            const content = scroll.content_size();
            const viewport = scroll.viewport_size();
            return `at ${offset.x},${offset.y} content ${content.width}x${content.height} viewport ${viewport.width}x${viewport.height}`;
        };
        globalThis.beforeLayout = readScroll();
    }
    render() {
        return v_flex().w(300).h(400)
            .child(v_flex().h(200).child(
                v_virtual_list('rows', 500, 20, index => String(index), range => {
                    const items = [];
                    for (let index = range.start; index < range.end; index++) {
                        items.push(div().h(20).child(`row ${index}`));
                    }
                    return items;
                }).track_scroll(this.scroll)
            ))
            .child(v_flex().id('always-scroll').h(100).w(100)
                .overflow_y_scrollbar().mode('always')
                .child(div().h(500).flex_shrink_0()));
    }
}
)JS");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("scroll-metrics.js"), source, &error)
                : nullptr;
    utassert(type != nullptr);
    if (type) {
        Entity<ScriptView> view = ScriptView::New(app, runtime, type);
        Window* win = TestWindowOpen(app, view, 300, 400);
        auto check = [&](Str expression, Str expected) {
            Str test = fmt("if (%s !== '%s') throw new Error(%s)", expression,
                           expected, expression);
            bool ok = runtime
                          ->Eval(test, StrL("check-scroll-metrics.js"), &error);
            if (!ok)
                fprintf(stderr, "scroll metric expected %.*s: %.*s\n",
                        len(expected), expected.s, len(error.message),
                        error.message.s);
            utassert(ok);
            ShellErrorClear(&error);
        };
        check(StrL("beforeLayout"), StrL("at 0,0 content 0x0 viewport 0x0"));
        check(StrL("readScroll()"),
              StrL("at 0,0 content 300x10000 viewport 300x200"));
        TestSimulateScrollWheel(win, {25, 25}, {0, -200});
        check(StrL("readScroll()"),
              StrL("at 0,200 content 300x10000 viewport 300x200"));
        bool modesMatch = false;
        for (const ScrollRect& scroll : win->paint.scrolls) {
            if (scroll.id == HashClickId(StrL("always-scroll"))) {
                modesMatch = scroll.mode == ScrollbarMode::Always;
                break;
            }
        }
        utassert(modesMatch);
    }
    ViewTypeRelease(type);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    TestAppFree(app);
}

// scroll.rs scrollable_on_both_axes_scrolls_each_of_them, from a script.
static void OverflowScrollbarScrollsBothAxes() {
    App* app = TestAppNew();
    component::Init(app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(app, &error);
    ViewType* type = runtime
                         ? runtime->LoadSource(StrL("both-axes.js"), StrL(R"JS(
import { View, div } from 'gpui';
export default class Both extends View {
    render() {
        return div().w(100).h(80).child(
            div().size_full().overflow_scrollbar().child(div().w(300).h(300)));
    }
}
)JS"),
                                               &error)
                         : nullptr;
    utassert(type != nullptr);
    if (type) {
        Entity<ScriptView> view = ScriptView::New(app, runtime, type);
        Window* win = TestWindowOpen(app, view, 300, 400);
        auto offsetIs = [&](float x, float y) {
            TestDraw(win);
            return len(win->paint.scrolls) == 1 &&
                   win->paint.scrolls[0].scrollX == x &&
                   win->paint.scrolls[0].scrollY == y;
        };
        utassert(offsetIs(0, 0));
        TestSimulateScrollWheel(win, {10, 10}, {0, -50});
        utassert(offsetIs(0, 50));
        TestSimulateScrollWheel(win, {10, 10}, {-40, 0});
        utassert(offsetIs(40, 50));
    }
    ViewTypeRelease(type);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    TestAppFree(app);
}

static void AUniformListDescribesOnlyTheVisibleWindowAndFollowsTheScroll() {
    LazyListFixture f{Str(kUniformListSource)};
    utassert(f.Draw() != nullptr && !f.error.IsSet());
    // An unscrolled list starts at its first item, and a 200px box of 20px
    // rows shows about ten of five hundred.
    utassert(f.Check(StrL(
        "if (globalThis.uniformRange[0] !== 0) throw new Error('start');\n"
        "if (globalThis.uniformRange[1] < 10 || globalThis.uniformRange[1] > "
        "13) throw new Error('end ' + globalThis.uniformRange[1]);\n"
        "globalThis.uniformEnd = globalThis.uniformRange[1];")));
    // Rows are twenty pixels tall, so the third one covers 40..60.
    El* third = f.Row(2);
    utassert(third && third->listener.IsValid());
    utassertnear(third ? third->y : -1.f, 40.f);
    utassertnear(third ? third->h : -1.f, 20.f);
    // Ten rows down. The script has to be asked again, with a different
    // range: that it is asked at all is the whole of what separates these
    // components from every other one, and that the range moves is what
    // makes them lists rather than a window onto the first screenful.
    f.ScrollTo(200);
    utassert(f.Draw() != nullptr && !f.error.IsSet());
    utassert(f.Check(StrL(
        "if (globalThis.uniformRange[0] !== 10) throw new Error('scrolled "
        "start ' + globalThis.uniformRange[0]);\n"
        "if (globalThis.uniformRange[1] <= globalThis.uniformEnd) throw new "
        "Error('scrolled end');")));
    utassert(f.Box() && f.Box()->scrollY == 200.f);
}

// Rows are twenty pixels tall and the list starts at the top of the window,
// so the third one covers 40..60 and its stable key is `2`.
static void AUniformListReportsWhichRowWasClicked() {
    LazyListFixture f{Str(kUniformListSource)};
    utassert(f.Draw() != nullptr && !f.error.IsSet());
    El* third = f.Row(2);
    utassert(third && third->listener.IsValid());
    if (third && third->listener.IsValid()) {
        ClickEvent click = {};
        ListenerCall(&f.app, &f.window, third->listener, &click);
    }
    utassert(f
                 .Check(StrL("if (globalThis.uniformClicked !== '2') throw new "
                             "Error('the click must arrive with the item\\'s "
                             "stable key: ' + globalThis.uniformClicked)")));
}

static void AListMeasuresEachItemAndFollowsTheScroll() {
    LazyListFixture f{Str(kMeasuredListSource)};
    utassert(f.Draw() != nullptr && !f.error.IsSet());
    // 20 + 40 + 20 + 40 + 20 + 40 + 20 fills the 200px box with seven rows,
    // and the list draws a short band past the fold so it has measured
    // ground to scroll into. A list that placed every row by the first one's
    // 20px would put eighteen in the same space.
    utassert(f.Check(
        StrL("if (globalThis.listLo !== 0) throw new Error('start');\n"
             "globalThis.listEnd = globalThis.listHi + 1;\n"
             "if (globalThis.listEnd < 7 || globalThis.listEnd > 13) throw new "
             "Error('a 200px box of alternating 20px and 40px rows shows about "
             "seven plus the overdraw band, not ' + globalThis.listEnd);\n"
             "globalThis.listLo = -1; globalThis.listHi = -1;")));
    // Alternating heights: row 0 covers 0..20, row 1 covers 20..60, row 2
    // covers 60..80.
    El* third = f.Row(2);
    utassertnear(third ? third->y : -1.f, 60.f);
    utassertnear(third ? third->h : -1.f, 20.f);
    f.ScrollTo(200);
    utassert(f.Draw() != nullptr && !f.error.IsSet());
    utassert(f.Check(
        StrL("if (globalThis.listHi + 1 <= globalThis.listEnd) throw new "
             "Error('the window must have moved down the collection: ends at "
             "' + (globalThis.listHi + 1) + ', was ' + globalThis.listEnd);")));
    // 200px of alternating rows is seven items; the window starts there, and
    // the rows before it stand in as one spacer of their height.
    utassert(f
                 .Check(StrL("if (globalThis.listLo !== 7) throw new Error('"
                             "scrolled start ' + globalThis.listLo)")));
    // Item 7 is odd, so 40px; there is no leading spacer.
    El* first = f.Row(0);
    utassertnear(first ? first->h : -1.f, 40.f);
}

static void TheSearchTriesTheLikelyPlacesFirstAndEveryIndexOnce() {
    ListKeySearch search;
    ListKeySearchInit(&search, 4, 20, 30);
    int first = ListKeySearchNext(&search);
    int second = ListKeySearchNext(&search);
    utassert(first == 4 && second == 14);
    bool seen[30] = {};
    seen[first] = true;
    seen[second] = true;
    int count = 2;
    for (int candidate = ListKeySearchNext(&search); candidate >= 0;
         candidate = ListKeySearchNext(&search)) {
        utassert(candidate < 30 && !seen[candidate]);
        seen[candidate] = true;
        count++;
    }
    utassert(count == 30);

    ListKeySearchInit(&search, 50, 60, 10);
    bool shrunk[10] = {};
    int shrunkCount = 0;
    for (int candidate = ListKeySearchNext(&search); candidate >= 0;
         candidate = ListKeySearchNext(&search)) {
        utassert(candidate < 10 && !shrunk[candidate]);
        shrunk[candidate] = true;
        shrunkCount++;
    }
    utassert(shrunkCount == 10);
}

// render.rs a_list_keeps_the_reader_on_their_item_when_the_count_changes.
// A hundred 20px rows in a 200px list, scrolled 150px so m7 is at the top
// with 10px of it past the fold.
static const char kTranscriptSource[] =
    "import { div, View, list } from 'gpui-kit';\n"
    "import { v_flex } from 'gpui-base';\n"
    "globalThis.rowKey = '';\n"
    "export default class Transcript extends View {\n"
    "  init() {\n"
    "    this.items = [];\n"
    "    for (let index = 0; index < 100; index++)\n"
    "      this.items.push('m' + index);\n"
    "    this.pages = 0;\n"
    "  }\n"
    "  control(label, change) {\n"
    "    return div().h(40).on_click((_event, cx) => {\n"
    "      change(); cx.notify();\n"
    "    }).child(label);\n"
    "  }\n"
    "  render(cx) {\n"
    "    return v_flex().w(300).h(400).child(v_flex().h(200).child(\n"
    "      list('rows', this.items.length,\n"
    "        (index) => this.items[index],\n"
    "        (index) => div().h(20).child(this.items[index]))\n"
    "      .on_item_click((key) => { globalThis.rowKey = key; })))\n"
    "      .child(this.control('older', () => {\n"
    "        const page = [];\n"
    "        for (let index = 0; index < 10; index++)\n"
    "          page.push('p' + this.pages + '-' + index);\n"
    "        this.pages += 1;\n"
    "        this.items = page.concat(this.items);\n"
    "      }))\n"
    "      .child(this.control('newer', () => {\n"
    "        this.items = this.items.concat(['m' + (this.items.length + "
    "1000)]);\n"
    "      }))\n"
    "      .child(this.control('take out m7', () => {\n"
    "        this.items = this.items.filter((key) => key !== 'm7');\n"
    "      }));\n"
    "  }\n"
    "}\n";

static El* NthEl(El* parent, int index) {
    El* child = parent ? parent->first : nullptr;
    for (int i = 0; child && i < index; i++) child = child->next;
    return child;
}

static void ClickEl(LazyListFixture* fixture, El* element) {
    utassert(element && element->listener.IsValid());
    if (!element || !element->listener.IsValid()) return;
    ClickEvent click = {};
    ListenerCall(&fixture->app, &fixture->window, element->listener, &click);
}

static bool RowKeyIs(LazyListFixture* fixture, El* row, const char* key) {
    ClickEl(fixture, row);
    char script[160];
    snprintf(script, sizeof(script),
             "if (globalThis.rowKey !== '%s') throw new Error('row ' + "
             "globalThis.rowKey);",
             key);
    return fixture->Check(Str(script));
}

// The first drawn row is the item at the top. 150px into 20px rows leaves
// 10px of it above the fold, so its box starts 10px before the list.
static void ExpectReading(LazyListFixture* fixture, const char* top,
                          const char* next) {
    El* list = fixture->Box();
    El* row = list ? list->first : nullptr;
    El* following = row ? row->next : nullptr;
    utassert(list && row && following);
    if (!list || !row || !following) return;
    utassertnear(row->y, list->y - 10.f);
    utassertnear(row->h, 20.f);
    utassertnear(following->y, list->y + 10.f);
    utassert(RowKeyIs(fixture, row, top));
    utassert(RowKeyIs(fixture, following, next));
}

// render.rs a_list_reports_its_visible_range_however_it_changed. A hundred
// 20px rows in a 200px list. The handler runs after the frame, so its
// notify is on screen the next time the tree is drawn.
static const char kReportingListSource[] =
    "import { div, View, list } from 'gpui-kit';\n"
    "import { Scrollbar, v_flex } from 'gpui-base';\n"
    "globalThis.reported = 'none';\n"
    "export default class Rows extends View {\n"
    "  init() { this.count = 100; }\n"
    "  render(cx) {\n"
    "    return v_flex().w(300).h(400).child(\n"
    "      v_flex().relative().h(200).child(\n"
    "        list('rows', this.count, (index) => 'r' + index, (index) =>\n"
    "          div().h(20).child('row ' + index))\n"
    "        .on_visible_range_change((range, count, cx) => {\n"
    "          globalThis.reported = range.start + '..' + range.end + ' of ' "
    "+\n"
    "            count;\n"
    "          cx.notify();\n"
    "        }))\n"
    "      "
    ".child(Scrollbar.vertical('rows').mode('always').absolute().inset_0()))\n"
    "    .child(div().h(40).on_click((_event, cx) => {\n"
    "      this.count += 1; cx.notify();\n"
    "    }).child('one more'));\n"
    "  }\n"
    "}\n";

static const char kReportingListPadSource[] =
    "import { div, View, list } from 'gpui-kit';\n"
    "import { v_flex } from 'gpui-base';\n"
    "globalThis.reported = 'none';\n"
    "export default class Rows extends View {\n"
    "  init() { this.count = 100; }\n"
    "  render(cx) {\n"
    "    return v_flex().w(300).h(400).child(\n"
    "      v_flex().h(200).child(\n"
    "        list('rows', this.count, (index) => 'r' + index, (index) =>\n"
    "          div().h(20).child('row ' + index))\n"
    "        .pt(20).on_visible_range_change((range, count, cx) => {\n"
    "          globalThis.reported = range.start + '..' + range.end + ' of ' "
    "+\n"
    "            count;\n"
    "          cx.notify();\n"
    "        })));\n"
    "  }\n"
    "}\n";

static const char kReportingListPadFullSource[] =
    "import { div, View, list } from 'gpui-kit';\n"
    "import { v_flex } from 'gpui-base';\n"
    "globalThis.reported = 'none';\n"
    "export default class Rows extends View {\n"
    "  init() { this.count = 100; }\n"
    "  render(cx) {\n"
    "    return v_flex().w(300).h(400).child(\n"
    "      v_flex().h(200).child(\n"
    "        list('rows', this.count, (index) => 'r' + index, (index) =>\n"
    "          div().h(20).child('row ' + index))\n"
    "        .pt(100).pb(100).on_visible_range_change((range, count, cx) => {\n"
    "          globalThis.reported = range.start + '..' + range.end + ' of ' "
    "+\n"
    "            count;\n"
    "          cx.notify();\n"
    "        })));\n"
    "  }\n"
    "}\n";

// The deferred handler's notify lands on a later frame. A few draws drain
// that post and the frame it asks for.
static void SettleList(LazyListFixture* fixture) {
    for (int i = 0; i < 4; i++) {
        fixture->Draw();
        ExecDrain();
    }
}

static bool ReportedIs(LazyListFixture* fixture, int start, int end,
                       int count) {
    char script[256];
    snprintf(script, sizeof(script),
             "if (globalThis.reported !== '%d..%d of %d') throw new Error("
             "'reported ' + globalThis.reported);",
             start, end, count);
    return fixture->Check(Str(script));
}

static void AListReportsItsVisibleRangeHoweverItChanged() {
    LazyListFixture fixture{Str(kReportingListSource)};
    SettleList(&fixture);
    utassert(!fixture.error.IsSet());
    utassert(ReportedIs(&fixture, 0, 10, 100));

    fixture.ScrollTo(100.f);
    SettleList(&fixture);
    utassert(ReportedIs(&fixture, 5, 15, 100));

    ClickEl(&fixture, NthEl(fixture.root, 1));
    SettleList(&fixture);
    utassert(ReportedIs(&fixture, 5, 15, 101));

    // A later position, the way a press on the track below the thumb jumps
    // the list without a wheel event. The harness hands the list the offset
    // that press would have produced.
    fixture.ScrollTo(400.f);
    SettleList(&fixture);
    utassert(ReportedIs(&fixture, 20, 30, 101));
}

// render.rs a_list_reports_only_items_visible_after_its_padding.
static void AListReportsOnlyItemsVisibleAfterItsPadding() {
    LazyListFixture padded{Str(kReportingListPadSource)};
    SettleList(&padded);
    utassert(!padded.error.IsSet());
    utassert(ReportedIs(&padded, 0, 9, 100));
    padded.ScrollTo(100.f);
    SettleList(&padded);
    utassert(ReportedIs(&padded, 5, 14, 100));
    padded.ScrollTo(110.f);
    SettleList(&padded);
    utassert(ReportedIs(&padded, 5, 15, 100));

    LazyListFixture filled{Str(kReportingListPadFullSource)};
    SettleList(&filled);
    utassert(!filled.error.IsSet());
    utassert(ReportedIs(&filled, 0, 0, 100));
}

// render.rs a_list_can_load_older_items_when_the_reader_reaches_the_top.
static const char kOlderPageSource[] =
    "import { div, View, list } from 'gpui-kit';\n"
    "import { v_flex } from 'gpui-base';\n"
    "globalThis.reported = 'none';\n"
    "globalThis.rowKey = '';\n"
    "export default class History extends View {\n"
    "  init() {\n"
    "    this.items = [];\n"
    "    for (let index = 0; index < 100; index++)\n"
    "      this.items.push('m' + index);\n"
    "    this.pages = 0;\n"
    "  }\n"
    "  render(cx) {\n"
    "    return v_flex().w(300).h(400).child(\n"
    "      v_flex().h(200).child(\n"
    "        list('rows', this.items.length,\n"
    "          (index) => this.items[index],\n"
    "          (index) => div().h(20).child(this.items[index]))\n"
    "        .on_item_click((key) => { globalThis.rowKey = key; })\n"
    "        .on_visible_range_change((range, count, cx) => {\n"
    "          globalThis.reported = range.start + '..' + range.end + ' of ' "
    "+\n"
    "            count;\n"
    "          if (range.start === 0) {\n"
    "            const page = [];\n"
    "            for (let index = 0; index < 10; index++)\n"
    "              page.push('p' + this.pages + '-' + index);\n"
    "            this.pages += 1;\n"
    "            this.items = page.concat(this.items);\n"
    "          }\n"
    "          cx.notify();\n"
    "        })));\n"
    "  }\n"
    "}\n";

static El* RowCovering(LazyListFixture* fixture, float yInBox) {
    El* list = fixture->Box();
    if (!list) return nullptr;
    float y = list->y + yInBox;
    for (El* row = list->first; row; row = row->next) {
        if (row->h > 0 && y >= row->y - 0.5f && y < row->y + row->h - 0.5f) {
            return row;
        }
    }
    return nullptr;
}

static float ListMaxOffset(LazyListFixture* fixture) {
    El* list = fixture->Box();
    if (!list) return 0;
    float most = list->contentH - list->h;
    return most > 0 ? most : 0;
}

// render.rs
// a_list_following_its_tail_stays_at_the_end_until_the_reader_scrolls_up. The
// transcript, plus a control that grows the last row, and the list following
// its tail.
static const char kTailSource[] =
    "import { div, View, list } from 'gpui-kit';\n"
    "import { v_flex } from 'gpui-base';\n"
    "globalThis.rowKey = '';\n"
    "export default class Transcript extends View {\n"
    "  init() {\n"
    "    this.items = [];\n"
    "    for (let index = 0; index < 100; index++)\n"
    "      this.items.push('m' + index);\n"
    "    this.pages = 0;\n"
    "    this.tall = '';\n"
    "  }\n"
    "  control(label, change) {\n"
    "    return div().h(40).on_click((_event, cx) => {\n"
    "      change(); cx.notify();\n"
    "    }).child(label);\n"
    "  }\n"
    "  render(cx) {\n"
    "    return v_flex().w(300).h(400).child(v_flex().h(200).child(\n"
    "      list('rows', this.items.length,\n"
    "        (index) => this.items[index],\n"
    "        (index) => div().h(this.items[index] === this.tall ? 60 : 20)\n"
    "          .child(this.items[index]))\n"
    "      .with_follow_mode('tail')\n"
    "      .on_item_click((key) => { globalThis.rowKey = key; })))\n"
    "      .child(this.control('older', () => {\n"
    "        const page = [];\n"
    "        for (let index = 0; index < 10; index++)\n"
    "          page.push('p' + this.pages + '-' + index);\n"
    "        this.pages += 1;\n"
    "        this.items = page.concat(this.items);\n"
    "      }))\n"
    "      .child(this.control('newer', () => {\n"
    "        this.items = this.items.concat(['m' + (this.items.length + "
    "1000)]);\n"
    "      }))\n"
    "      .child(this.control('take out m7', () => {\n"
    "        this.items = this.items.filter((key) => key !== 'm7');\n"
    "      }))\n"
    "      .child(this.control('grow the last', () => {\n"
    "        this.tall = this.items[this.items.length - 1];\n"
    "      }));\n"
    "  }\n"
    "}\n";

static void AListFollowingItsTailStaysAtTheEndUntilTheReaderScrollsUp() {
    LazyListFixture fixture{Str(kTailSource)};
    utassert(fixture.Draw() != nullptr && !fixture.error.IsSet());
    utassert(RowKeyIs(&fixture, RowCovering(&fixture, 195.f), "m99"));
    utassert(RowKeyIs(&fixture, RowCovering(&fixture, 5.f), "m90"));

    ClickEl(&fixture, NthEl(fixture.root, 2));
    utassert(fixture.Draw() != nullptr && !fixture.error.IsSet());
    utassert(RowKeyIs(&fixture, RowCovering(&fixture, 195.f), "m1100"));

    ClickEl(&fixture, NthEl(fixture.root, 4));
    utassert(fixture.Draw() != nullptr && !fixture.error.IsSet());
    utassert(RowKeyIs(&fixture, RowCovering(&fixture, 145.f), "m1100"));

    float most = ListMaxOffset(&fixture);
    fixture.ScrollTo(most - 60.f);
    utassert(fixture.Draw() != nullptr && !fixture.error.IsSet());
    El* reading = RowCovering(&fixture, 5.f);
    utassert(reading != nullptr);
    ClickEl(&fixture, reading);
    utassert(fixture.Check(StrL(
        "globalThis.reading = globalThis.rowKey;\n"
        "if (!globalThis.reading) throw new Error('no row at the top');")));
    ClickEl(&fixture, NthEl(fixture.root, 2));
    utassert(fixture.Draw() != nullptr && !fixture.error.IsSet());
    utassert(fixture
                 .Check(StrL("if (globalThis.rowKey !== '') {}\n"
                             "const top = globalThis.reading;\n"
                             "if (!top) throw new Error('lost the row');")));
    El* still = RowCovering(&fixture, 5.f);
    utassert(still != nullptr);
    ClickEl(&fixture, still);
    utassert(fixture.Check(StrL(
        "if (globalThis.rowKey !== globalThis.reading) throw new Error("
        "'pulled to ' + globalThis.rowKey + ' from ' + globalThis.reading);")));

    fixture.ScrollTo(ListMaxOffset(&fixture) + 1000.f);
    utassert(fixture.Draw() != nullptr && !fixture.error.IsSet());
    ClickEl(&fixture, NthEl(fixture.root, 2));
    utassert(fixture.Draw() != nullptr && !fixture.error.IsSet());
    utassert(RowKeyIs(&fixture, RowCovering(&fixture, 195.f), "m1102"));
}

// render.rs a_follow_mode_other_than_normal_or_tail_is_refused.
static void AFollowModeOtherThanNormalOrTailIsRefused() {
    LazyListFixture fixture{
        StrL("import { div, View, list } from 'gpui-kit';\n"
             "export default class Transcript extends View {\n"
             "  render() {\n"
             "    return list('rows', 1, () => 'only', () => div())\n"
             "      .with_follow_mode('bottom');\n"
             "  }\n"
             "}\n")};
    utassert(fixture.Draw() != nullptr);
    ScriptView* view = fixture.view.Get(&fixture.app);
    utassert(view && view->error.IsSet());
    utassert(view && StrContains(view->error.message,
                                 StrL("with_follow_mode(mode) expects")));
    utassert(view && StrContains(view->error.message, StrL("\"normal\"")));
    utassert(view && StrContains(view->error.message, StrL("\"tail\"")));
}

// render.rs a_list_reports_its_visible_range_while_following_its_tail.
static const char kReportingTailSource[] =
    "import { div, View, list } from 'gpui-kit';\n"
    "import { Scrollbar, v_flex } from 'gpui-base';\n"
    "globalThis.reported = 'none';\n"
    "export default class Rows extends View {\n"
    "  init() { this.count = 100; }\n"
    "  render(cx) {\n"
    "    return v_flex().w(300).h(400).child(\n"
    "      v_flex().relative().h(200).child(\n"
    "        list('rows', this.count, (index) => 'r' + index, (index) =>\n"
    "          div().h(20).child('row ' + index))\n"
    "        .with_follow_mode('tail')\n"
    "        .on_visible_range_change((range, count, cx) => {\n"
    "          globalThis.reported = range.start + '..' + range.end + ' of ' "
    "+\n"
    "            count;\n"
    "          cx.notify();\n"
    "        }))\n"
    "      "
    ".child(Scrollbar.vertical('rows').mode('always').absolute().inset_0()))\n"
    "    .child(div().h(40).on_click((_event, cx) => {\n"
    "      this.count += 1; cx.notify();\n"
    "    }).child('one more'));\n"
    "  }\n"
    "}\n";

static void AListReportsItsVisibleRangeWhileFollowingItsTail() {
    LazyListFixture fixture{Str(kReportingTailSource)};
    SettleList(&fixture);
    utassert(!fixture.error.IsSet());
    utassert(ReportedIs(&fixture, 90, 100, 100));

    ClickEl(&fixture, NthEl(fixture.root, 1));
    SettleList(&fixture);
    utassert(ReportedIs(&fixture, 91, 101, 101));

    fixture.ScrollTo(ListMaxOffset(&fixture) - 60.f);
    SettleList(&fixture);
    utassert(fixture.Check(
        StrL("{\n"
             "const seen = /^(\\d+)\\.\\.(\\d+) of "
             "(\\d+)$/.exec(globalThis.reported);\n"
             "if (!seen || Number(seen[2]) >= Number(seen[3])) throw new "
             "Error('still following ' + globalThis.reported);\n"
             "globalThis.rangeStart = Number(seen[1]);\n"
             "globalThis.rangeEnd = Number(seen[2]);\n"
             "}")));

    ClickEl(&fixture, NthEl(fixture.root, 1));
    SettleList(&fixture);
    utassert(fixture.Check(
        StrL("{\n"
             "const seen = /^(\\d+)\\.\\.(\\d+) of "
             "(\\d+)$/.exec(globalThis.reported);\n"
             "if (!seen || Number(seen[1]) !== globalThis.rangeStart || "
             "Number(seen[2]) !== globalThis.rangeEnd || Number(seen[3]) !== "
             "102) throw new Error('moved ' + globalThis.reported);\n"
             "}")));

    fixture.ScrollTo(ListMaxOffset(&fixture) + 1000.f);
    SettleList(&fixture);
    ClickEl(&fixture, NthEl(fixture.root, 1));
    SettleList(&fixture);
    utassert(ReportedIs(&fixture, 93, 103, 103));
}

static void AListCanLoadOlderItemsWhenTheReaderReachesTheTop() {
    LazyListFixture fixture{Str(kOlderPageSource)};
    SettleList(&fixture);
    utassert(!fixture.error.IsSet());
    utassert(ReportedIs(&fixture, 10, 20, 110));
    utassert(RowKeyIs(&fixture, fixture.Row(0), "m0"));

    // The page above is 200px and the list has measured 160 of it, so the
    // first step lands inside the page and the next one reaches its top.
    fixture.ScrollTo(60.f);
    SettleList(&fixture);
    fixture.ScrollTo(0.f);
    SettleList(&fixture);
    utassert(ReportedIs(&fixture, 10, 20, 120));
    utassert(RowKeyIs(&fixture, fixture.Row(0), "p0-0"));
}

static void AListKeepsTheReaderOnTheirItemWhenTheCountChanges() {
    LazyListFixture fixture{Str(kTranscriptSource)};
    utassert(fixture.Draw() != nullptr && !fixture.error.IsSet());
    fixture.ScrollTo(150.f);
    utassert(fixture.Draw() != nullptr && !fixture.error.IsSet());
    ExpectReading(&fixture, "m7", "m8");

    // Ten older items above. A splice that forgets the key shows p0-0.
    ClickEl(&fixture, NthEl(fixture.root, 1));
    utassert(fixture.Draw() != nullptr && !fixture.error.IsSet());
    ExpectReading(&fixture, "m7", "m8");

    ClickEl(&fixture, NthEl(fixture.root, 2));
    utassert(fixture.Draw() != nullptr && !fixture.error.IsSet());
    ExpectReading(&fixture, "m7", "m8");

    // The item at the top is gone, so the index stays and the next item
    // occupies it. Ten pixels of that item are still above the fold.
    ClickEl(&fixture, NthEl(fixture.root, 3));
    utassert(fixture.Draw() != nullptr && !fixture.error.IsSet());
    ExpectReading(&fixture, "m8", "m9");
}

static void AListReportsWhichItemWasClicked() {
    LazyListFixture f{Str(kMeasuredListSource)};
    utassert(f.Draw() != nullptr && !f.error.IsSet());
    El* third = f.Row(2);
    utassert(third && third->listener.IsValid());
    if (third && third->listener.IsValid()) {
        ClickEvent click = {};
        ListenerCall(&f.app, &f.window, third->listener, &click);
    }
    utassert(f
                 .Check(StrL("if (globalThis.listClicked !== '2') throw new "
                             "Error('the click must arrive with the item\\'s "
                             "stable key: ' + globalThis.listClicked)")));
}

// One budget covers every lazy list in a render, `list` and `uniform_list`
// included, and a list cannot be described from inside another's renderer.
static void LazyListsShareTheItemBudgetAndRefuseNesting() {
    LazyListFixture f(StrL(
        "import { div, View, list, uniform_list } from 'gpui-kit';\n"
        "globalThis.budgetError = ''; globalThis.nestError = '';\n"
        "export default class Rows extends View {\n"
        "  render(cx) {\n"
        "    try {\n"
        "      div().child(list('a', 600000, i => String(i), () => div()))\n"
        "        .child(uniform_list('b', 600000, i => String(i), () => []));\n"
        "    } catch (e) { globalThis.budgetError = String(e.message); }\n"
        "    return div().h(200).child(uniform_list('c', 3, i => String(i),\n"
        "      (range, cx) => { const out = [];\n"
        "        for (let i = range.start; i < range.end; i++) {\n"
        "          try { list('inner', 1, j => 'j', () => div()); }\n"
        "          catch (e) { globalThis.nestError = String(e.message); }\n"
        "          out.push(div().h(20).child('row ' + i)); }\n"
        "        return out; }));\n"
        "  }\n"
        "}\n"));
    utassert(f.Draw() != nullptr && !f.error.IsSet());
    utassert(f.Check(StrL(
        "if (!globalThis.budgetError.includes('lists in one render')) throw "
        "new Error('budget: ' + globalThis.budgetError);\n"
        "if (!globalThis.nestError.includes('item renderer')) throw new "
        "Error('nesting: ' + globalThis.nestError);")));
}

// select.rs (5f5ba08d): every_close_dismisses_before_it_closes, through the
// route the shell adds — the root's accessible activation. Closing runs
// on_dismiss, and runs it before the open state is asked to close, so a script
// that commits a pending value on dismissal can still read that value; the
// accessible activation used to open only, and a screen reader pressing the
// open control closed nothing.
static El* FindComboBox(El* e) {
    if (!e) return nullptr;
    if (e->accessibility.role == AccessibilityRole::ComboBox) return e;
    for (El* child = e->first; child; child = child->next) {
        if (El* found = FindComboBox(child)) return found;
    }
    return nullptr;
}

static void EveryCloseDismissesBeforeItCloses() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "import { Select } from 'gpui-base';\n"
        "globalThis.closing = [];\n"
        "export default class Main extends View {\n"
        "  init() { this.open = false; }\n"
        "  render(cx) { return Select.new('lang')\n"
        "    .open(this.open)\n"
        "    .on_open_change((open, cx) => { globalThis.closing.push(open ? "
        "'open' : 'close'); this.open = open; cx.notify(); })\n"
        "    .on_dismiss(() => globalThis.closing.push('dismiss'))\n"
        "    .child(div().child('Language')); }\n"
        "}\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("select.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    El* root =
        view.IsValid() ? EntityRender(&app, &window, frame, view.id) : nullptr;
    utassert(root != nullptr && !error.IsSet());
    El* select = FindComboBox(root);
    utassert(select && select->accessibilityDefault.IsValid());
    ClickEvent press = {};
    if (select)
        ListenerCall(&app, &window, select->accessibilityDefault, &press);
    // Opened: the script now describes an open select, whose activation
    // closes it — on_dismiss first.
    ArenaDelete(frame);
    frame = ArenaNew();
    root =
        view.IsValid() ? EntityRender(&app, &window, frame, view.id) : nullptr;
    select = FindComboBox(root);
    utassert(select && select->accessibility.expanded);
    utassert(select && select->accessibilityDefault.IsValid());
    if (select)
        ListenerCall(&app, &window, select->accessibilityDefault, &press);
    utassert(runtime && runtime
                            ->Eval(StrL("if (globalThis.closing.join(',') !== "
                                        "'open,dismiss,close') throw new "
                                        "Error(globalThis.closing.join(','))"),
                                   StrL("select-check.js"), &error));
    utassert(!error.IsSet());
    if (view.IsValid()) EntityDrop(&app, view.id);
    ArenaDelete(frame);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static void ShellSandboxWithholdsCompilersAndSharedPrototypeWrites() {
    ShellError error = {};
    ShellSetDevelopmentMode(false);
    ShellRuntime* runtime = ShellRuntime::New(nullptr, &error);
    utassert(runtime != nullptr && !error.IsSet());
    utassert(runtime && runtime
                            ->Eval(StrL("if (typeof eval !== 'undefined' || "
                                        "!Object.isFrozen(Object.prototype) || "
                                        "typeof std !== 'undefined') throw new "
                                        "Error('sandbox surface is open')"),
                                   StrL("sandbox-check.js"), &error));
    utassert(runtime && !runtime->Eval(StrL("new Function('return 1')()"),
                                       StrL("sandbox-function.js"), &error));
    utassert(error.IsSet() && StrContains(error.message, StrL("disabled")));
    ShellErrorClear(&error);
    if (runtime) runtime->Release();

    ShellSetDevelopmentMode(true);
    runtime = ShellRuntime::New(nullptr, &error);
    utassert(
        runtime &&
        runtime->Eval(
            StrL("if (eval('1 + 1') !== 2 || Function('return 3')() !== 3) "
                 "throw new Error('development compiler missing')"),
            StrL("development-mode.js"), &error));
    if (runtime) runtime->Release();
    ShellSetDevelopmentMode(false);
    ShellErrorClear(&error);
}

static void ShellSchedulerResumesPromisesInTaskScope() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "globalThis.taskEvents = 0;\n"
        "export default class Main extends View {\n"
        "  init(props, cx) {\n"
        "    this.once = cx.timer.after(1, cx => { taskEvents += 1; "
        "cx.notify(); });\n"
        "    globalThis.every = cx.timer.every(1, () => { taskEvents += 10; "
        "});\n"
        "    cx.sleep(1).then(() => { taskEvents += 100; });\n"
        "    cx.spawn(async cx => { await cx.sleep(1); taskEvents += 1000; "
        "cx.notify(); });\n"
        "  }\n"
        "  render(cx) { return div().child(String(taskEvents)); }\n"
        "}\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("scheduler.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    window.frameArena = frame;
    El* root =
        view.IsValid() ? EntityRender(&app, &window, frame, view.id) : nullptr;
    utassert(root != nullptr && !error.IsSet());
    utassert(runtime && runtime->LiveTasks() == 5);
    for (int i = 0; i < len(window.timers); i++) window.timers[i].dueAt = 0;
    WindowTimerTick(&window);
    utassert(runtime->Eval(StrL("if (taskEvents !== 1111) throw new "
                                "Error('task resumptions were not drained')"),
                           StrL("scheduler-result.js"), &error));
    utassert(runtime->LiveTasks() == 1);
    utassert(runtime->Eval(StrL("globalThis.every.cancel()"),
                           StrL("scheduler-cancel.js"), &error));
    utassert(runtime->LiveTasks() == 0);
    EntityDrop(&app, view.id);
    VecReset(window.timers);
    ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static void ShellStorageAndAuthorityFreeModulesWork() {
    const char* storagePath = "shell_storage_test.json";
    remove(storagePath);
    Capabilities granted;
    granted.Storage(true);
    PolicyUpdateDefaultCapabilities(granted);
    Str storageError;
    utassert(ShellSetStoragePath(Str(storagePath), &storageError));
    utassert(!storageError);
    ExecInit();

    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(nullptr, &error);
    utassert(runtime != nullptr && !error.IsSet());
    utassert(runtime &&
             runtime->Eval(
                 StrL("sessionStorage.setItem('temporary', 'yes');"
                      "localStorage.setItem('theme', 'dark');"
                      "if (sessionStorage.getItem('temporary') !== 'yes' || "
                      "localStorage.getItem('theme') !== 'dark' || "
                      "localStorage.length !== 1) "
                      "throw new Error('storage did not round trip')"),
                 StrL("storage.js"), &error));
    utassert(ExecWaitIdle(5000));

    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "import { Buffer } from 'buffer';\n"
        "import path from 'path';\n"
        "import { URL } from 'url';\n"
        "import os from 'os';\n"
        "if (Buffer.from('hello').toString('hex') !== '68656c6c6f') throw new "
        "Error('buffer');\n"
        "if (path.basename(path.join('a', 'b.txt')) !== 'b.txt') throw new "
        "Error('path');\n"
        "if (new URL('https://example.com/a?q=1').searchParams.get('q') !== "
        "'1') throw new Error('url');\n"
        "if (typeof os.platform() !== 'string' || !os.EOL) throw new "
        "Error('os');\n"
        "export default class Main extends View { render(cx) { return "
        "div().child('standard'); } }\n");
    ViewType* type = runtime ? runtime->LoadSource(StrL("standard-modules.js"),
                                                   source, &error)
                             : nullptr;
    utassert(type != nullptr && !error.IsSet());
    ViewTypeRelease(type);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    StrFree(storageError);

    FILE* stored = fopen(storagePath, "rb");
    utassert(stored != nullptr);
    if (stored) fclose(stored);
    remove(storagePath);
    Capabilities denied;
    PolicyUpdateDefaultCapabilities(denied);
}

struct StorageTestSettlement {
    int calls = 0;
    bool ok = false;
};

static void RecordStorageSettlement(StorageTestSettlement* state,
                                    StorageOutcome outcome) {
    state->calls++;
    state->ok = outcome.ok;
}

static void SettleStorageTestWaiters(Vec<StorageWaiter*>* ready,
                                     StorageOutcome outcome) {
    for (int i = 0; i < len(ready); i++) {
        StorageWaiter* waiter = (*ready)[i];
        Func1<StorageOutcome> settle = waiter->settle;
        delete waiter;
        settle.Call(outcome);
    }
    VecReset(*ready);
}

static void StorageAccountsForEscapesBeforeMutating() {
    Str path = StrL("shell_storage_size_test.json");
    PlatFileRemove(path);
    Storage storage(true);
    Str error;
    utassert(storage.SetPath(path, &error));
    char* value = (char*)Alloc(nullptr, kMaxStorageValueBytes);
    utassert(value != nullptr);
    if (!value) return;

    memset(value, 1, kMaxStorageValueBytes);
    utassert(storage.Set(StrL("a"), Str(value, kMaxStorageValueBytes), &error));
    memset(value, 'b', kMaxStorageValueBytes);
    utassert(storage.Set(StrL("b"), Str(value, kMaxStorageValueBytes), &error));
    // Three one-byte keys, their separators and quotes take 22 bytes.
    int lastBytes = kMaxStorageValueBytes - 22;
    utassert(storage.Set(StrL("c"), Str(value, lastBytes), &error));
    uint64_t revision = storage.Revision();
    utassert(!storage.Set(StrL("c"), Str(value, lastBytes + 1), &error));
    utassert(storage.Revision() == revision &&
             len(storage.Get(StrL("c"))) == lastBytes);
    Free(nullptr, value);

    StorageWrite write;
    utassert(storage.BeginWrite(&write, &error));
    utassert(len(write.body) == kMaxStorageBytes);
    storage.FinishWrite(write.revision, true, nullptr);
    write.Free();

    utassert(storage.Remove(StrL("b"), &error));
    utassert(storage.Clear(&error));
    const char keyBytes[] = {'k', '\0', '"'};
    Str key = Str(keyBytes, (int)sizeof(keyBytes));
    const char valueBytes[] = {'a', '\n', '\b', '\f', '\0'};
    Str escaped = Str(valueBytes, (int)sizeof(valueBytes));
    utassert(storage.Set(key, escaped, &error));
    utassert(storage.Set(StrL(""), StrL("empty key"), &error));
    utassert(storage.BeginWrite(&write, &error));
    utassert(StrEq(
        write.body,
        StrL("{\"k\\u0000\\\"\":\"a\\n\\b\\f\\u0000\",\"\":\"empty key\"}")));
    utassert(StoragePersist(write, &error));
    storage.FinishWrite(write.revision, true, nullptr);
    write.Free();
    Storage loaded(true);
    utassert(loaded.SetPath(path, &error));
    utassert(StrEq(loaded.Get(key), escaped));
    utassert(StrEq(loaded.Get(StrL("")), StrL("empty key")));
    utassert(loaded.Remove(key, &error));
    utassert(loaded.BeginWrite(&write, &error));
    utassert(StrEq(write.body, StrL("{\"\":\"empty key\"}")));
    write.Free();
    for (int i = 0; i < 40; i++) {
        utassert(loaded.Set(fmt("key-%d", i), StrL("indexed"), &error));
    }
    utassert(StrEq(loaded.Key(40), StrL("key-39")));
    utassert(loaded.Remove(StrL("key-13"), &error));
    utassert(loaded.Set(StrL("key-39"), StrL("updated"), &error));
    utassert(StrEq(loaded.Get(StrL("key-39")), StrL("updated")));
    utassert(StrEq(loaded.Key(14), StrL("key-14")));
    utassert(!loaded.Get(StrL("key-13")));
    StrFree(error);
    PlatFileRemove(path);
}

static void ShellStorageWritesRevisionsInOrderAndFlushes() {
    remove("shell_storage_queue_test.json");
    Storage storage(true);
    Str storageError;
    utassert(
        storage.SetPath(StrL("shell_storage_queue_test.json"), &storageError));
    utassert(storage.Set(StrL("revision"), StrL("one"), &storageError));
    StorageWrite first;
    utassert(storage.BeginWrite(&first, &storageError));
    utassert(first.revision == 1 && storage.HasWriteInFlight() &&
             StrContains(first.body, StrL("one")));
    utassert(storage.Set(StrL("revision"), StrL("two"), &storageError));

    StorageTestSettlement settlement;
    StorageWaiter* waiter = nullptr;
    bool immediate = false;
    utassert(storage.Wait(MkFunc1(RecordStorageSettlement, &settlement),
                          &waiter, &immediate, &storageError));
    utassert(waiter != nullptr && !immediate && settlement.calls == 0);
    Vec<StorageWaiter*> ready;
    storage.FinishWrite(first.revision, true, &ready);
    utassert(len(ready) == 0 && storage.IsDirty());
    first.Free();

    StorageWrite second;
    utassert(storage.BeginWrite(&second, &storageError));
    utassert(second.revision == 2 && StrContains(second.body, StrL("two")));
    storage.FinishWrite(second.revision, true, &ready);
    SettleStorageTestWaiters(&ready, StorageOutcome{true, {}});
    utassert(settlement.calls == 1 && settlement.ok && !storage.IsDirty());
    second.Free();

    StorageWaiter* already = nullptr;
    immediate = false;
    utassert(storage.Wait(MkFunc1(RecordStorageSettlement, &settlement),
                          &already, &immediate, &storageError));
    utassert(immediate && already == nullptr);

    utassert(storage.Set(StrL("revision"), StrL("three"), &storageError));
    StorageWrite failed;
    utassert(storage.BeginWrite(&failed, &storageError));
    StorageTestSettlement failedSettlement;
    utassert(storage.Wait(MkFunc1(RecordStorageSettlement, &failedSettlement),
                          &waiter, &immediate, &storageError));
    utassert(!immediate && waiter != nullptr);
    storage.FinishWrite(failed.revision, false, &ready);
    SettleStorageTestWaiters(&ready, StorageOutcome{false, StrL("disk full")});
    utassert(failedSettlement.calls == 1 && !failedSettlement.ok);
    failed.Free();
    StorageWrite parked;
    utassert(storage.BeginWrite(&parked, &storageError));
    utassert(parked.revision == 0 && storage.IsDirty());
    StorageTestSettlement retrySettlement;
    utassert(storage.Wait(MkFunc1(RecordStorageSettlement, &retrySettlement),
                          &waiter, &immediate, &storageError));
    utassert(!immediate && waiter != nullptr);
    utassert(storage.BeginWrite(&parked, &storageError));
    utassert(parked.revision == 3);
    storage.FinishWrite(parked.revision, true, &ready);
    SettleStorageTestWaiters(&ready, StorageOutcome{true, {}});
    utassert(retrySettlement.calls == 1 && retrySettlement.ok &&
             !storage.IsDirty());
    parked.Free();

    // A write the executor refused settles its waiters as failed and leaves
    // nothing in flight; a flush() waiting on it does not hang.
    utassert(storage.Set(StrL("revision"), StrL("four"), &storageError));
    StorageWrite aborted;
    utassert(storage.BeginWrite(&aborted, &storageError));
    utassert(aborted.revision == 4 && storage.HasWriteInFlight());
    StorageTestSettlement abortedSettlement;
    utassert(storage.Wait(MkFunc1(RecordStorageSettlement, &abortedSettlement),
                          &waiter, &immediate, &storageError));
    utassert(!immediate && waiter != nullptr);
    storage.AbortWrite(aborted.revision, &ready);
    utassert(len(ready) == 1 && !storage.HasWriteInFlight());
    SettleStorageTestWaiters(&ready, StorageOutcome{false, StrL("refused")});
    utassert(abortedSettlement.calls == 1 && !abortedSettlement.ok);
    aborted.Free();
    // Removing a key that is not there is not a change to write.
    uint64_t before = storage.Revision();
    utassert(storage.Remove(StrL("never-set"), &storageError));
    utassert(storage.Revision() == before);
    StrFree(storageError);

    const char* path = "shell_storage_flush_test.json";
    remove(path);
    Capabilities granted;
    granted.Storage(true);
    PolicyUpdateDefaultCapabilities(granted);
    utassert(ShellSetStoragePath(Str(path), &storageError));
    App app;
    Window window;
    window.app = &app;
    VecAppend(app.windows, &window);
    component::Init(&app);
    ExecInit();
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "globalThis.storageFlush = 'pending';\n"
        "export default class Main extends View {\n"
        "  init(props, cx) { cx.spawn(async cx => { "
        "localStorage.setItem('revision', 'final'); await "
        "localStorage.flush(); storageFlush = 'flushed'; cx.notify(); }); }\n"
        "  render(cx) { return div().child(storageFlush); }\n"
        "}\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("storage-flush.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    window.frameArena = frame;
    El* root =
        view.IsValid() ? EntityRender(&app, &window, frame, view.id) : nullptr;
    utassert(root != nullptr && !error.IsSet());
    utassert(ShellSettle(runtime, 5000));
    utassert(runtime && runtime->Eval(StrL("if (storageFlush !== 'flushed') "
                                           "throw new Error(storageFlush)"),
                                      StrL("storage-flush-result.js"), &error));
    FILE* file = fopen(path, "rb");
    utassert(file != nullptr);
    if (file) fclose(file);
    EntityDrop(&app, view.id);
    app.windows.len = 0;
    ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
    remove(path);
    StrFree(storageError);
    Capabilities denied;
    PolicyUpdateDefaultCapabilities(denied);
}

// A batch file runs through cmd.exe, which would read `&` in an argument
// as a second command. Rust's std refuses such arguments; so does this.
static void ShellProcessRefusesUnsafeBatchArguments() {
#if GPUI_OS_WINDOWS
    char dir[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, dir);
    TempStr script = fmt("%sgpui_batch_args_test.cmd", Str(dir));
    FILE* f = fopen(script.s, "wb");
    utassert(f != nullptr);
    if (!f) return;
    fputs("@echo arg=%1\n", f);
    fclose(f);

    ProcessOutput output;
    Str processError;
    Str safe[] = {StrL("hello-world")};
    utassert(
        ProcessRunBounded(script, safe, 1, nullptr, &output, &processError));
    utassert(!processError && output.code == 0);
    utassert(StrEq(StrTrimAscii(output.out), StrL("arg=hello-world")));
    output.Free();

    for (const char* bad :
         {"x&calc", "a|b", "100%", "\"q\"", "a^b", "line\nbreak"}) {
        Str args[] = {Str(bad)};
        utassert(!ProcessRunBounded(script, args, 1, nullptr, &output,
                                    &processError));
        utassert(processError.s != nullptr);
        output.Free();
        StrFree(processError);
        processError = {};
    }
    remove(script.s);
#endif
}

static void ShellProcessRunIsBoundedAndPromiseBased() {
#if GPUI_OS_WINDOWS
    Str args[] = {StrL("/D"), StrL("/C"),
                  StrL("echo out & echo err 1>&2 & exit /B 7")};
    ProcessCancellation cancellation;
    ProcessOutput output;
    Str processError;
    utassert(ProcessRunBounded(StrL("cmd.exe"), args, 3, &cancellation, &output,
                               &processError));
    utassert(!processError && output.code == 7);
    utassert(StrEq(StrTrimAscii(output.out), StrL("out")) &&
             StrEq(StrTrimAscii(output.err), StrL("err")));
    output.Free();
    StrFree(processError);

    App app;
    Window window;
    window.app = &app;
    VecAppend(app.windows, &window);
    component::Init(&app);
    ExecInit();
    Str commands[] = {StrL("cmd.exe")};
    ExecuteGrant execute = ExecuteGrant::Allowed(commands, 1);
    Capabilities granted;
    granted.SetExecute(execute);
    PolicyUpdateDefaultCapabilities(granted);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "import process from 'process';\n"
        "globalThis.processResult = 'pending';\n"
        "export default class Main extends View {\n"
        "  init(props, cx) { cx.spawn(async cx => {\n"
        "    const result = await process.run('cmd.exe', ['/D', '/C', 'echo "
        "jsout & echo jserr 1>&2 & exit /B 9']);\n"
        "    processResult = "
        "`${result.code}|${result.stdout.trim()}|${result.stderr.trim()}`; "
        "cx.notify();\n"
        "  }); }\n"
        "  render(cx) { return div().child(processResult); }\n"
        "}\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("process-run.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    window.frameArena = frame;
    El* root =
        view.IsValid() ? EntityRender(&app, &window, frame, view.id) : nullptr;
    utassert(root != nullptr && !error.IsSet());
    utassert(ShellSettle(runtime, 5000));
    utassert(runtime &&
             runtime->Eval(StrL("if (processResult !== '9|jsout|jserr') throw "
                                "new Error(processResult)"),
                           StrL("process-result.js"), &error));
    EntityDrop(&app, view.id);
    app.windows.len = 0;
    ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
    Capabilities denied;
    PolicyUpdateDefaultCapabilities(denied);
#endif
}

static void ShellFilesystemUsesGrantedHandleRelativePaths() {
#if GPUI_OS_WASM
    FsResult unavailable;
    Str unavailableError;
    utassert(!FsRun(FsOperation::Read, StrL("application"), StrL("note.txt"),
                    {}, false, &unavailable, &unavailableError));
    utassert(StrContains(unavailableError, StrL("unavailable in a browser")));
    unavailable.Free();
    StrFree(unavailableError);
    unavailableError = {};
    utassert(!FsRename(StrL("application"), StrL("note.txt"),
                       StrL("application"), StrL("renamed.txt"),
                       &unavailableError));
    utassert(StrContains(unavailableError, StrL("unavailable in a browser")));
    StrFree(unavailableError);
    return;
#endif
    const char* rootName = "shell_fs_test_root";
#if GPUI_OS_WINDOWS
    RemoveDirectoryA(rootName);
#else
    rmdir(rootName);
#endif
    FsResult result;
    Str fsError;
    utassert(FsRun(FsOperation::MakeDirectory, Str(rootName),
                   StrL("nested/child"), {}, true, &result, &fsError));
    utassert(FsRun(FsOperation::Write, Str(rootName),
                   StrL("nested/child/note.txt"), StrL("hello"), false, &result,
                   &fsError));
    utassert(FsRun(FsOperation::Read, Str(rootName),
                   StrL("nested/child/note.txt"), {}, false, &result,
                   &fsError));
    utassert(StrEq(result.bytes, StrL("hello")));
    utassert(FsRun(FsOperation::ReadDirectory, Str(rootName),
                   StrL("nested/child"), {}, false, &result, &fsError));
    utassert(len(result.entries) == 1 &&
             StrEq(result.entries[0].name, StrL("note.txt")) &&
             !result.entries[0].isDirectory);
    utassert(FsRun(FsOperation::Exists, Str(rootName),
                   StrL("nested/child/note.txt"), {}, false, &result,
                   &fsError) &&
             result.exists);
    utassert(FsRun(FsOperation::Stat, Str(rootName),
                   StrL("nested/child/note.txt"), {}, false, &result,
                   &fsError));
    utassert(result.hasStats && result.isFile && !result.isDirectory &&
             !result.isSymbolicLink && result.size == 5);
    utassert(FsRename(Str(rootName), StrL("nested/child/note.txt"),
                      Str(rootName), StrL("nested/child/renamed.txt"),
                      &fsError));
    utassert(!fsError);
    utassert(FsRun(FsOperation::Exists, Str(rootName),
                   StrL("nested/child/renamed.txt"), {}, false, &result,
                   &fsError) &&
             result.exists);
    utassert(FsRun(FsOperation::RemoveFile, Str(rootName),
                   StrL("nested/child/renamed.txt"), {}, false, &result,
                   &fsError));
    utassert(FsRun(FsOperation::RemoveDirectory, Str(rootName),
                   StrL("nested/child"), {}, false, &result, &fsError));
    utassert(FsRun(FsOperation::RemoveDirectory, Str(rootName), StrL("nested"),
                   {}, false, &result, &fsError));
    result.Free();
    StrFree(fsError);
#if GPUI_OS_WINDOWS
    utassert(RemoveDirectoryA(rootName) != 0);
#else
    utassert(rmdir(rootName) == 0);
#endif

    const char* jsRoot = "shell_fs_js_test_root";
#if GPUI_OS_WINDOWS
    RemoveDirectoryA(jsRoot);
#else
    rmdir(jsRoot);
#endif
    Capabilities granted;
    granted.AddReadRoot(Str(jsRoot)).AddWriteRoot(Str(jsRoot));
    PolicyUpdateDefaultCapabilities(granted);
    App app;
    Window window;
    window.app = &app;
    VecAppend(app.windows, &window);
    component::Init(&app);
    ExecInit();
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "import fs from 'fs/promises';\n"
        "globalThis.fsResult = 'pending';\n"
        "export default class Main extends View {\n"
        "  init(props, cx) { cx.spawn(async cx => {\n"
        "    await fs.mkdir('nested', { recursive: true });\n"
        "    await fs.writeFile('nested/note.txt', 'hello');\n"
        "    const text = await fs.readFile('nested/note.txt', 'utf8');\n"
        "    const entries = await fs.readdir('nested', { withFileTypes: true "
        "});\n"
        "    const exists = await fs.exists('nested/note.txt');\n"
        "    fsResult = "
        "`${text}|${entries[0].name}|${entries[0].isDirectory()}|${exists}`;\n"
        "    await fs.unlink('nested/note.txt'); await fs.rmdir('nested'); "
        "cx.notify();\n"
        "  }); }\n"
        "  render(cx) { return div().child(fsResult); }\n"
        "}\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("filesystem.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    window.frameArena = frame;
    El* root =
        view.IsValid() ? EntityRender(&app, &window, frame, view.id) : nullptr;
    utassert(root != nullptr && !error.IsSet());
    utassert(ShellSettle(runtime, 10000));
    utassert(runtime &&
             runtime->Eval(StrL("if (fsResult !== 'hello|note.txt|false|true') "
                                "throw new Error(fsResult)"),
                           StrL("filesystem-result.js"), &error));
    EntityDrop(&app, view.id);
    app.windows.len = 0;
    ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
#if GPUI_OS_WINDOWS
    utassert(RemoveDirectoryA(jsRoot) != 0);
#else
    utassert(rmdir(jsRoot) == 0);
#endif
    Capabilities denied;
    PolicyUpdateDefaultCapabilities(denied);
}

static void ShellAssetsStayInsideTheApplicationRoot() {
#if GPUI_OS_WASM
    // Browser assets are the build's preloaded MEMFS snapshot, not roots a
    // shell script may install or mutate at runtime.
    return;
#endif
    const char* rootName = "shell_asset_test_root";
#if GPUI_OS_WINDOWS
    RemoveDirectoryA(rootName);
#else
    rmdir(rootName);
#endif
    FsResult fs;
    Str error;
    utassert(FsRun(FsOperation::MakeDirectory, Str(rootName), StrL("icons"), {},
                   false, &fs, &error));
    utassert(FsRun(FsOperation::Write, Str(rootName), StrL("icons/check.svg"),
                   StrL("<svg/>"), false, &fs, &error));
    AssetsClear();
    {
        AppAssets assets{Str(rootName)};
        utassert(assets.Install());
        Vec<uint8_t> bytes;
        utassert(AssetsLoad(StrL("icons/check.svg"), &bytes));
        utassert(StrEq(Str((char*)bytes.els, len(bytes)), StrL("<svg/>")));
        VecReset(bytes);
        Str relative;
        utassert(!assets.Resolve(StrL("../secret.svg"), &relative, &error));
        StrFree(error);
        error = {};
        Vec<Str> names;
        utassert(assets.List(StrL("icons"), &names, &error));
        utassert(len(names) == 1 && StrEq(names[0], StrL("check.svg")));
        for (int i = 0; i < len(names); i++) StrFree(names[i]);
        VecReset(names);
    }
    utassert(AssetsRootCount() == 0);
    utassert(FsRun(FsOperation::RemoveFile, Str(rootName),
                   StrL("icons/check.svg"), {}, false, &fs, &error));
    utassert(FsRun(FsOperation::RemoveDirectory, Str(rootName), StrL("icons"),
                   {}, false, &fs, &error));
    fs.Free();
    StrFree(error);
#if GPUI_OS_WINDOWS
    utassert(RemoveDirectoryA(rootName) != 0);
#else
    utassert(rmdir(rootName) == 0);
#endif
}

static void ShellCryptoAndCompressionMatchStandardRuntime() {
    static const uint8_t expected[32] = {
        0xce, 0x63, 0x5c, 0x4e, 0xab, 0xff, 0x5e, 0x4f, 0x56, 0xdb, 0xa8,
        0xfb, 0x1e, 0x39, 0xca, 0x23, 0x55, 0x30, 0xaa, 0x2b, 0x6b, 0x18,
        0x53, 0x3e, 0xef, 0x1a, 0xf3, 0x86, 0x20, 0x16, 0xc5, 0x77,
    };
    uint8_t digest[32];
    Sha256(StrL("shell"), digest);
    utassert(memcmp(digest, expected, sizeof(expected)) == 0);

    for (int gzip = 0; gzip < 2; gzip++) {
        Str compressed;
        Str inflated;
        Str compressionError;
        utassert(ZlibDeflate(StrL("stored compression round trip"), gzip != 0,
                             &compressed, &compressionError));
        utassert(!compressionError && len(compressed) > 0);
        utassert(
            ZlibInflate(compressed, gzip != 0, &inflated, &compressionError));
        utassert(!compressionError &&
                 StrEq(inflated, StrL("stored compression round trip")));
        compressed.s[len(compressed) - 1] ^= 1;
        utassert(
            !ZlibInflate(compressed, gzip != 0, &inflated, &compressionError));
        utassert(compressionError);
        StrFree(compressionError);
        StrFree(inflated);
        StrFree(compressed);
    }

    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(nullptr, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "import { Buffer } from 'buffer';\n"
        "import { createHash, randomBytes, randomUUID, webcrypto } from "
        "'crypto';\n"
        "import { deflateSync, inflateSync, gzipSync, gunzipSync } from "
        "'zlib';\n"
        "const input = Buffer.from('shell', 'utf8');\n"
        "if (inflateSync(deflateSync(input)).toString() !== 'shell') throw new "
        "Error('deflate');\n"
        "if (gunzipSync(gzipSync(input)).toString() !== 'shell') throw new "
        "Error('gzip');\n"
        "if (createHash('sha256').update(input).digest('hex') !== "
        "'ce635c4eabff5e4f56dba8fb1e39ca235530aa2b6b18533eef1af3862016c577') "
        "throw new Error('sha256');\n"
        "if (Buffer.from(await webcrypto.subtle.digest('SHA-256', "
        "input)).toString('hex') !== "
        "'ce635c4eabff5e4f56dba8fb1e39ca235530aa2b6b18533eef1af3862016c577') "
        "throw new Error('subtle.digest');\n"
        "if (inflateSync(Buffer.from('7801cb48cdc9c957c8402701680308b1', "
        "'hex')).toString() !== 'hello hello hello hello') throw new "
        "Error('fixed Huffman');\n"
        "const words = "
        "['alpha','bravo','charlie','delta','echo','foxtrot','golf','hotel','"
        "india','juliet','kilo','lima','mike','november','oscar','papa','"
        "quebec','romeo','sierra','tango','uniform','victor','whiskey','xray','"
        "yankee','zulu'];\n"
        "let seed = 1, text = ''; for (let i = 0; i < 1000; i++) { seed = "
        "(Math.imul(seed, 1664525) + 1013904223) >>> 0; text += words[seed % "
        "words.length] + ' '; } text = text.slice(0, 1000);\n"
        "const dynamic = "
        "Buffer.from('"
        "789c6d526d76843008bc0a57635d5c53a3d818eddad3f795011b7dfd978f61981998d2"
        "283468954c6b9252983eb69ca4523770c949e85df820e906c5e9e07914a19c2626cecb"
        "c0f4bde58dbe86b48e72d09ebaaa2550bdbe6bd11ad75977991e52e8a5b90fe836a75e"
        "cb4495e797a211e404e5c20b539a9fc95bb9cce6d9c404fc5178d700798fcf4d1ed201"
        "37fd1a0e6161d27171f5080cfa945cbdaae824da1e43bb119b29a021ebb43ba61ca674"
        "edb8c087bd426d680f5940c5cd320110895bbbd0fa7fcd657a21131c1e8669009fbb37"
        "03a7687c612a4110ec4e716f76d1854ae36cb523a030ec41fb7ed848a357933bea83b8"
        "9982b9b31ced84d82fcb7cddc76a9a5c3d70f7d5345e9785488dba19ae1dcdaad7de01"
        "defa9eced9c2ffadeccf8693c1dd75996d01cef208c806d8ca85fd7b5b9fe00f0fa876"
        "ce', 'hex');\n"
        "if (inflateSync(dynamic).toString() !== text) throw new "
        "Error('dynamic Huffman');\n"
        "const random = randomBytes(32); if (random.length !== 32) throw new "
        "Error('randomBytes');\n"
        "const values = new Uint32Array(4); if "
        "(webcrypto.getRandomValues(values) !== values) throw new "
        "Error('getRandomValues');\n"
        "if "
        "(!/"
        "^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/"
        ".test(randomUUID())) throw new Error('randomUUID');\n"
        "export default class Main extends View { render(cx) { return "
        "div().child('standard'); } }\n");
    ViewType* type = runtime ? runtime->LoadSource(StrL("standard-runtime.js"),
                                                   source, &error)
                             : nullptr;
    utassert(type != nullptr && !error.IsSet());
    ViewTypeRelease(type);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
}

// standard_runtime.rs decompression_stops_at_max_output_length.
static void DecompressionStopsAtMaxOutputLength() {
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(nullptr, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "import { deflateSync, inflateSync, gzipSync, gunzipSync } from "
        "'zlib';\n"
        "const text = 'a'.repeat(1000);\n"
        "for (const [pack, unpack] of [[deflateSync, inflateSync], [gzipSync, "
        "gunzipSync]]) {\n"
        "  const packed = pack(text);\n"
        "  if (unpack(packed, { maxOutputLength: 1000 }).toString() !== text) "
        "throw Error('under the limit');\n"
        "  let thrownError;\n"
        "  try { unpack(packed, { maxOutputLength: 999 }); } catch (thrown) { "
        "thrownError = thrown; }\n"
        "  if (!(thrownError instanceof RangeError)) throw Error('past the "
        "limit: ' + thrownError);\n"
        "}\n"
        "export default class Probe extends View { render() { return "
        "div(); } }\n");
    ViewType* type = runtime ? runtime->LoadSource(StrL("max-output-length.js"),
                                                   source, &error)
                             : nullptr;
    utassert(type != nullptr && !error.IsSet());
    ViewTypeRelease(type);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
}

static int gShellFetchCalls = 0;
static int gShellFetchMode = 0;
static Str gShellFetchMethod;
static Str gShellFetchBody;
static Str gShellFetchHeaders;

struct ShellFetchAsyncCapture {
    bool called = false;
    bool ok = false;
    FetchResult result;

    void Free() { result.Free(); }
};

static void ShellFetchAsyncDone(ShellFetchAsyncCapture* capture,
                                FetchAsyncResult landed) {
    capture->called = true;
    capture->ok = landed.ok;
    if (landed.result) {
        capture->result = *landed.result;
        *landed.result = {};
    }
}

static bool ShellFetchFixture(const HttpReq& req, HttpRsp* out) {
    gShellFetchCalls++;
    Str url = req.url;
    StrFree(gShellFetchMethod);
    gShellFetchMethod = StrDup(req.method);
    StrFree(gShellFetchBody);
    gShellFetchBody = StrDup(req.body);
    StrBuilder headers;
    for (int i = 0; i < req.nHeaders; i++) {
        headers.Append(req.headers[i].name);
        headers.Append(StrL(":"));
        headers.Append(req.headers[i].value);
        headers.Append(StrL(";"));
    }
    StrFree(gShellFetchHeaders);
    gShellFetchHeaders = headers.TakeStr();

    if (gShellFetchMode == 1 &&
        StrEq(url, StrL("https://api.example.test/start"))) {
        out->status = 302;
        out->redirectUrl = StrDup(StrL("https://cdn.example.test/result"));
        return true;
    }
    if (gShellFetchMode == 2 &&
        StrEq(url, StrL("https://api.example.test/start"))) {
        out->status = 302;
        out->redirectUrl = StrDup(StrL("http://api.example.test/result"));
        return true;
    }
    if (gShellFetchMode == 3 &&
        StrEq(url, StrL("https://api.example.test/start"))) {
        // A 303 turns any method but HEAD into a bodyless GET, which is what
        // makes this redirect same-origin-safe to follow.
        out->status = 303;
        out->redirectUrl = StrDup(StrL("https://api.example.test/result"));
        return true;
    }
    if (StrEq(url, StrL("https://api.example.test/marked"))) {
        out->status = 200;
        const char* body = "\xEF\xBB\xBF{\"answer\":42}";
        memcpy(VecAppendBlanks(out->body, 16), body, 16);
        return true;
    }
    if (StrEq(url, StrL("https://api.example.test/result"))) {
        out->status = 200;
        const char* body = "after";
        memcpy(VecAppendBlanks(out->body, 5), body, 5);
        return true;
    }
    if (StrEq(url, StrL("https://cdn.example.test/result"))) {
        out->status = 201;
        const char* body = "redirected";
        memcpy(VecAppendBlanks(out->body, 10), body, 10);
        return true;
    }
    if (StrEq(url, StrL("https://api.example.test/data"))) {
        out->status = 200;
        const char* body = "{\"answer\":42}";
        memcpy(VecAppendBlanks(out->body, 13), body, 13);
        return true;
    }
    return false;
}

// fetch.rs: only_location_redirect_statuses_are_followed.
static void ShellFetchFollowsOnlyLocationRedirectStatuses() {
    for (int status : {301, 302, 303, 307, 308}) {
        utassert(FetchFollowsLocation(status));
    }
    for (int status : {300, 304, 305, 200, 400}) {
        utassert(!FetchFollowsLocation(status));
    }
}

// fetch.rs: redirect_statuses_apply_fetch_method_and_body_rewrites.
static void ShellFetchRedirectsRewriteMethodAndBody() {
    struct Case {
        int status;
        const char* initial;
        const char* expected;
    };
    static const Case cases[] = {
        {301, "POST", "GET"},  {302, "POST", "GET"},  {303, "PUT", "GET"},
        {307, "POST", "POST"}, {308, "POST", "POST"},
    };
    for (const Case& c : cases) {
        Str method = StrDup(Str(c.initial));
        Str body = StrDup(StrL("side effect"));
        Vec<FetchHeader> headers;
        FetchHeader type;
        type.name = StrDup(StrL("Content-Type"));
        type.value = StrDup(StrL("application/json"));
        VecAppend(headers, type);

        FetchRewriteRedirect(c.status, &method, &headers, &body);

        utassert(StrEq(method, Str(c.expected)));
        if (StrEq(method, StrL("GET"))) {
            utassert(len(body) == 0 && len(headers) == 0);
        } else {
            utassert(len(body) > 0 && len(headers) == 1);
        }
        StrFree(method);
        StrFree(body);
        for (int i = 0; i < len(headers); i++) {
            StrFree(headers[i].name);
            StrFree(headers[i].value);
        }
        VecReset(headers);
    }
}

// fetch.rs: origin_comparison_includes_scheme_host_and_effective_port.
static void ShellFetchOriginComparesSchemeHostAndEffectivePort() {
    Str origin = StrL("https://api.example.test:443/v1/quote");
    utassert(FetchSameOrigin(origin, StrL("https://api.example.test/next")));
    utassert(!FetchSameOrigin(origin, StrL("http://api.example.test/next")));
    utassert(!FetchSameOrigin(origin, StrL("https://other.example.test/next")));
    utassert(
        !FetchSameOrigin(origin, StrL("https://api.example.test:8443/next")));
}

// fetch.rs: the four authorize_redirect refusals.
static void ShellFetchRedirectsKeepCredentialsOnTheirOrigin() {
    Capabilities two;
    two.AddNetworkHost(StrL("api.example.test"))
        .AddNetworkHost(StrL("login.example.test"))
        .AddNetworkHost(StrL("cdn.example.test"));

    // authorization_never_follows_a_cross_origin_redirect
    Vec<FetchHeader> bearer;
    FetchHeader authorization;
    authorization.name = StrDup(StrL("Authorization"));
    authorization.value = StrDup(StrL("Bearer secret"));
    VecAppend(bearer, authorization);
    Str error = {};
    utassert(!FetchAuthorizeRedirect(
        two, StrL("GET"), StrL("https://api.example.test/v1/quote"),
        StrL("https://login.example.test/continue"), bearer, &error));
    utassert(StrContains(error, StrL("cross-origin redirect")));
    StrFree(error);
    error = {};
    // The same header does follow a redirect that stays on its origin.
    utassert(FetchAuthorizeRedirect(
        two, StrL("GET"), StrL("https://api.example.test/v1/quote"),
        StrL("https://api.example.test/v2/quote"), bearer, &error));
    StrFree(error);
    error = {};
    StrFree(bearer[0].name);
    StrFree(bearer[0].value);
    VecReset(bearer);

    // https_redirects_never_downgrade_to_plain_http
    Vec<FetchHeader> none;
    utassert(!FetchAuthorizeRedirect(
        two, StrL("GET"), StrL("https://api.example.test/start"),
        StrL("http://api.example.test/continue"), none, &error));
    utassert(StrContains(error, StrL("HTTPS downgrade")));
    StrFree(error);
    error = {};

    // a_post_is_never_replayed_across_origins
    utassert(!FetchAuthorizeRedirect(
        two, StrL("POST"), StrL("https://api.example.test/token"),
        StrL("https://login.example.test/token"), none, &error));
    utassert(StrContains(error, StrL("POST")) &&
             StrContains(error, StrL("cross-origin")));
    StrFree(error);
    error = {};

    // caller_supplied_headers_never_follow_a_cross_origin_redirect
    Vec<FetchHeader> custom;
    FetchHeader key;
    key.name = StrDup(StrL("X-Api-Key"));
    key.value = StrDup(StrL("secret"));
    VecAppend(custom, key);
    utassert(!FetchAuthorizeRedirect(
        two, StrL("GET"), StrL("https://api.example.test/data"),
        StrL("https://cdn.example.test/data"), custom, &error));
    utassert(StrContains(error, StrL("request headers")));
    StrFree(error);
    error = {};
    StrFree(custom[0].name);
    StrFree(custom[0].value);
    VecReset(custom);

    // a_redirect_is_checked_against_http_method_and_path_rules
    HttpRequestGrant allowed(StrL("api.example.test"));
    allowed.AddMethod(StrL("GET")).AddPath(StrL("/allowed"));
    Capabilities scoped;
    scoped.AddHttpRequest(allowed);
    utassert(!FetchAuthorizeRedirect(
        scoped, StrL("GET"), StrL("https://api.example.test/allowed"),
        StrL("https://api.example.test/admin"), none, &error));
    utassert(StrContains(error, StrL("HTTP request")));
    StrFree(error);
}

// fetch.rs: an_http_rule_cannot_be_bypassed_with_an_unlisted_method_or_path,
// and an_http_rule_is_bound_to_scheme_effective_port_and_path_segments.
static void ShellFetchGrantsBindMethodSchemePortAndPath() {
    HttpRequestGrant readOnly(StrL("api.example.test"));
    readOnly.AddMethod(StrL("GET")).AddPath(StrL("/v1/read/profile"));
    Capabilities exact;
    exact.AddHttpRequest(readOnly);
    utassert(FetchAuthorize(StrL("https://api.example.test/v1/read/profile"),
                            StrL("GET"), exact));
    utassert(!FetchAuthorize(StrL("https://api.example.test/v1/read/profile"),
                             StrL("POST"), exact));
    utassert(!FetchAuthorize(StrL("https://api.example.test/v1/write/item"),
                             StrL("POST"), exact));

    HttpRequestGrant prefixed(StrL("api.example.test"));
    prefixed.AddMethod(StrL("GET")).AddPathPrefix(StrL("/v1/account"));
    Capabilities scoped;
    scoped.AddHttpRequest(prefixed);
    utassert(FetchAuthorize(StrL("https://api.example.test/v1/account/profile"),
                            StrL("GET"), scoped));
    utassert(!FetchAuthorize(StrL("http://api.example.test/v1/account/profile"),
                             StrL("GET"), scoped));
    utassert(!FetchAuthorize(
        StrL("https://api.example.test:8443/v1/account/profile"), StrL("GET"),
        scoped));
    utassert(
        !FetchAuthorize(StrL("https://api.example.test/v1/accounts-delete"),
                        StrL("GET"), scoped));
    // The URL parser and the server resolve dot segments, literal or
    // percent-encoded, so the grant check has to as well.
    for (const char* url : {"https://api.example.test/v1/account/../admin",
                            "https://api.example.test/v1/account/%2e%2e/admin",
                            "https://api.example.test/v1/account/.%2E/admin",
                            "https://api.example.test/v1/account/./../x"}) {
        utassert(!FetchAuthorize(Str(url), StrL("GET"), scoped));
    }
    utassert(FetchAuthorize(
        StrL("https://api.example.test/v1/other/../account/profile"),
        StrL("GET"), scoped));
    utassert(
        FetchAuthorize(StrL("https://api.example.test/v1/account/%2e/profile"),
                       StrL("GET"), scoped));
}

// capability.rs: an_encoded_separator_or_dot_segment_cannot_leave_a_path_grant.
// A whole `%2e` segment is resolved before the grant sees it. An encoded
// separator or a dot escape glued into a longer segment is not, and still
// starts with the granted prefix.
static void ShellHttpGrantRefusesEncodedSeparatorsAndDotSegments() {
    HttpRequestGrant grant(StrL("api.example.com"));
    grant.AddMethod(StrL("GET"))
        .AddPath(StrL("/v1/status"))
        .AddPathPrefix(StrL("/v1/quotes/"))
        .AddPathPrefix(StrL("/v2"));
    Capabilities capabilities;
    capabilities.AddHttpRequest(grant);
    for (const char* allowed : {
             "https://api.example.com/v1/quotes/AAPL",
             "https://api.example.com/v1/quotes/A%20B",
             "https://api.example.com/v1/quotes/a.b",
             "https://api.example.com/v2/x",
             "https://api.example.com/v1/status",
         }) {
        utassert(capabilities.MayGet(Str(allowed)));
    }
    for (const char* denied : {
             "https://api.example.com/v1/quotes/%2e%2e/admin",
             "https://api.example.com/v1/quotes/.%2E/admin",
             "https://api.example.com/v1/quotes/%2E%2E%2fadmin",
             "https://api.example.com/v1/quotes/..%2fadmin",
             "https://api.example.com/v1/quotes/..%2Fadmin",
             "https://api.example.com/v1/quotes/..%5cadmin",
             "https://api.example.com/v1/quotes/..%5Cadmin",
             "https://api.example.com/v1/quotes/..\\admin",
             "https://api.example.com/v1/quotes/%252e%252e/admin",
             "https://api.example.com/v1/quotes/..%252fadmin",
             "https://api.example.com/v2%2f..%2fadmin",
             "https://api.example.com/v1/status%2f..%2fadmin",
         }) {
        utassert(!capabilities.MayGet(Str(denied)));
    }
}

static void ShellFetchRejectsMalformedHeaders() {
    utassert(FetchHeaderIsValid(StrL("X-Api-Key"), StrL("a\tb c")));
    utassert(!FetchHeaderIsValid(StrL(""), StrL("v")));
    utassert(!FetchHeaderIsValid(StrL("X: Y"), StrL("v")));
    utassert(!FetchHeaderIsValid(StrL("X\r\nHost"), StrL("v")));
    utassert(!FetchHeaderIsValid(StrL("X"), StrL("v\r\nHost: evil")));
    utassert(!FetchHeaderIsValid(StrL("X"), StrL("v\nY: z")));
    utassert(!FetchHeaderIsValid(StrL("X"), Str("a\0b", 3)));
}

static void ShellFetchProhibitsTheHeadersTheClientOwns() {
    for (const char* name : {"Host", "content-length", "Connection", "Expect",
                             "Proxy-Authenticate", "proxy-authorization", "TE",
                             "Trailer", "Transfer-Encoding", "upgrade"}) {
        utassert(FetchHeaderIsProhibited(Str(name)));
    }
    for (const char* name :
         {"Authorization", "Content-Type", "Accept", "X-Api-Key"}) {
        utassert(!FetchHeaderIsProhibited(Str(name)));
    }
}

static void ShellFetchChecksEveryGetTargetBeforeContact() {
    HttpRequestGrant exact(StrL("api.example.test"));
    exact.AddMethod(StrL("GET")).AddPath(StrL("/v1/quote"));
    Capabilities scoped;
    scoped.AddHttpRequest(exact);
    Str fetchError;
    utassert(
        FetchAuthorize(StrL("https://api.example.test/v1/quote?currency=usd"),
                       StrL("GET"), scoped, &fetchError));
    utassert(!fetchError);
    utassert(!FetchAuthorize(StrL("https://api.example.test/v1/private"),
                             StrL("GET"), scoped, &fetchError));
    utassert(fetchError);
    StrFree(fetchError);

    Capabilities both;
    both.AddNetworkHost(StrL("api.example.test"))
        .AddNetworkHost(StrL("cdn.example.test"));
    FetchSetHttpSendForTests(ShellFetchFixture);
    gShellFetchCalls = 0;
    gShellFetchMode = 1;
    FetchRequest request;
    request.url = StrDup(StrL("https://api.example.test/start"));
    FetchResult result;
    utassert(FetchSend(request, both, &result));
    utassert(!result.error && result.status == 201 &&
             StrEq(result.url, StrL("https://cdn.example.test/result")) &&
             StrEq(result.body, StrL("redirected")));
    utassert(gShellFetchCalls == 2);
    result.Free();

    // The callback walk is the path wasm's fetch() uses. Pin that it remains
    // asynchronous and applies the same authorization at every redirect.
    ExecInit();
    gShellFetchCalls = 0;
    ShellFetchAsyncCapture asynchronous;
    utassert(FetchSendAsync(request, both,
                            MkFunc1(ShellFetchAsyncDone, &asynchronous)));
    utassert(!asynchronous.called);
    utassert(ExecWaitIdle(5000));
    utassert(asynchronous.called && asynchronous.ok &&
             asynchronous.result.status == 201 &&
             StrEq(asynchronous.result.url,
                   StrL("https://cdn.example.test/result")) &&
             StrEq(asynchronous.result.body, StrL("redirected")) &&
             gShellFetchCalls == 2);
    asynchronous.Free();

    Capabilities initialOnly;
    initialOnly.AddNetworkHost(StrL("api.example.test"));
    gShellFetchCalls = 0;
    gShellFetchMode = 1;
    utassert(!FetchSend(request, initialOnly, &result));
    utassert(result.error && gShellFetchCalls == 1);
    result.Free();

    gShellFetchCalls = 0;
    gShellFetchMode = 2;
    utassert(!FetchSend(request, initialOnly, &result));
    utassert(result.error &&
             StrContains(result.error, StrL("HTTPS downgrade")) &&
             gShellFetchCalls == 1);
    result.Free();

    // A POST reaches the wire as a POST, carrying its body and its headers.
    gShellFetchCalls = 0;
    gShellFetchMode = 0;
    FetchRequest posted;
    posted.url = StrDup(StrL("https://api.example.test/data"));
    posted.method = StrDup(StrL("POST"));
    posted.body = StrDup(StrL("grant_type=client_credentials"));
    FetchHeader type;
    type.name = StrDup(StrL("Content-Type"));
    type.value = StrDup(StrL("application/x-www-form-urlencoded"));
    VecAppend(posted.headers, type);
    utassert(FetchSend(posted, initialOnly, &result));
    utassert(!result.error && result.status == 200 &&
             StrEq(gShellFetchMethod, StrL("POST")) &&
             StrEq(gShellFetchBody, StrL("grant_type=client_credentials")) &&
             StrContains(gShellFetchHeaders, StrL("Content-Type:application/"
                                                  "x-www-form-urlencoded;")));
    result.Free();

    // A 303 answering that POST continues as a GET with no body, and the
    // header that described the body does not follow it.
    gShellFetchCalls = 0;
    gShellFetchMode = 3;
    StrFree(posted.url);
    posted.url = StrDup(StrL("https://api.example.test/start"));
    utassert(FetchSend(posted, initialOnly, &result));
    // The body's Content-Type does not follow a 303. The default
    // User-Agent is added on the wire for the GET, and it is not a
    // caller header the redirect policy kept.
    StrBuilder wantHeaders;
    wantHeaders.Append(StrL("User-Agent:gpui-shell/"));
    wantHeaders.Append(Str(kShellVersion));
    wantHeaders.AppendChar(';');
    Str want = wantHeaders.TakeStr();
    utassert(!result.error && result.status == 200 &&
             StrEq(result.body, StrL("after")) && gShellFetchCalls == 2 &&
             StrEq(gShellFetchMethod, StrL("GET")) &&
             len(gShellFetchBody) == 0 && StrEq(gShellFetchHeaders, want));
    StrFree(want);
    result.Free();
    posted.Free();
    request.Free();

    App app;
    Window window;
    window.app = &app;
    VecAppend(app.windows, &window);
    component::Init(&app);
    PolicyUpdateDefaultCapabilities(initialOnly);
    gShellFetchMode = 0;
    gShellFetchCalls = 0;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "globalThis.fetchResult = 'pending';\n"
        // 9a64d865 makes `method` a token check rather than a two-name list:
        // what may be sent where is the capability policy's decision, which
        // already takes the method.
        "for (const bad of ['', 'a method', '\"GET\"', 'GET/1']) {\n"
        "  let refused = false;\n"
        "  try { fetch('https://api.example.test/data', { method: bad }); } "
        "catch (error) { refused = error.message.includes('is not an HTTP "
        "method'); }\n"
        "  if (!refused) throw new Error(`\\`${bad}\\` was not refused as a "
        "non-method`);\n"
        "}\n"
        "let ownedRefused = false;\n"
        "try { fetch('https://api.example.test/data', { headers: { "
        "'Content-Length': '3' } }); } catch (error) { ownedRefused = "
        "error.message.includes('may not set'); }\n"
        "if (!ownedRefused) throw new Error('a client-owned header was not "
        "refused');\n"
        "let shapeRefused = false;\n"
        "try { fetch('https://api.example.test/data', { body: 42 }); } catch "
        "(error) { shapeRefused = error.message.includes('string or "
        "Uint8Array'); }\n"
        "if (!shapeRefused) throw new Error('a body that is neither string nor "
        "bytes was not refused');\n"
        "let unknownRefused = false;\n"
        "try { fetch('https://api.example.test/data', { mode: 'cors' }); } "
        "catch (error) { unknownRefused = error.message.includes('unknown "
        "option'); }\n"
        "if (!unknownRefused) throw new Error('an unknown option was not "
        "refused');\n"
        "export default class Main extends View {\n"
        "  init(props, cx) { cx.spawn(async cx => {\n"
        "    const posted = await fetch('https://api.example.test/data', { "
        "method: 'post', headers: { 'X-Api-Key': 'k' }, body: 'hello' });\n"
        "    const response = await fetch('https://api.example.test/data');\n"
        "    const text = response.text(), json = response.json();\n"
        "    fetchResult = "
        "`${posted.status}|${response.status}|${response.ok}|${response.url}|${"
        "text instanceof Promise}|${await text}|${(await json).answer}`;\n"
        // http_request.rs fetch_text_and_json_leave_a_byte_order_mark_out:
        // the bytes themselves are the body as it came.
        "    const marked = await fetch('https://api.example.test/marked');\n"
        "    globalThis.markedResult = `${(await marked.text()).length}|${"
        "(await marked.json()).answer}|${(await marked.bytes()).length}`; "
        "cx.notify();\n"
        "  }); }\n"
        "  render(cx) { return div().child(fetchResult); }\n"
        "}\n");
    ViewType* type2 =
        runtime ? runtime->LoadSource(StrL("fetch.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type2 ? ScriptView::New(&app, runtime, type2) : Entity<ScriptView>{};
    ViewTypeRelease(type2);
    Arena* frame = ArenaNew();
    window.frameArena = frame;
    El* root =
        view.IsValid() ? EntityRender(&app, &window, frame, view.id) : nullptr;
    utassert(root != nullptr && !error.IsSet());
    utassert(ShellSettle(runtime, 5000));
    utassert(
        runtime &&
        runtime->Eval(
            StrL("if (fetchResult !== "
                 "'200|200|true|https://api.example.test/"
                 "data|true|{\"answer\":42}|42') throw new Error(fetchResult)"),
            StrL("fetch-result.js"), &error));
    utassert(runtime &&
             runtime->Eval(StrL("if (markedResult !== '13|42|16') throw new "
                                "Error(markedResult)"),
                           StrL("fetch-marked.js"), &error));
    // The lowercase `post` reached the policy and the wire upper-cased.
    utassert(StrEq(gShellFetchMethod, StrL("GET")));
    utassert(gShellFetchCalls == 3);
    EntityDrop(&app, view.id);
    app.windows.len = 0;
    ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
    FetchSetHttpSendForTests(nullptr);
    StrFree(gShellFetchMethod);
    gShellFetchMethod = {};
    StrFree(gShellFetchBody);
    gShellFetchBody = {};
    StrFree(gShellFetchHeaders);
    gShellFetchHeaders = {};
    Capabilities denied;
    PolicyUpdateDefaultCapabilities(denied);
}

static void ShellAccessibilityRolesMirrorUpstream() {
    utassert(AccessibilityRoleNameCount() == 181);
    utassert(AccessibilityRoleFromName(StrL("list_box_option")) ==
             AccessibilityRole::ListBoxOption);
    utassert(AccessibilityRoleFromName(StrL("combo_box")) ==
             AccessibilityRole::ComboBox);
    utassert(AccessibilityRoleFromName(StrL("check_box")) ==
             AccessibilityRole::CheckBox);
    utassert(AccessibilityRoleFromName(StrL("doc_acknowledgements")) ==
             AccessibilityRole::DocAcknowledgements);
    utassert(AccessibilityRoleFromName(StrL("terminal")) ==
             AccessibilityRole::Terminal);
    utassert(AccessibilityRoleFromName(StrL("generic_container")) ==
             AccessibilityRole::None);
    utassert(AccessibilityRoleFromName(StrL("listbox")) ==
             AccessibilityRole::None);
    utassert(AccessibilityRoleFromName(StrL("Button")) ==
             AccessibilityRole::None);
}

static ShellRuntime* gDockRuntime = nullptr;
static ViewType* gDockViewType = nullptr;
static bool gDockBuildFails = false;
static Str gDockRestored = {};
static bool gDockChromeSawLayout = false;

static Entity<ScriptView> BuildDockProbe(Window*, App* app, void*) {
    return gDockBuildFails ? Entity<ScriptView>{}
                           : ScriptView::New(app, gDockRuntime, gDockViewType);
}

static bool SerializeDockProbe(Entity<ScriptView>, App*, void*,
                               StrBuilder* out) {
    out->Append(StrL("{\"filter\":\"unread\",\"sort\":2}"));
    return true;
}

static void DeserializeDockProbe(Entity<ScriptView>, Str json, Window*, App*,
                                 void*) {
    StrFree(gDockRestored);
    gDockRestored = StrDup(json);
}

static El* RenderDockProbeChrome(Ctx* cx, void*, const DockCtx*, El* content) {
    gDockChromeSawLayout =
        ScopeHasCurrent() && ScopeCurrentPhase() == ScopePhase::Layout;
    return Div(cx->a)->Child(content);
}

static const PanelStateNode* FindPanelState(const DockAreaState& state,
                                            Str name) {
    for (int i = 0; i < len(state.nodes); i++) {
        if (StrEq(state.nodes[i].panelName, name)) return &state.nodes[i];
    }
    return nullptr;
}

static void ShellDockPanelsPersistAndChromeRunsInLayoutScope() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    gDockRuntime = ShellRuntime::New(&app, &error);
    gDockViewType =
        gDockRuntime ? gDockRuntime->LoadSource(
                           StrL("dock-panel.js"),
                           StrL("import { View, div } from 'gpui'; export "
                                "default class Panel extends View { render() { "
                                "return div().child('panel'); } }"),
                           &error)
                     : nullptr;
    utassert(gDockRuntime && gDockViewType && !error.IsSet());

    Str name = ShellPanelName(StrL("mail"), StrL("inbox"));
    utassert(StrEq(name, StrL("shell:mail/inbox")));
    utassert(name.s == ShellPanelName(StrL("mail"), StrL("inbox")).s);
    utassert(!StrEq(name, ShellPanelName(StrL("chat"), StrL("inbox"))));

    ShellPanelScript script;
    script.build = BuildDockProbe;
    script.serialize = SerializeDockProbe;
    script.deserialize = DeserializeDockProbe;
    ShellRegisterPanel(&app, StrL("mail"), StrL("inbox"), script);

    Entity<DockState> area = EntityNewState<DockState>(&app);
    DockState* state = area.Get(&app);
    Entity<ScriptView> view =
        ScriptView::New(&app, gDockRuntime, gDockViewType);
    int panel =
        DockAddPanelDef(state, ScriptPanelNew(&app, name, view, &script));
    state->center = DockNewTabs(state);
    DockTabsAdd(state, state->center, panel);
    DockAreaState saved;
    DockDump(state, &saved);
    const PanelStateNode* leaf = FindPanelState(saved, name);
    utassert(leaf && leaf->infoIsJson &&
             StrEq(leaf->info, StrL("{\"filter\":\"unread\",\"sort\":2}")));

    StrBuilder written;
    DockAreaStateWrite(&saved, &written);
    Str layout = written.TakeStr();
    utassert(StrContains(layout,
                         StrL("\"panel\":{\"filter\":\"unread\",\"sort\":2}")));

    Arena* persisted = ArenaNew();
    DockAreaState parsed;
    utassert(DockAreaStateParse(persisted, layout, &parsed));
    Entity<DockState> restoredArea = EntityNewState<DockState>(&app);
    DockState* restored = restoredArea.Get(&app);
    StrFree(gDockRestored);
    utassert(DockLoad(restored, &parsed, persisted, nullptr, &app, &window,
                      restoredArea));
    utassert(StrEq(gDockRestored, StrL("{\"filter\":\"unread\",\"sort\":2}")));
    utassert(len(restored->panels) == 1 && restored->panels[0].closable &&
             restored->panels[0].canZoom && restored->panels[0].visible);

    gDockBuildFails = true;
    ShellRegisterPanel(&app, StrL("mail"), StrL("inbox"), script);
    Entity<DockState> failedArea = EntityNewState<DockState>(&app);
    DockState* failed = failedArea.Get(&app);
    utassert(DockLoad(failed, &parsed, persisted, nullptr, &app, &window,
                      failedArea));
    DockAreaState failedSaved;
    DockDump(failed, &failedSaved);
    const PanelStateNode* failedLeaf = FindPanelState(failedSaved, name);
    utassert(
        failedLeaf && failedLeaf->infoIsJson &&
        StrEq(failedLeaf->info, StrL("{\"filter\":\"unread\",\"sort\":2}")));
    gDockBuildFails = false;

    Arena* frame = ArenaNew();
    Ctx cx = {&app, &window, frame, {}};
    ShellDockChrome chrome;
    chrome.dock = RenderDockProbeChrome;
    ScriptDockSkin skin(chrome);
    DockCtx dock;
    dock.cx = &cx;
    dock.placement = DockPlacement::Left;
    dock.size = 240;
    dock.open = true;
    dock.collapsible = true;
    gDockChromeSawLayout = false;
    El* wrapped = skin.Renderer()
                      ->dock(&cx, skin.Renderer()->data, &dock, Div(frame));
    utassert(wrapped && gDockChromeSawLayout);
    StrBuilder dockData;
    ShellDockData(&dock, &dockData);
    Str dockJson = dockData.TakeStr();
    utassert(StrEq(dockJson,
                   StrL("{\"placement\":\"left\",\"size\":240,\"open\":true,"
                        "\"collapsible\":true}")));

    StrFree(dockJson);
    ArenaDelete(frame);
    StrFree(layout);
    StrFree(gDockRestored);
    gDockRestored = {};
    EntityDropAll(&app);
    AppGlobalClear(&app);
    ViewTypeRelease(gDockViewType);
    gDockViewType = nullptr;
    gDockRuntime->Release();
    gDockRuntime = nullptr;
    ShellErrorClear(&error);
    ArenaDelete(persisted);
}

static bool ShellFixtureFs(FsOperation operation, Str root, Str relative,
                           Str input, bool recursive) {
    FsResult result;
    Str error;
    bool ok =
        FsRun(operation, root, relative, input, recursive, &result, &error);
    result.Free();
    StrFree(error);
    return ok;
}

static bool AuthorizePlugin(const PluginManifest*, void* data) {
    return *(bool*)data;
}

static void AnExecuteStringOtherThanTheWildcardIsRefused() {
    ShellError error = {};
    PluginManifest refused;
    utassert(!PluginManifestParse(
        StrL("{\"id\":\"com.example.inbox\",\"name\":\"Inbox\",\"entry\":"
             "\"main.js\",\"capabilities\":{\"fs\":{\"execute\":\"git\"}}}"),
        &refused, &error));
    utassert(StrContains(error.message, StrL("capabilities.fs.execute")));
    utassert(StrContains(error.message, StrL("[\"git\"]")));
    ShellErrorClear(&error);

    PluginManifest star;
    utassert(PluginManifestParse(
        StrL("{\"id\":\"com.example.inbox\",\"name\":\"Inbox\",\"entry\":"
             "\"main.js\",\"capabilities\":{\"fs\":{\"execute\":\"*\"}}}"),
        &star, &error));
    Capabilities granted = star.Grant(StrL("plugin-root"), StrL("data-root"));
    utassert(granted.MayRun(StrL("anything")));

    StrBuilder schema;
    PluginManifestSchema(&schema);
    Str text = schema.TakeStr();
    utassert(StrContains(text, StrL("\"const\":\"*\"")));
    StrFree(text);
}

static void ShellPluginManifestsDiscoverAuthorizeAndUnload() {
    const Str valid = StrL(
        "{"
        "\"id\":\"com.example.inbox\","
        "\"name\":\"Inbox\","
        "\"version\":\"1.2.0\","
        "\"shell-version\":\"0.1.0\","
        "\"entry\":\"main.js\","
        "\"capabilities\":{"
        "\"fs\":{\"read\":[\"${pluginDir}\",\"${dataDir}\"],\"write\":[\"${"
        "dataDir}\"],\"execute\":[\"git\"]},"
        "\"network\":{\"hosts\":[\"api.example.com\"],\"http\":[{\"host\":"
        "\"readonly.example.com\",\"methods\":[\"GET\"],\"paths\":[\"/v1/"
        "account\"],\"path_prefixes\":[\"/v1/quotes/\"]}]},"
        "\"storage\":true,\"clipboard\":{\"write\":true},\"process\":{\"exit\":"
        "true}"
        "}}");
    ShellError error = {};
    PluginManifest manifest;
    utassert(PluginManifestParse(valid, &manifest, &error));
    utassert(!error.IsSet() && StrEq(manifest.id, StrL("com.example.inbox")) &&
             StrEq(manifest.name, StrL("Inbox")) &&
             StrEq(manifest.version, StrL("1.2.0")) &&
             StrEq(manifest.shellVersion, StrL("0.1.0")) &&
             StrEq(manifest.entry, StrL("main.js")));
    Capabilities granted = manifest
                               .Grant(StrL("plugin-root"), StrL("data-root"));
    utassert(granted.HasReadAccess() && granted.HasWriteAccess() &&
             granted.HasStorage() && granted.MayRun(StrL("git")) &&
             granted.MayReach(StrL("API.EXAMPLE.COM")) &&
             granted
                 .MayRequest(StrL("https"), StrL("readonly.example.com"), 443,
                             false, StrL("GET"), StrL("/v1/quotes/MSFT")) &&
             granted.IsClipboardWritable() && granted.MayExit());

    PluginManifest omitted;
    utassert(PluginManifestParse(StrL("{\"id\":\"com.example.empty\",\"name\":"
                                      "\"Empty\",\"entry\":\"main.js\"}"),
                                 &omitted, &error));
    Capabilities defaultGrant = omitted.Grant(StrL("plugin"), StrL("data"));
    utassert(defaultGrant.HasStorage() && !defaultGrant.HasReadAccess() &&
             !defaultGrant.MayExit());

    PluginManifest badField;
    utassert(!PluginManifestParse(
        StrL("{\"id\":\"com.example.bad\",\"name\":\"Bad\",\"entry\":\"main."
             "js\",\"capabilites\":{}}"),
        &badField, &error));
    utassert(StrContains(error.message, StrL("unknown field")));
    ShellErrorClear(&error);
    PluginManifest badId;
    utassert(!PluginManifestParse(
        StrL("{\"id\":\"../bad\",\"name\":\"Bad\",\"entry\":\"main.js\"}"),
        &badId, &error));
    utassert(StrContains(error.message, StrL("invalid `id`")));
    ShellErrorClear(&error);
    PluginManifest badEntry;
    utassert(!PluginManifestParse(StrL("{\"id\":\"com.example.bad\",\"name\":"
                                       "\"Bad\",\"entry\":\"../main.js\"}"),
                                  &badEntry, &error));
    utassert(StrContains(error.message, StrL("invalid `entry`")));
    ShellErrorClear(&error);
    PluginManifest badPlaceholder;
    utassert(!PluginManifestParse(
        StrL("{\"id\":\"com.example.bad\",\"name\":\"Bad\",\"entry\":\"main."
             "js\",\"capabilities\":{\"fs\":{\"read\":[\"${otherDir}\"]}}}"),
        &badPlaceholder, &error));
    utassert(StrContains(error.message, StrL("unknown placeholder")));
    utassert(StrContains(error.message, StrL("${homeDir}")));
    ShellErrorClear(&error);
    PluginManifest homeSpelling;
    utassert(!PluginManifestParse(
        StrL("{\"id\":\"com.example.bad\",\"name\":\"Bad\",\"entry\":\"main."
             "js\",\"capabilities\":{\"fs\":{\"read\":[\"$HOME/notes\"]}}}"),
        &homeSpelling, &error));
    utassert(StrContains(error.message, StrL("is not expanded")) &&
             StrContains(error.message, StrL("${homeDir}")));
    ShellErrorClear(&error);
    PluginManifest tildeName;
    utassert(PluginManifestParse(
        StrL("{\"id\":\"com.example.notes\",\"name\":\"Notes\",\"entry\":"
             "\"main.js\",\"capabilities\":{\"fs\":{\"read\":[\"~notes\"]},"
             "\"process\":{\"env\":[\"my_app_mode\"]}}}"),
        &tildeName, &error));
    utassert(!error.IsSet());
    Capabilities tildeGrant =
        tildeName.Grant(StrL("plugin-root"), StrL("data-root"));
    utassert(tildeGrant.MayShowEnvVariable(StrL("MY_APP_MODE")));
    utassert(tildeGrant.MayShowEnvVariable(StrL("editor")));
    utassert(!tildeGrant.MayShowEnvVariable(StrL("GITHUB_TOKEN")));
    PluginManifest future;
    utassert(!PluginManifestParse(
        StrL("{\"id\":\"com.example.future\",\"name\":\"Future\",\"shell-"
             "version\":\"9.0.0\",\"entry\":\"main.js\"}"),
        &future, &error));
    utassert(StrContains(error.message, StrL("not compatible")));
    ShellErrorClear(&error);

    // the_window_size_is_read_from_the_manifest /
    // invalid_window_sizes_are_rejected.
    PluginManifest sized;
    utassert(PluginManifestParse(
        StrL("{\"id\":\"com.example.calc\",\"name\":\"Calc\",\"entry\":\"main."
             "js\",\"window\":{\"width\":360,\"height\":520}}"),
        &sized, &error));
    utassert(!error.IsSet() && sized.hasWindow && sized.windowW == 360.f &&
             sized.windowH == 520.f);
    PluginManifest noWindow;
    utassert(PluginManifestParse(
        StrL("{\"id\":\"com.example.calc\",\"name\":\"Calc\",\"entry\":\"main."
             "js\"}"),
        &noWindow, &error));
    utassert(!error.IsSet() && !noWindow.hasWindow);
    const char* badWindows[] = {
        "{\"width\":0,\"height\":520}",
        "{\"width\":360,\"height\":-1}",
        "{\"width\":360}",
        "{\"width\":360,\"height\":520,\"x\":0}",
        "\"360x520\"",
    };
    for (const char* window : badWindows) {
        StrBuilder source;
        source
            .Append(StrL("{\"id\":\"com.example.calc\",\"name\":\"Calc\","
                         "\"entry\":\"main.js\",\"window\":"));
        source.Append(Str(window));
        source.AppendChar('}');
        Str text = source.TakeStr();
        PluginManifest badWindow;
        utassert(!PluginManifestParse(text, &badWindow, &error));
        utassert(StrContains(error.message, StrL("invalid `window`")));
        ShellErrorClear(&error);
        StrFree(text);
    }

    PluginManifest older;
    utassert(PluginManifestParse(
        StrL("{\"id\":\"com.example.older\",\"name\":\"Older\",\"shell-"
             "version\":\"0.0.0\",\"entry\":\"main.js\"}"),
        &older, &error));
    utassert(HostIsReservedSpecifier(StrL("gpui-kit")) &&
             HostIsReservedSpecifier(StrL("gpui")));

#if GPUI_OS_WASM
    // Manifest parsing and grants are platform-independent and checked above.
    // Discovery and installation require hosted filesystem roots.
    return;
#endif

    const Str container = StrL("shell_plugin_container_test");
    const Str pluginDir = StrL("shell_plugin_container_test/mail");
    const Str brokenDir = StrL("shell_plugin_container_test/broken");
    const Str dataDir = StrL("shell_plugin_data_test");
    remove("shell_plugin_container_test/mail/main.js");
    remove("shell_plugin_container_test/mail/gpui-shell.json");
    remove("shell_plugin_container_test/broken/gpui-shell.json");
#if GPUI_OS_WINDOWS
    RemoveDirectoryA("shell_plugin_container_test/mail");
    RemoveDirectoryA("shell_plugin_container_test/broken");
    RemoveDirectoryA("shell_plugin_container_test");
#else
    rmdir("shell_plugin_container_test/mail");
    rmdir("shell_plugin_container_test/broken");
    rmdir("shell_plugin_container_test");
#endif
    utassert(ShellFixtureFs(FsOperation::MakeDirectory, StrL("."), pluginDir,
                            {}, true));
    utassert(ShellFixtureFs(FsOperation::MakeDirectory, StrL("."), brokenDir,
                            {}, true));
    utassert(ShellFixtureFs(FsOperation::MakeDirectory, StrL("."), dataDir, {},
                            true));
    const Str fixtureManifest = StrL(
        "{\"id\":\"com.example.plugin\",\"name\":\"Plugin\",\"version\":\"1.0."
        "0\",\"shell-version\":\"0.1.0\",\"entry\":\"main.js\","
        "\"capabilities\":{\"fs\":{\"read\":[\"${pluginDir}\"]},\"storage\":"
        "true}}");
    utassert(ShellFixtureFs(FsOperation::Write, pluginDir,
                            Str(kShellManifestFile), fixtureManifest));
    utassert(ShellFixtureFs(
        FsOperation::Write, pluginDir, StrL("main.js"),
        StrL("import { View, div } from 'gpui'; globalThis.pluginExecuted = "
             "true; export default class Plugin extends View { render() { "
             "return div().child('plugin'); } }")));
    utassert(ShellFixtureFs(FsOperation::Write, brokenDir,
                            Str(kShellManifestFile), StrL("{broken")));

    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    PluginManager manager(container);
    manager.DataHome(dataDir);
    const Vec<PluginDiscovery>& discovered = manager.Discover();
    utassert(len(discovered) == 2);
    int good = 0, broken = 0;
    for (int i = 0; i < len(discovered); i++) {
        good += discovered[i].manifest != nullptr;
        broken += discovered[i].error.s != nullptr;
    }
    utassert(good == 1 && broken == 1);
    bool approved = false;
    utassert(!manager.Load(runtime, StrL("com.example.plugin"), AuthorizePlugin,
                           &approved, &window, &app, &error));
    utassert(StrContains(error.message, StrL("not approved")) &&
             runtime->LiveTasks() == 0);
    ShellErrorClear(&error);
    approved = true;
    utassert(manager.Load(runtime, StrL("com.example.plugin"), AuthorizePlugin,
                          &approved, &window, &app, &error));
    const Plugin* loaded = manager.Loaded(StrL("com.example.plugin"));
    utassert(loaded && loaded->view.IsValid() && loaded->policy &&
             PolicyCapabilities(loaded->policy).HasReadAccess() &&
             PolicyCapabilities(loaded->policy).HasStorage() &&
             StrContains(loaded->dataDirectory, StrL("gpui-shell")));
    utassert(manager.Unload(StrL("com.example.plugin"), &app));
    utassert(!manager.Loaded(StrL("com.example.plugin")) &&
             !manager.Unload(StrL("com.example.plugin"), &app));

    runtime->Release();
    AppGlobalClear(&app);
    utassert(ShellFixtureFs(FsOperation::RemoveFile, pluginDir,
                            Str(kShellManifestFile)));
    utassert(
        ShellFixtureFs(FsOperation::RemoveFile, pluginDir, StrL("main.js")));
    utassert(ShellFixtureFs(FsOperation::RemoveFile, brokenDir,
                            Str(kShellManifestFile)));
    utassert(
        ShellFixtureFs(FsOperation::RemoveDirectory, container, StrL("mail")));
    utassert(ShellFixtureFs(FsOperation::RemoveDirectory, container,
                            StrL("broken")));
#if GPUI_OS_WINDOWS
    utassert(RemoveDirectoryA(container.s) != 0);
#else
    utassert(rmdir(container.s) == 0);
#endif
    ShellFixtureFs(FsOperation::RemoveDirectory, dataDir,
                   StrL("gpui-shell/plugins/com.example.plugin"));
    ShellFixtureFs(FsOperation::RemoveDirectory, dataDir,
                   StrL("gpui-shell/plugins"));
    ShellFixtureFs(FsOperation::RemoveDirectory, dataDir, StrL("gpui-shell"));
    ShellFixtureFs(FsOperation::RemoveDirectory, StrL("."), dataDir);
    ShellErrorClear(&error);
}

static TempStr PluginManifestWithShellVersion(Str shellVersion) {
    return fmt(
        "{\"id\":\"com.example.inbox\",\"name\":\"Inbox\","
        "\"version\":\"1.2.0\",\"shell-version\":\"%s\","
        "\"entry\":\"main.js\"}",
        shellVersion);
}

static bool ParseRuntimeSemver(int* major, int* minor) {
    Str value = Str(kShellVersion);
    int parts[2] = {};
    int at = 0;
    for (int part = 0; part < 2; part++) {
        if (at >= len(value) || value.s[at] < '0' || value.s[at] > '9')
            return false;
        int number = 0;
        while (at < len(value) && value.s[at] >= '0' && value.s[at] <= '9') {
            number = number * 10 + value.s[at++] - '0';
        }
        parts[part] = number;
        if (at >= len(value) || value.s[at] != '.') return false;
        at++;
    }
    *major = parts[0];
    *minor = parts[1];
    return true;
}

// plugin.rs incompatible_shell_versions_are_rejected_before_discovery.
// Replace the whole shell-version entry: the sample plugin's own version is
// also 1.2.0, so replacing the first matching string would leave the
// requirement unchanged.
static void IncompatibleShellVersionsAreRejectedBeforeDiscovery() {
    int major = 0, minor = 0;
    utassert(ParseRuntimeSemver(&major, &minor));
    TempStr required[2] = {fmt("%d.%d.0", major, minor + 1),
                           fmt("%d.0.0", major + 1)};
    for (int i = 0; i < 2; i++) {
        TempStr source = PluginManifestWithShellVersion(required[i]);
        PluginManifest manifest;
        ShellError error = {};
        utassert(!PluginManifestParse(source, &manifest, &error));
        utassert(StrContains(error.message, StrL("not compatible")));
        ShellErrorClear(&error);
    }
}

// plugin.rs malformed_shell_versions_are_errors_not_panics.
static void MalformedShellVersionsAreErrorsNotPanics() {
    const char* required[] = {"0.1.0-", "00.1.0", "0.1.184467440737095516160",
                              "latest"};
    for (const char* version : required) {
        TempStr source = PluginManifestWithShellVersion(Str(version));
        PluginManifest manifest;
        ShellError error = {};
        utassert(!PluginManifestParse(source, &manifest, &error));
        utassert(StrContains(error.message, StrL("invalid `shell-version`")));
        ShellErrorClear(&error);
    }
}

static void HostPing(HostCall* call) {
    call->result.SetString(StrL("pong"));
}

static void HostQuote(HostCall* call) {
    call->result.SetString(StrL("AAPL"));
}

// plugin.rs a_plugin_can_import_every_manager_host_module: the manifest asks
// for nothing, and the plugin still imports both modules the manager holds.
static void APluginCanImportEveryManagerHostModule() {
#if GPUI_OS_WASM
    // Discovery and installation require hosted filesystem roots.
    return;
#endif
    const Str container = StrL("shell_plugin_host_module_test");
    const Str pluginDir = StrL("shell_plugin_host_module_test/host-module");
    const Str dataDir = StrL("shell_plugin_host_module_data_test");
    utassert(ShellFixtureFs(FsOperation::MakeDirectory, StrL("."), pluginDir,
                            {}, true));
    utassert(ShellFixtureFs(FsOperation::MakeDirectory, StrL("."), dataDir, {},
                            true));
    utassert(ShellFixtureFs(
        FsOperation::Write, pluginDir, Str(kShellManifestFile),
        StrL("{\"id\":\"com.example.host-module\",\"name\":\"Host "
             "module\",\"entry\":\"main.js\"}")));
    utassert(ShellFixtureFs(
        FsOperation::Write, pluginDir, StrL("main.js"),
        StrL("import { div, View } from \"gpui-kit\";\n"
             "import { ping } from \"vibex\";\n"
             "import { quote } from \"market\";\n"
             "export default class Panel extends View {\n"
             "  render(cx) { return div().child(ping()).child(quote()); }\n"
             "}\n")));

    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    HostModule* ping = HostModule::New(StrL("vibex"))
                           ->Function(StrL("ping"), MkFunc1Void(HostPing));
    HostModule* quote = HostModule::New(StrL("market"))
                            ->Function(StrL("quote"), MkFunc1Void(HostQuote));
    {
        // One call per module is the whole builder: there is no plural form.
        PluginManager manager(container);
        manager.DataHome(dataDir);
        HostError hostError;
        utassert(manager.WithHostModule(ping, &hostError));
        utassert(manager.WithHostModule(quote, &hostError));
        const Vec<PluginDiscovery>& discovered = manager.Discover();
        bool allOk = len(discovered) == 1;
        for (int i = 0; i < len(discovered); i++)
            allOk = allOk && discovered[i].manifest != nullptr;
        utassert(allOk);
        // A plugin must be able to import every manager host module.
        utassert(manager.Load(runtime, StrL("com.example.host-module"), nullptr,
                              nullptr, &window, &app, &error));
        utassert(!error.message.s);
        utassert(manager.Unload(StrL("com.example.host-module"), &app));
    }
    ping->Release();
    quote->Release();

    // A runtime-owned name is refused where the host still holds the error.
    {
        PluginManager manager(container);
        HostModule* reserved = HostModule::New(StrL("path"));
        HostError hostError;
        utassert(!manager.WithHostModule(reserved, &hostError));
        utassert(hostError.IsSet());
        hostError.Clear();
        reserved->Release();
    }

    runtime->Release();
    AppGlobalClear(&app);
    ShellErrorClear(&error);
    utassert(ShellFixtureFs(FsOperation::RemoveFile, pluginDir,
                            Str(kShellManifestFile)));
    utassert(
        ShellFixtureFs(FsOperation::RemoveFile, pluginDir, StrL("main.js")));
    utassert(ShellFixtureFs(FsOperation::RemoveDirectory, container,
                            StrL("host-module")));
    utassert(
        ShellFixtureFs(FsOperation::RemoveDirectory, StrL("."), container));
    ShellFixtureFs(FsOperation::RemoveDirectory, dataDir,
                   StrL("gpui-shell/plugins/com.example.host-module"));
    ShellFixtureFs(FsOperation::RemoveDirectory, dataDir,
                   StrL("gpui-shell/plugins"));
    ShellFixtureFs(FsOperation::RemoveDirectory, dataDir, StrL("gpui-shell"));
    ShellFixtureFs(FsOperation::RemoveDirectory, StrL("."), dataDir);
}

// ── templates ────────────────────────────────────────────────────────────
// Ported from crates/shell/src/tests/template.rs. `template(build)` is a
// description recorded once and filled per call: the body runs a single time
// with a sentinel in each parameter position, and every call after that grafts
// the structure and writes its arguments into the slots.

// Renders one source and answers its debug tree, or an empty Str plus the
// runtime error the render reported.
static Str ShellTemplateTree(Arena* into, Str source, Str* failure) {
    App app;
    Window window;
    window.app = &app;
    ShellError error = {};
    Str tree = {};
    if (failure) *failure = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    if (runtime) {
        ViewType* type =
            runtime->LoadSource(StrL("template-test.js"), source, &error);
        ViewObject* object =
            type ? runtime->Instantiate(type, &window, &app, nullptr, &error)
                 : nullptr;
        RenderSnapshot* snapshot =
            object ? runtime->BuildSnapshot(object, &window, &app, {}, nullptr,
                                            &error)
                   : nullptr;
        if (snapshot) {
            tree = snapshot->DebugTree(into);
            delete snapshot;
        } else if (failure) {
            *failure = StrDup(into, error.message);
        }
        ViewObjectRelease(object);
        ViewTypeRelease(type);
        runtime->Release();
    }
    ShellErrorClear(&error);
    AppGlobalClear(&app);
    return tree;
}

static bool ShellTemplateRefuses(Str source, Str expected) {
    Arena* arena = ArenaNew();
    Str failure = {};
    Str tree = ShellTemplateTree(arena, source, &failure);
    bool refused = len(tree) == 0 && StrFind(failure, expected) >= 0;
    ArenaDelete(arena);
    return refused;
}

static void ShellTemplatesRecordOnceAndFillPerCall() {
    // A filled template must be indistinguishable from the chain it replaces.
    Str inlineSource = StrL(
        "import { View, div } from 'gpui';\n"
        "import { v_flex, h_flex } from 'gpui-base';\n"
        "export default class Board extends View {\n"
        "  render() {\n"
        "    const rows = [['AAPL', '230.42'], ['MSFT', '410.08']];\n"
        "    return v_flex().gap(4).children(rows.map(([symbol, price]) =>\n"
        "      h_flex().gap(6).px(6)\n"
        "        .child(div().w(80).child(symbol))\n"
        "        .child(div().w(80).child(price))));\n"
        "  }\n"
        "}\n");
    Str templatedSource = StrL(
        "import { View, div } from 'gpui';\n"
        "import { v_flex, h_flex } from 'gpui-base';\n"
        "const template = globalThis.__template;\n"
        "const Row = template((symbol, price) =>\n"
        "  h_flex().gap(6).px(6)\n"
        "    .child(div().w(80).child(symbol))\n"
        "    .child(div().w(80).child(price)));\n"
        "export default class Board extends View {\n"
        "  render() {\n"
        "    const rows = [['AAPL', '230.42'], ['MSFT', '410.08']];\n"
        "    return v_flex().gap(4).children(rows.map(([symbol, price]) =>\n"
        "      Row(symbol, price)));\n"
        "  }\n"
        "}\n");
    Arena* arena = ArenaNew();
    Str failure = {};
    Str inlineTree = ShellTemplateTree(arena, inlineSource, &failure);
    utassert(len(inlineTree) > 0 && len(failure) == 0);
    Str templatedTree = ShellTemplateTree(arena, templatedSource, &failure);
    utassert(len(templatedTree) > 0 && len(failure) == 0);
    utassert(StrEq(inlineTree, templatedTree));

    // A style argument and a handler are slots too, and each call writes its
    // own.
    Str slots = ShellTemplateTree(
        arena,
        StrL("import { View } from 'gpui';\n"
             "import { v_flex, Button } from 'gpui-base';\n"
             "const template = globalThis.__template;\n"
             "const Row = template((color, label, onPick) =>\n"
             "  Button.new('pick').bg(color).on_click(onPick).child(label));\n"
             "export default class Board extends View {\n"
             "  render() {\n"
             "    return v_flex()\n"
             "      .child(Row('#f8f8f8', 'one', () => 1))\n"
             "      .child(Row('#2563eb', 'two', () => 2));\n"
             "  }\n"
             "}\n"),
        &failure);
    utassert(len(failure) == 0);
    utassert(StrFind(slots, StrL(".bg(\"#f8f8f8\")")) >= 0);
    utassert(StrFind(slots, StrL(".bg(\"#2563eb\")")) >= 0);
    utassert(StrFind(slots, StrL("text \"one\"")) >= 0);
    utassert(StrFind(slots, StrL("text \"two\"")) >= 0);
    ArenaDelete(arena);

    // Two calls must not share a handler, and a second render must not reuse
    // the first render's. A callback belongs to the snapshot that registered
    // it and is retired with it, so a template holding one would hand a
    // retired id to every call that followed.
    {
        App app;
        Window window;
        window.app = &app;
        ShellError error = {};
        ShellRuntime* runtime = ShellRuntime::New(&app, &error);
        utassert(runtime != nullptr);
        ViewType* type =
            runtime
                ? runtime->LoadSource(
                      StrL("handlers.js"),
                      StrL("import { View } from 'gpui';\n"
                           "import { v_flex, Button } from 'gpui-base';\n"
                           "const template = globalThis.__template;\n"
                           "const Row = template((label, onPick) =>\n"
                           "  Button.new('pick').on_click(onPick)"
                           ".child(label));\n"
                           "export default class Board extends View {\n"
                           "  render() {\n"
                           "    return v_flex().child(Row('one', () => 1))\n"
                           "      .child(Row('two', () => 2));\n"
                           "  }\n"
                           "}\n"),
                      &error)
                : nullptr;
        ViewObject* object =
            type ? runtime->Instantiate(type, &window, &app, nullptr, &error)
                 : nullptr;
        utassert(object != nullptr && !error.IsSet());
        shell::CallbackId seen[4] = {0, 0, 0, 0};
        int count = 0;
        RenderSnapshot* held[2] = {nullptr, nullptr};
        for (int pass = 0; pass < 2 && object; pass++) {
            held[pass] = runtime->BuildSnapshot(object, &window, &app, {},
                                                nullptr, &error);
            utassert(held[pass] != nullptr);
            if (!held[pass]) break;
            const SpecArena* specs = held[pass]->Specs();
            for (SpecId id = 0; id < (SpecId)specs->Len(); id++) {
                const SpecNode* node = specs->Node(id);
                if (!node) continue;
                for (const SpecOp& op : node->ops) {
                    if (op.kind == SpecOpKind::Callback && count < 4) {
                        seen[count++] = op.callback;
                    }
                }
            }
        }
        utassert(count == 4);
        for (int i = 0; i < count; i++) {
            utassert(seen[i] != 0 && seen[i] != UINT64_MAX);
            for (int j = i + 1; j < count; j++) utassert(seen[i] != seen[j]);
        }
        delete held[0];
        delete held[1];
        ViewObjectRelease(object);
        ViewTypeRelease(type);
        if (runtime) runtime->Release();
        ShellErrorClear(&error);
        AppGlobalClear(&app);
    }

    // The things a template cannot hold, refused where they were written
    // rather than baked in.
    utassert(ShellTemplateRefuses(
        StrL("import { View, div } from 'gpui';\n"
             "const template = globalThis.__template;\n"
             "const Row = template((price) => div().child(`$${price}`));\n"
             "export default class Board extends View {\n"
             "  render() { return Row('230.42'); }\n"
             "}\n"),
        StrL("passed to a builder call but not computed on")));
    utassert(ShellTemplateRefuses(
        StrL("import { View } from 'gpui';\n"
             "import { Button } from 'gpui-base';\n"
             "const template = globalThis.__template;\n"
             "const Row = template((label) =>\n"
             "  Button.new('pick').on_click(() => 1).child(label));\n"
             "export default class Board extends View {\n"
             "  render() { return Row('one'); }\n"
             "}\n"),
        StrL("Take the handler as a parameter")));
    utassert(ShellTemplateRefuses(
        StrL("import { View, div } from 'gpui';\n"
             "const template = globalThis.__template;\n"
             "const Row = template((symbol, unused) => div().child(symbol));\n"
             "export default class Board extends View {\n"
             "  render() { return Row('AAPL', 'ignored'); }\n"
             "}\n"),
        StrL("template argument 1 is never used")));
    utassert(ShellTemplateRefuses(
        StrL("import { View, div } from 'gpui';\n"
             "const template = globalThis.__template;\n"
             "const Cell = template((value) => div().child(value));\n"
             "const Row = template((value) => div().child(Cell(value)));\n"
             "export default class Board extends View {\n"
             "  render() { return Row('AAPL'); }\n"
             "}\n"),
        StrL("template body cannot")));
    utassert(ShellTemplateRefuses(
        StrL("import { View } from 'gpui';\n"
             "import { Checkbox } from 'gpui-base';\n"
             "const template = globalThis.__template;\n"
             "const Row = template((flag) =>\n"
             "  Checkbox.new('pick').disabled(flag));\n"
             "export default class Board extends View {\n"
             "  render() { return Row(true); }\n"
             "}\n"),
        StrL("text children, style arguments and handlers")));
    utassert(
        ShellTemplateRefuses(StrL("import { View, div } from 'gpui';\n"
                                  "const template = globalThis.__template;\n"
                                  "const Row = template((symbol, price) =>\n"
                                  "  div().child(symbol).child(price));\n"
                                  "export default class Board extends View {\n"
                                  "  render() { return Row('AAPL'); }\n"
                                  "}\n"),
                             StrL("takes 2 argument(s) and was given 1")));

    // A state style survives being grafted twice: the interior of a grafted
    // subtree arrives already claimed, and only its root is free to attach.
    {
        Arena* a = ArenaNew();
        Str reused = ShellTemplateTree(
            a,
            StrL("import { View, div } from 'gpui';\n"
                 "import { v_flex } from 'gpui-base';\n"
                 "const template = globalThis.__template;\n"
                 "const Row = template((label) =>\n"
                 "  div().hover((s) => s.bg('#111111')).child(label));\n"
                 "export default class Board extends View {\n"
                 "  render() {\n"
                 "    return v_flex().child(Row('one')).child(Row('two'));\n"
                 "  }\n"
                 "}\n"),
            &failure);
        utassert(len(failure) == 0 && len(reused) > 0);
        utassert(StrFind(reused, StrL("text \"one\"")) >= 0);
        utassert(StrFind(reused, StrL("text \"two\"")) >= 0);
        ArenaDelete(a);
    }

    // A body that throws leaves the render it interrupted intact.
    {
        Arena* a = ArenaNew();
        Str after = ShellTemplateTree(
            a,
            StrL("import { View } from 'gpui';\n"
                 "import { v_flex } from 'gpui-base';\n"
                 "const template = globalThis.__template;\n"
                 "const Bad = template((value) => {\n"
                 "  throw new Error('no ' + typeof value);\n"
                 "});\n"
                 "export default class Board extends View {\n"
                 "  render() {\n"
                 "    let caught = false;\n"
                 "    try { Bad('x'); } catch (error) { caught = true; }\n"
                 "    return v_flex().child(caught ? 'recovered' : 'lost');\n"
                 "  }\n"
                 "}\n"),
            &failure);
        utassert(len(failure) == 0);
        utassert(StrFind(after, StrL("text \"recovered\"")) >= 0);
        ArenaDelete(a);
    }
}

// A rebuild that produced the shape it replaced is counted, and one that did
// not is counted separately. Nothing acts on the answer: it is the measurement
// a template cache rests on.
static void ShellStructureFingerprintsCountRepeatedShapes() {
    App app;
    Window window;
    window.app = &app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (!runtime) return;
    ViewType* type = runtime->LoadSource(
        StrL("structure.js"),
        StrL("import { View } from 'gpui';\n"
             "import { v_flex } from 'gpui-base';\n"
             "globalThis.shellRows = 1;\n"
             "globalThis.shellPrice = 'one';\n"
             "export default class Board extends View {\n"
             "  render() {\n"
             "    let root = v_flex();\n"
             "    for (let i = 0; i < globalThis.shellRows; i += 1)\n"
             "      root = root.child(globalThis.shellPrice);\n"
             "    return root;\n"
             "  }\n"
             "}\n"),
        &error);
    ViewObject* object =
        type ? runtime->Instantiate(type, &window, &app, nullptr, &error)
             : nullptr;
    utassert(object != nullptr && !error.IsSet());

    RenderSnapshot* first =
        object
            ? runtime->BuildSnapshot(object, &window, &app, {}, nullptr, &error)
            : nullptr;
    utassert(first != nullptr);
    // The same shape with a different value in it.
    runtime
        ->Eval(StrL("globalThis.shellPrice = 'two'"), StrL("edit.js"), &error);
    RenderSnapshot* second =
        first
            ? runtime->BuildSnapshot(object, &window, &app, {}, nullptr, &error)
            : nullptr;
    utassert(second != nullptr);
    // A row added: a different shape.
    runtime->Eval(StrL("globalThis.shellRows = 2"), StrL("grow.js"), &error);
    RenderSnapshot* third =
        second
            ? runtime->BuildSnapshot(object, &window, &app, {}, nullptr, &error)
            : nullptr;
    utassert(third != nullptr);
    if (first && second && third) {
        utassert(first->Structure() == second->Structure());
        utassert(second->Structure() != third->Structure());
        // A first build has no predecessor and is not a data point.
        runtime->RecordStructure(first->Structure() == second->Structure());
        runtime->RecordStructure(second->Structure() == third->Structure());
        RuntimeMetrics reading = runtime->ReadMetrics();
        utassert(reading.structureRepeats == 1);
        utassert(reading.structureChanges == 1);
        double rate = 0;
        utassert(reading.StructureRepeatRate(&rate) && rate == 0.5);
        RuntimeMetrics empty = {};
        utassert(!empty.StructureRepeatRate(&rate));
        RuntimeMetrics delta = reading.Since(reading);
        utassert(delta.structureRepeats == 0 && delta.structureChanges == 0);
    }
    delete third;
    delete second;
    delete first;
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

// A script states the one type size it has an opinion about and keeps the rest
// of the scale, and cx.theme() reports what it got. Ported from the typography
// half of crates/shell/src/tests/render.rs.
static void ScriptThemesCarryATypeScale() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (!runtime) return;
#define SHELL_TEST_COLORS                                                  \
    "const colors = { background:'#010203', foreground:'#fafafa', "        \
    "surface:'#111111', surface_foreground:'#f0f0f0', primary:'#222222', " \
    "primary_foreground:'#eeeeee', secondary:'#333333', "                  \
    "secondary_foreground:'#dddddd', muted:'#444444', "                    \
    "muted_foreground:'#cccccc', accent:'#555555', "                       \
    "accent_foreground:'#bbbbbb', destructive:'#666666', "                 \
    "destructive_foreground:'#aaaaaa', border:'#777777', "                 \
    "input:'#888888', ring:'#999999' };\n"                                 \
    "const scale = { colors, spacing:{xxs:1,xs:2,sm:3,md:13,lg:21,xl:34,"  \
    "xxl:55}, radius:{none:0,sm:2,md:9,lg:12,xl:18,full:999} };\n"
    ViewType* type = runtime->LoadSource(
        StrL("typography.js"),
        StrL("import { div, View } from 'gpui';\n"
             "import { set_theme } from 'gpui-base';\n" SHELL_TEST_COLORS
             "export default class Typed extends View {\n"
             "  init() {\n"
             "    set_theme({ appearance:'dark', tokens: { ...scale,\n"
             "      typography: { sans:'Iosevka', md: { size: 12 } } } });\n"
             "  }\n"
             "  render(cx) {\n"
             "    const t = cx.theme();\n"
             "    if (t.typography.sans !== 'Iosevka') throw new "
             "Error('family');\n"
             "    if (t.typography.md.size !== 12) throw new Error('size');\n"
             // Everything left out keeps the token it would have replaced.
             "    if (t.typography.md.line_height !== 24) throw new "
             "Error('lh');\n"
             "    if (t.typography.lg.size !== 18) throw new Error('lg');\n"
             "    return div().text_size(t.typography.md.size);\n"
             "  }\n"
             "}\n"),
        &error);
    ViewObject* object =
        type ? runtime->Instantiate(type, &window, &app, nullptr, &error)
             : nullptr;
    utassert(object != nullptr && !error.IsSet());
    Arena* output = ArenaNew();
    Str spec = object ? runtime->RenderToSpec(output, object, &window, &app, {},
                                              nullptr, &error)
                      : Str{};
    utassert(!error.IsSet() && StrContains(spec, StrL(".text_size(12)")));
    const BaseTheme* theme = BaseThemeGlobal(&app);
    utassert(theme && theme->tokens.typography.md.size == 12 &&
             theme->tokens.typography.md.lineHeight == 24 &&
             StrEq(theme->tokens.typography.sans, StrL("Iosevka")));
    ViewObjectRelease(object);
    ViewTypeRelease(type);

    // A size or a line height of zero is text that cannot be read, and it
    // would be applied silently. The spacing and radius scales allow zero
    // because a gap of zero is a real answer.
    type = runtime->LoadSource(
        StrL("bad-typography.js"),
        StrL("import { div, View } from 'gpui';\n"
             "import { set_theme } from 'gpui-base';\n" SHELL_TEST_COLORS
             "export default class Bad extends View {\n"
             "  init() {\n"
             "    set_theme({ appearance:'light', tokens: { ...scale,\n"
             "      typography: { md: { size: 0 } } } });\n"
             "  }\n"
             "  render() { return div(); }\n"
             "}\n"),
        &error);
    object = type ? runtime->Instantiate(type, &window, &app, nullptr, &error)
                  : nullptr;
    utassert(object == nullptr && error.IsSet());
    utassert(StrContains(error.message, StrL("md.size")) &&
             StrContains(error.message, StrL("above zero")));
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    ArenaDelete(output);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}
#undef SHELL_TEST_COLORS

// A palette change reaches a view that nothing notified, and a palette that did
// not change costs the view nothing. Ported from the theme half of
// crates/shell/src/tests/{render,snapshot}.rs.
static void ScriptViewsRebuildOnlyWhenThePaletteMoves() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (!runtime) return;
    ViewType* type = runtime->LoadSource(
        StrL("theme-view.js"),
        StrL("import { div, View } from 'gpui';\n"
             "globalThis.themeRenders = 0;\n"
             "export default class Themed extends View {\n"
             "  render(cx) {\n"
             "    globalThis.themeRenders += 1;\n"
             "    return div().bg(cx.theme().colors.background);\n"
             "  }\n"
             "}\n"),
        &error);
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    utassert(EntityRender(&app, &window, frame, view.id) != nullptr);
    utassert(runtime->Eval(
        StrL("if (globalThis.themeRenders !== 1) throw new Error('first')"),
        StrL("theme-check.js"), &error));
    // A clean frame replays the published snapshot without entering the VM.
    frame->Reset();
    utassert(EntityRender(&app, &window, frame, view.id) != nullptr);
    utassert(runtime->Eval(
        StrL("if (globalThis.themeRenders !== 1) throw new Error('reused')"),
        StrL("theme-reuse.js"), &error));
    // A new palette does reach it, with nothing having notified the view.
    BaseTheme base = BaseTheme::Global(&app);
    base.tokens.colors.background = Rgba8(1, 2, 3, 255);
    BaseThemeSet(&app, base);
    frame->Reset();
    utassert(EntityRender(&app, &window, frame, view.id) != nullptr);
    utassert(runtime->Eval(
        StrL("if (globalThis.themeRenders !== 2) throw new Error('palette')"),
        StrL("theme-move.js"), &error));
    frame->Reset();
    utassert(EntityRender(&app, &window, frame, view.id) != nullptr);
    utassert(runtime->Eval(
        StrL("if (globalThis.themeRenders !== 2) throw new Error('settled')"),
        StrL("theme-settle.js"), &error));
    utassert(!error.IsSet());
    EntityDrop(&app, view.id);
    ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

// A dialog's content is a function over somebody else's state, so the root
// rebuilds it whenever the root itself draws. Ported from
// `a_dialog_rebuilds_from_the_state_it_closes_over`.
static void ScriptOverlaysRebuildFromTheStateTheyCloseOver() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (!runtime) return;
    ViewType* type = runtime->LoadSource(
        StrL("overlay-state.js"),
        StrL("import { div, View } from 'gpui';\n"
             "globalThis.overlayLabel = 'first';\n"
             "globalThis.overlayRenders = 0;\n"
             "export default class Host extends View {\n"
             "  init(props, cx) {\n"
             "    window.open_dialog(() => {\n"
             "      globalThis.overlayRenders += 1;\n"
             "      return div().child(globalThis.overlayLabel);\n"
             "    });\n"
             "  }\n"
             "  render() { return div().child('host'); }\n"
             "}\n"),
        &error);
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Entity<ShellRoot> root = ShellRoot::New(&app, view.id);
    window.root = root.id;
    Arena* frame = ArenaNew();
    utassert(EntityRender(&app, &window, frame, root.id) != nullptr);
    utassert(!error.IsSet());
    utassert(runtime->Eval(
        StrL("if (globalThis.overlayRenders < 1) throw new Error('opened')"),
        StrL("overlay-open.js"), &error));
    // The state the dialog closes over moves, and nothing notifies the dialog:
    // the root rebuilds it whenever the root itself draws.
    utassert(runtime->Eval(StrL("globalThis.overlayLabel = 'second'; "
                                "globalThis.overlayRenders = 0"),
                           StrL("overlay-edit.js"), &error));
    frame->Reset();
    utassert(EntityRender(&app, &window, frame, root.id) != nullptr);
    utassert(runtime->Eval(
        StrL("if (globalThis.overlayRenders !== 1) throw new Error('rebuilt')"),
        StrL("overlay-check.js"), &error));
    utassert(!error.IsSet());
    EntityDrop(&app, root.id);
    ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

// The performance HUD is the root's: the script says whether and where, and
// what it renders can neither move the HUD nor rebuild it. Ported from
// crates/shell/src/engine/quickjs/overlay.rs's own tests.
static void ScriptsSwitchOnARootOwnedPerformanceHud() {
    App app;
    Window window;
    window.app = &app;
    VecAppend(app.windows, &window);
    component::Init(&app);
    ExecInit();
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (!runtime) return;
    ViewType* type = runtime->LoadSource(
        StrL("hud.js"),
        StrL(
            "import { div, View } from 'gpui';\n"
            "import { show_fps_monitor, hide_fps_monitor, fps_monitor_visible }"
            " from 'gpui-fps';\n"
            "globalThis.hudShow = () => show_fps_monitor(\n"
            "  { anchor: 'bottom_left', frame_budget: 8.33 });\n"
            "globalThis.hudHide = () => hide_fps_monitor();\n"
            "globalThis.hudVisible = () => fps_monitor_visible();\n"
            "export default class Host extends View {\n"
            "  render() { return div().child('host'); }\n"
            "}\n"),
        &error);
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Entity<ShellRoot> root = ShellRoot::New(&app, view.id);
    window.root = root.id;
    Arena* frame = ArenaNew();
    utassert(EntityRender(&app, &window, frame, root.id) != nullptr);

    Ctx cx = {};
    cx.app = &app;
    cx.win = &window;
    cx.a = frame;
    cx.self = root.id;
    utassert(!ShellRootFpsMonitorVisible(&cx));
    // overlay.rs a_hud_frame_budget_beyond_a_duration_is_refused. 1e300
    // milliseconds is finite and positive, and no Duration can hold it.
    {
        CallScopeGuard event =
            ScopeEnter(&window, &app, ScopePhase::Event, view.id);
        utassert(
            !runtime->Eval(StrL("__show_fps_monitor({ frame_budget: 1e300 })"),
                           StrL("hud-budget.js"), &error));
        utassert(StrContains(error.message, StrL("frame_budget")));
        utassert(StrContains(error.message, StrL("Duration")));
        utassert(!ShellRootFpsMonitorVisible(&cx));
        ShellErrorClear(&error);
        utassert(runtime->Eval(
            StrL("__show_fps_monitor({ anchor: 'bottom_left', frame_budget: "
                 "8.33 })"),
            StrL("hud-ok.js"), &error));
        utassert(!error.IsSet());
        utassert(ShellRootFpsMonitorVisible(&cx));
        utassert(ShellRootHideFpsMonitor(&cx));
        utassert(!ShellRootFpsMonitorVisible(&cx));
    }
    FpsHudRequest request = {};
    request.anchor = FpsAnchor::BottomLeft;

    request.hasFrameBudget = true;
    request.frameBudget = 1.f / 120.f;
    utassert(ShellRootShowFpsMonitor(&cx, request));
    utassert(ShellRootFpsMonitorVisible(&cx));
    ShellRoot* state = root.Get(&app);
    utassert(state && state->fpsHud.anchor == FpsAnchor::BottomLeft &&
             state->fpsHud.hasFrameBudget);
    // Up means drawn: the root's own layer carries the HUD, not the script's.
    frame->Reset();
    window.animFrame = false;
    utassert(EntityRender(&app, &window, frame, root.id) != nullptr);
    utassert(!window.animFrame);
    utassert(ShellRootHideFpsMonitor(&cx));
    utassert(!ShellRootFpsMonitorVisible(&cx));
    // Nothing was up to take down.
    utassert(!ShellRootHideFpsMonitor(&cx));

    // shell_fps_monitor_never_requests_a_frame: a HUD that asked for frames
    // would be reporting a cost it was causing — one dirty view redraws the
    // whole window.
    utassert(ShellRootShowFpsMonitor(&cx, FpsHudRequest{}));
    frame->Reset();
    window.animFrame = false;
    utassert(EntityRender(&app, &window, frame, root.id) != nullptr);
    utassert(!window.animFrame);
    utassert(ShellRootHideFpsMonitor(&cx));

    // Every anchor a script can name resolves, and one it cannot is refused
    // rather than falling back to a corner — which is what lets the binding
    // list the valid ones back at the author.
    FpsAnchor named = FpsAnchor::TopRight;
    utassert(!FpsAnchorFromName(StrL("middle"), &named));
    int anchors = 0;
    SeqStrings all = FpsAnchorNames();
    for (Str name = SeqStrFirst(all); len(name) > 0; name = SeqStrNext(name)) {
        utassert(FpsAnchorFromName(name, &named));
        anchors++;
    }
    utassert(anchors == 8);
    utassert(!ShellRootFpsMonitorVisible(&cx));

    // The monitor the HUD drew through samples resources on the executor, and
    // its completion reaches back for the App that spawned it. Both die with
    // this frame, so the job is drained and the monitor dropped while they are
    // still here rather than left for whichever suite drains next.
    ExecWaitIdle(5000);
    auto* monitor = KeyedState<Entity<FpsMonitor>>(
        &cx, (uint32_t)HashClickId(StrL("gpui-fps-monitor")));
    utassert(monitor && monitor->IsValid());
    if (monitor && monitor->IsValid()) {
        EntityDrop(&app, monitor->id);
        *monitor = {};
    }
    EntityDrop(&app, root.id);
    ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

// A right press on a virtual list row reports the row's key and the press
// itself, with local_position measured from the row's own box. Ported from
// the on_item_secondary_click half of crates/shell/src/tests/render.rs.
static void VirtualListRowsReportASecondaryPress() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (!runtime) return;
    ViewType* type = runtime->LoadSource(
        StrL("virtual-secondary.js"),
        StrL("import { View, div } from 'gpui';\n"
             "import { v_virtual_list } from 'gpui-base';\n"
             "globalThis.pressKey = ''; globalThis.pressButton = '';\n"
             "globalThis.pressLocalX = -1; globalThis.pressShift = false;\n"
             "export default class Main extends View {\n"
             "  render(cx) { return v_virtual_list('rows', 4, 24,\n"
             "    index => 'row-' + index,\n"
             "    range => { const out = [];\n"
             "      for (let i = range.start; i < range.end; i++)\n"
             "        out.push(div().child('row ' + i));\n"
             "      return out; })\n"
             "    .on_item_secondary_click((key, event) => {\n"
             "      globalThis.pressKey = key;\n"
             "      globalThis.pressButton = event.button;\n"
             "      globalThis.pressLocalX = event.local_position.x;\n"
             "      globalThis.pressShift = event.modifiers.shift;\n"
             "    }); }\n"
             "}\n"),
        &error);
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    window.paint.app = &app;
    window.paint.window = &window;
    El* root =
        view.IsValid() ? EntityRender(&app, &window, frame, view.id) : nullptr;
    if (root) LayoutEl(&window.paint, root, 0, 0, 300, 400, 14, Rgba{});
    utassert(root != nullptr && !error.IsSet());
    El* firstRow = root ? root->first : nullptr;
    utassert(firstRow && firstRow->onMouseDown.IsValid());
    if (firstRow && firstRow->onMouseDown.IsValid()) {
        // A left press on the same row reports nothing: the row already
        // reports its click through on_item_click.
        MouseDownEvent left = {};
        left.button = MouseButton::Left;
        ListenerCall(&app, &window, firstRow->onMouseDown, &left);
        utassert(runtime->Eval(
            StrL("if (globalThis.pressKey !== '') throw new Error('left')"),
            StrL("press-left.js"), &error));
        MouseDownEvent press = {};
        press.button = MouseButton::Right;
        press.x = 30;
        press.y = 12;
        press.el = Bounds{10, 4, 100, 24};
        press.modifiers.shift = true;
        ListenerCall(&app, &window, firstRow->onMouseDown, &press);
    }
    utassert(runtime->Eval(
        StrL(
            "if (globalThis.pressKey !== 'row-0') throw new Error('key');\n"
            "if (globalThis.pressButton !== 'right') throw new "
            "Error('button');\n"
            "if (globalThis.pressLocalX !== 20) throw new Error('local');\n"
            "if (globalThis.pressShift !== true) throw new Error('modifiers')"),
        StrL("press-check.js"), &error));
    utassert(!error.IsSet());
    EntityDrop(&app, view.id);
    ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static bool EnvNameCharset(Str name) {
    if (!name) return false;
    for (int i = 0; i < len(name); i++) {
        unsigned char c = (unsigned char)name.s[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '_' || c == '(' || c == ')';
        if (!ok) return false;
    }
    return true;
}

static void ShellDefaultEnvironmentStaysPlain() {
    static const char* secrets[] = {
        "TOKEN", "SECRET", "PASSWORD", "PASSWD",     "CREDENTIAL",
        "KEY",   "AUTH",   "COOKIE",   "SESSION_ID", "BUS_ADDRESS",
    };
    int count = ShellDefaultEnvNameCount();
    utassert(count > 0);
    bool sawHome = false;
    for (int i = 0; i < count; i++) {
        Str name = Str(ShellDefaultEnvName(i));
        utassert(EnvNameCharset(name));
        if (StrEq(name, StrL("HOME"))) sawHome = true;
        for (int j = 0; j < i; j++) {
            utassert(!StrEq(name, Str(ShellDefaultEnvName(j))));
        }
        for (const char* secret : secrets) {
            utassert(!StrContains(name, Str(secret)));
        }
    }
    utassert(sawHome);
    Capabilities plain;
    utassert(!plain.MayShowEnvVariable(StrL("HTTP_PROXY")));
    utassert(!plain.MayShowEnvVariable(StrL("https_proxy")));
    utassert(!plain.MayShowEnvVariable(StrL("ALL_PROXY")));
    utassert(plain.MayShowEnvVariable(StrL("no_proxy")));
    Capabilities granted;
    granted.AddEnvVariable(StrL("HTTPS_PROXY"));
    utassert(granted.MayShowEnvVariable(StrL("https_proxy")));
    Capabilities spelling;
    spelling.AddEnvVariable(StrL("my_app_mode"));
    utassert(spelling.MayShowEnvVariable(StrL("PATH")));
    utassert(spelling.MayShowEnvVariable(StrL("Path")));
    utassert(spelling.MayShowEnvVariable(StrL("MY_APP_MODE")));
    utassert(spelling.MayShowEnvVariable(StrL("editor")));
    utassert(!spelling.MayShowEnvVariable(StrL("GITHUB_TOKEN")));
}

// text_encoder_and_decoder_follow_the_encoding_standard, plus the
// process/os surface that checkin adds. The script stays ASCII; the
// Unicode is written as JS escapes.
static void ShellTextCodingAndProcessSurface() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { div, View } from 'gpui-kit';\n"
        "import { homedir } from 'os';\n"
        "import { env } from 'process';\n"
        "function codes(text) {\n"
        "  const out = [];\n"
        "  for (let i = 0; i < text.length; i++) "
        "out.push(text.charCodeAt(i));\n"
        "  return out.join(',');\n"
        "}\n"
        "export default class Probe extends View {\n"
        "  render() {\n"
        "    const encoder = new TextEncoder();\n"
        "    const bytes = encoder.encode('A\\u{1F600}');\n"
        "    if (encoder.encoding !== 'utf-8') throw new Error('encoding');\n"
        "    if ([...bytes].join(',') !== '65,240,159,152,128')\n"
        "      throw new Error('encode ' + [...bytes].join(','));\n"
        "    const back = new TextDecoder().decode(bytes);\n"
        "    if (codes(back) !== '65,55357,56832')\n"
        "      throw new Error('round ' + codes(back));\n"
        "    const bad = new TextDecoder().decode(new Uint8Array([0xff]));\n"
        "    if (bad.length !== 1 || bad.charCodeAt(0) !== 0xFFFD)\n"
        "      throw new Error('fffd ' + codes(bad));\n"
        "    if (typeof env !== 'object' || env === null) throw new "
        "Error('env');\n"
        "    if (typeof homedir !== 'function') throw new Error('homedir');\n"
        "    let fatal = 'accepted';\n"
        "    try {\n"
        "      new TextDecoder('utf-8', { fatal: true }).decode(new "
        "Uint8Array([0xff]));\n"
        "    } catch (error) {\n"
        "      fatal = error instanceof TypeError ? 'TypeError' : 'other';\n"
        "    }\n"
        "    if (fatal !== 'TypeError') throw new Error('fatal ' + fatal);\n"
        "    let label = 'accepted';\n"
        "    try { new TextDecoder('latin1'); }\n"
        "    catch (error) {\n"
        "      label = error instanceof RangeError ? 'RangeError' : 'other';\n"
        "    }\n"
        "    if (label !== 'RangeError') throw new Error('label ' + label);\n"
        "    const target = new Uint8Array(4);\n"
        "    const into = encoder.encodeInto('a\\u4e2d\\u4e2d', target);\n"
        "    if (into.read !== 2 || into.written !== 4)\n"
        "      throw new Error('into ' + into.read + ':' + into.written);\n"
        "    if ([...target].join(',') !== '97,228,184,173')\n"
        "      throw new Error('dest ' + [...target].join(','));\n"
        "    const lone = [...encoder.encode('\\ud800')].join(',');\n"
        "    if (lone !== '239,191,189') throw new Error('lone ' + lone);\n"
        "    const bom = new Uint8Array([0xef, 0xbb, 0xbf, 0x61]);\n"
        "    if (new TextDecoder().decode(bom).length !== 1) throw new "
        "Error('bom');\n"
        "    if (new TextDecoder('utf-8', { ignoreBOM: true "
        "}).decode(bom).length !== 2)\n"
        "      throw new Error('ignore');\n"
        "    const view = new DataView(bytes.buffer, bytes.byteOffset, 1);\n"
        "    if (new TextDecoder().decode(view) !== 'A') throw new "
        "Error('view');\n"
        "    const full = encoder.encode('h\\u00e9\\u4e2d\\u{1F600}');\n"
        "    const streamed = new TextDecoder('utf8');\n"
        "    const a = streamed.decode(full.subarray(0, 4), { stream: true "
        "});\n"
        "    const b = streamed.decode(full.subarray(4, 9), { stream: true "
        "});\n"
        "    const c = streamed.decode(full.subarray(9));\n"
        "    if (codes(a) !== '104,233') throw new Error('sa ' + codes(a));\n"
        "    if (codes(b) !== '20013') throw new Error('sb ' + codes(b));\n"
        "    if (codes(c) !== '55357,56832') throw new Error('sc ' + "
        "codes(c));\n"
        "    return div().child('coded');\n"
        "  }\n"
        "}\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("text-coding.js"), source, &error)
                : nullptr;
    ViewObject* object =
        type && runtime
            ? runtime->Instantiate(type, &window, &app, nullptr, &error)
            : nullptr;
    Arena* output = ArenaNew();
    Str rendered = object && runtime
                       ? runtime->RenderToSpec(output, object, &window, &app,
                                               {}, nullptr, &error)
                       : Str{};
    if (error.IsSet()) {
        fprintf(stderr, "text-coding: %.*s\n", len(error.message),
                error.message.s ? error.message.s : "");
    }
    utassert(!error.IsSet() && StrContains(rendered, StrL("coded")));
    ViewObjectRelease(object);
    ViewTypeRelease(type);
    ArenaDelete(output);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

// crates/shell runtime FailureText, tidy_stack, and describe_value.
static void ScriptFailuresFoldToOneLine() {
    Arena* arena = ArenaNew();
    FailureText split = FailureTextParse(
        arena, StrL("interrupted\n    at walk (scan.js:1:2)\n"));
    utassert(StrEq(split.summary, StrL("interrupted")));
    utassert(StrEq(split.detail, StrL("    at walk (scan.js:1:2)")));
    utassert(split.expandable);
    FailureText shortText = FailureTextParse(arena, StrL("a short message"));
    utassert(!shortText.detail);
    utassert(!shortText.expandable);

    StrBuilder longLine(arena);
    for (int i = 0; i < 97; i++) longLine.AppendChar('a');
    FailureText longText = FailureTextParse(arena, longLine.TakeStr());
    utassert(!longText.detail);
    utassert(longText.expandable);

    Str stack = StrL(
        "    at <anonymous> (eval_script:36:15)\n"
        "    at walk (/app/lib/scan.js?v=1:237:72)\n"
        "    at walk (/app/lib/scan.js?v=1:237:72)\n"
        "    at walk (/app/lib/scan.js?v=1:237:72)\n"
        "    at render (/app/main.js?v=12:870:21)\n");
    Str tidy = TidyStack(arena, stack);
    const char* folded =
        "    at walk (/app/lib/scan.js:237:72) \xC3\x97"
        "3\n"
        "    at render (/app/main.js:870:21)";
    utassert(StrEq(tidy, Str(folded)));
    utassert(StrEq(TidyStack(arena, StrL("    at f (/app/query.js?v=:1:2)")),
                   StrL("    at f (/app/query.js?v=:1:2)")));

    char cwd[kMaxPath];
    PlatGetCwd(cwd, kMaxPath);
    StrBuilder forward(arena);
    forward.Append(Str(cwd));
    forward.Append(StrL("/src/main.js:12: unexpected token"));
    FailureText relative = FailureTextParse(arena, forward.TakeStr());
    utassert(StrEq(relative.summary, StrL("src/main.js:12: unexpected token")));
    StrBuilder backward(arena);
    backward.Append(Str(cwd));
    backward.Append(StrL("\\src\\main.js:12: unexpected token"));
    relative = FailureTextParse(arena, backward.TakeStr());
    utassert(
        StrEq(relative.summary, StrL("src\\main.js:12: unexpected token")));
    FailureText external =
        FailureTextParse(arena, StrL("/opt/runtime/internal.js:3: host error"));
    utassert(StrEq(external.summary,
                   StrL("/opt/runtime/internal.js:3: host error")));

    char spoken[32];
    SpokenDuration(0.020, spoken, (int)sizeof(spoken));
    utassert(StrEq(Str(spoken), StrL("20 ms")));
    SpokenDuration(0.100, spoken, (int)sizeof(spoken));
    utassert(StrEq(Str(spoken), StrL("100 ms")));
    SpokenDuration(1, spoken, (int)sizeof(spoken));
    utassert(StrEq(Str(spoken), StrL("1 s")));
    SpokenDuration(2, spoken, (int)sizeof(spoken));
    utassert(StrEq(Str(spoken), StrL("2 s")));

    ScriptInterruption slot = {};
    utassert(!ExplainInterruption(arena, StrL("interrupted"), &slot));
    slot.set = true;
    slot.scoped = true;
    slot.phase = ScopePhase::Render;
    slot.budget = 2;
    utassert(!ExplainInterruption(arena, StrL("nope"), &slot));
    utassert(slot.set);
    Str explained = ExplainInterruption(arena, StrL("interrupted"), &slot);
    utassert(StrContains(explained, StrL("render() ran for 2 s")));
    utassert(StrContains(explained,
                         StrL("move slow work such as scanning or parsing")));
    utassert(!slot.set);
    utassert(!ExplainInterruption(arena, StrL("interrupted"), &slot));
    ArenaDelete(arena);
}

static void ScriptThrowsSayWhatWasThrown() {
    struct Case {
        const char* expr;
        const char* first;
    };
    const Case cases[] = {
        {"null", "A script threw null instead of an Error."},
        {"undefined", "A script threw undefined instead of an Error."},
        {"({ code: 7 })", "A script threw {\"code\":7} instead of an Error."},
        {"'plain text'", "plain text"},
    };
    App app;
    Window window;
    window.app = &app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (!runtime) {
        AppGlobalClear(&app);
        return;
    }
    for (const Case& c : cases) {
        ShellErrorClear(&error);
        Str source =
            StrDup(fmt("import { View, div } from 'gpui';\n"
                       "export default class Main extends View {\n"
                       "  render() { throw %s; }\n"
                       "}\n",
                       Str(c.expr)));
        ViewType* type = runtime->LoadSource(StrL("thrown.js"), source, &error);
        ViewObject* object =
            type ? runtime->Instantiate(type, &window, &app, nullptr, &error)
                 : nullptr;
        RenderSnapshot* snapshot =
            object ? runtime->BuildSnapshot(object, &window, &app, {}, nullptr,
                                            &error)
                   : nullptr;
        int line = 0;
        if (error.IsSet()) {
            while (line < len(error.message) && error.message.s[line] != '\n')
                line++;
        }
        if (!error.IsSet() ||
            !StrEq(Str(error.message.s, line), Str(c.first))) {
            fprintf(stderr, "thrown %s -> %.*s\n", c.expr,
                    error.IsSet() ? len(error.message) : 0,
                    error.IsSet() && error.message.s ? error.message.s : "");
        }
        utassert(snapshot == nullptr);
        utassert(error.IsSet());
        utassert(StrEq(Str(error.message.s, line), Str(c.first)));
        delete snapshot;
        ViewObjectRelease(object);
        ViewTypeRelease(type);
        StrFree(source);
    }
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static bool ShellTreeContains(El* element, Str text) {
    if (!element) return false;
    if (element->kind == ElKind::Text && element->text.s &&
        StrContains(element->text, text)) {
        return true;
    }
    for (El* child = element->first; child; child = child->next) {
        if (ShellTreeContains(child, text)) return true;
    }
    return false;
}

static bool CollectClickListeners(El* element, Str text, Listener* out, int cap,
                                  int* count) {
    if (!element || !out || !count) return false;
    int mark = *count;
    if (element->listener.IsValid() && *count < cap)
        out[(*count)++] = element->listener;
    if (element->kind == ElKind::Text && StrEq(element->text, text))
        return true;
    for (El* child = element->first; child; child = child->next) {
        if (CollectClickListeners(child, text, out, cap, count)) return true;
    }
    *count = mark;
    return false;
}

static El* DrawShellView(App* app, Window* window, Entity<ScriptView> view,
                         Arena** frame) {
    if (*frame) ArenaDelete(*frame);
    *frame = ArenaNew();
    window->frameArena = *frame;
    window->paint.app = app;
    window->paint.window = window;
    El* root =
        view.IsValid() ? EntityRender(app, window, *frame, view.id) : nullptr;
    if (root) LayoutEl(&window->paint, root, 0, 0, 300, 400, 14, Rgba{});
    return root;
}

// engine/quickjs/mod.rs component_callback_value_tests:
// a delegate that describes plain content publishes no callback generation.
static void PlainInlineDelegateSkipsItsCallbackSnapshot() {
    App app;
    Window window;
    window.app = &app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime && !error.IsSet());
    if (!runtime) return;
    Str source = StrL(
        "import { View, div } from 'gpui'; "
        "export default class Main extends View { render() { "
        "  return div().child(div().on_click(() => { "
        "    const content = div().child('plain'); "
        "    return globalThis.withHandler ? content.on_click(() => {}) : "
        "content; "
        "  })); "
        "} }");
    ViewType* type =
        runtime->LoadSource(StrL("callback-free-delegate.js"), source, &error);
    auto view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = nullptr;
    DrawShellView(&app, &window, view, &frame);
    auto* state = view.Get(&app);
    utassert(state && state->snapshot && !error.IsSet());
    if (state && state->snapshot) {
        const shell::ComponentCallback callback{FirstCallback(state->snapshot)};
        int generations = runtime->LiveCallbackGenerations();
        Ctx cx = {&app, &window, frame, view.id};
        Str failure;
        for (int i = 0; i < 12; i++) {
            El* result = callback.BuildInteractiveWith(runtime, nullptr, 0, &cx,
                                                       &failure);
            utassert(result && !failure.s &&
                     ShellTreeContains(result, StrL("plain")));
            utassert(len(state->frameSnapshots) == 0 &&
                     runtime->LiveCallbackGenerations() == generations);
            DrawShellView(&app, &window, view, &frame);
            cx.a = frame;
            utassert(len(state->frameDescriptions) == 0);
        }
        utassert(runtime
                     ->Eval(StrL("globalThis.withHandler = true"), {}, &error));
        El* result =
            callback.BuildInteractiveWith(runtime, nullptr, 0, &cx, &failure);
        utassert(result && !failure.s);
        utassert(len(state->frameSnapshots) == 1 &&
                 runtime->LiveCallbackGenerations() == generations + 1);
        DrawShellView(&app, &window, view, &frame);
        utassert(runtime->LiveCallbackGenerations() == generations);
    }
    if (view.IsValid()) EntityDrop(&app, view.id);
    if (frame) ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

// host.rs logging_an_error_says_what_went_wrong_and_where.
static void LoggingAnErrorSaysWhatWentWrongAndWhere() {
    App app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (runtime) {
        Arena* arena = ArenaNew();
        Str line = runtime->ConsolePrintable(
            arena,
            StrL("function load() { return new TypeError('no such file') } "
                 "load()"),
            StrL("main.js"), &error);
        utassert(StrStartsWith(line, StrL("TypeError: no such file\n")));
        utassert(StrContains(line, StrL("at load (main.js:1")));
        Str object = runtime->ConsolePrintable(arena, StrL("({ ok: true })"),
                                               StrL("main.js"), &error);
        utassert(StrEq(object, StrL("{\"ok\":true}")));
        ArenaDelete(arena);
        runtime->Release();
    }
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static void ShellLongTypeErrorStaysWhole() {
    JSRuntime* rt = JS_NewRuntime();
    JSContext* ctx = rt ? JS_NewContext(rt) : nullptr;
    utassert(ctx != nullptr);
    if (!ctx) {
        if (rt) JS_FreeRuntime(rt);
        return;
    }
    StrBuilder body;
    for (int i = 0; i < 400; i++) body.AppendChar('x');
    body.Append(StrL(" and then what to do instead"));
    Str text = body.TakeStr();
    JS_ThrowTypeError(ctx, "%.*s", len(text), text.s);
    JSValue exc = JS_GetException(ctx);
    JSValue message = JS_GetPropertyStr(ctx, exc, "message");
    JSValue stack = JS_GetPropertyStr(ctx, exc, "stack");
    const char* messageText = JS_ToCString(ctx, message);
    utassert(JS_IsError(exc));
    utassert(messageText && strstr(messageText, text.s) != nullptr);
    utassert(JS_IsString(stack));
    JS_FreeCString(ctx, messageText);
    JS_FreeValue(ctx, stack);
    JS_FreeValue(ctx, message);
    JS_FreeValue(ctx, exc);
    StrFree(text);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static void ShellSetsNoHeapCeiling() {
    App app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (runtime) {
        utassert(runtime->MallocLimit() <= 0);
        runtime->Release();
    }
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

// Script that keeps `count` strings of a kibibyte or more.
static bool KeepKibibytes(ShellRuntime* runtime, int count, ShellError* error) {
    TempStr source =
        fmt("globalThis.kept = []; "
            "for (let i = 0; i < %d; i++) kept.push(i + '-'.repeat(1024)); "
            "kept.length",
            count);
    return runtime->Eval(source, StrL("<heap>"), error);
}

static void AHeapLimitStopsTheScriptAndNotTheRuntime() {
    App app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (runtime) {
        runtime->SetHeapLimit(32 << 20);
        utassert(!KeepKibibytes(runtime, 64 << 10, &error));
        utassert(
            StrContains(error.message, StrL("The script ran out of memory")) &&
            StrContains(error.message, StrL("32 MiB")));
        // What the failed script kept is still in the heap until it is let go.
        ShellErrorClear(&error);
        utassert(runtime->DeleteGlobal(StrL("kept")));
        utassert(KeepKibibytes(runtime, 1 << 10, &error));
        Arena* arena = ArenaNew();
        Str kept = runtime->ConsolePrintable(arena, StrL("kept.length"),
                                             StrL("<heap>"), &error);
        utassert(StrEq(kept, StrL("1024")));
        ArenaDelete(arena);
        runtime->Release();
    }
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static void AHeapLimitCanBeLiftedFromAHostFunction() {
    App app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (runtime) {
        runtime->SetHeapLimit(32 << 20);
        utassert(!KeepKibibytes(runtime, 64 << 10, &error));
        // C++ has no runtime lock, so the host can lift the limit while the
        // failed script's heap is still held, as Rust does from a host
        // function.
        runtime->SetHeapLimit(0);
        ShellErrorClear(&error);
        utassert(KeepKibibytes(runtime, 64 << 10, &error));
        Arena* arena = ArenaNew();
        Str kept = runtime->ConsolePrintable(arena, StrL("kept.length"),
                                             StrL("<heap>"), &error);
        utassert(StrEq(kept, StrL("65536")));
        ArenaDelete(arena);
        runtime->Release();
    }
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

static void ShellExplainsRunningOutOfMemory() {
    JSRuntime* rt = JS_NewRuntime();
    JSContext* ctx = rt ? JS_NewContext(rt) : nullptr;
    utassert(ctx != nullptr);
    if (!ctx) {
        if (rt) JS_FreeRuntime(rt);
        return;
    }
    JS_SetMemoryLimit(rt, (size_t)16 << 20);
    const char* bareSrc = "globalThis.bare = new Error()";
    JSValue bareMade =
        JS_Eval(ctx, bareSrc, strlen(bareSrc), "<oom>", JS_EVAL_TYPE_GLOBAL);
    utassert(!JS_IsException(bareMade));
    JS_FreeValue(ctx, bareMade);
    const char* fill =
        "globalThis.kept = []; while (true) kept.push({ path: 'x'.repeat(64) + "
        "kept.length })";
    JSValue result =
        JS_Eval(ctx, fill, strlen(fill), "<oom>", JS_EVAL_TYPE_GLOBAL);
    utassert(JS_IsException(result));
    JSValue exc = JS_GetException(ctx);
    bool thrownNull = JS_IsNull(exc);
    Str message = {};
    if (!thrownNull) {
        JSValue prop = JS_GetPropertyStr(ctx, exc, "message");
        const char* text = JS_ToCString(ctx, prop);
        if (text) message = StrDup(Str(text));
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, prop);
    }
    Arena* arena = ArenaNew();
    Str explained = ExplainOutOfMemory(arena, ctx, message, thrownNull);
    utassert(StrStartsWith(explained, StrL("The script ran out of memory")));
    utassert(StrContains(explained, StrL("16 MiB")));
    JS_FreeValue(ctx, exc);
    // The error whose message could not be allocated.
    Str bare = ExplainOutOfMemory(arena, ctx, {}, false);
    utassert(StrStartsWith(bare, StrL("The script ran out of memory")));
    // Deleting the property is what the Rust test does. Compiling another
    // script here can fail while the heap is still at the limit, which
    // would leave the array in place.
    JSValue global = JS_GetGlobalObject(ctx);
    JSAtom kept = JS_NewAtom(ctx, "kept");
    if (!JS_IsException(global) && kept != JS_ATOM_NULL) {
        JS_DeleteProperty(ctx, global, kept, 0);
    }
    if (JS_HasException(ctx)) {
        JSValue ignored = JS_GetException(ctx);
        JS_FreeValue(ctx, ignored);
    }
    JS_FreeAtom(ctx, kept);
    JS_FreeValue(ctx, global);
    JS_RunGC(rt);
    Str after = ExplainOutOfMemory(arena, ctx, {}, true);
    utassert(!after.s || len(after) == 0);
    Str bareAfter = ExplainOutOfMemory(arena, ctx, {}, false);
    utassert(!bareAfter.s || len(bareAfter) == 0);
    StrFree(message);
    ArenaDelete(arena);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static Str ShellForwardPath(Arena* arena, Str path) {
    StrBuilder out(arena);
    for (int i = 0; i < len(path); i++) {
        out.AppendChar(path.s[i] == '\\' ? '/' : path.s[i]);
    }
    return out.TakeStr();
}

static void ShellOpenPathIsConfinedToTheReadGrant() {
    Arena* arena = ArenaNew();
    char cwd[kMaxPath];
    PlatGetCwd(cwd, kMaxPath);
    Str root = StrDup(arena, fmt("%s/shell_open_path_test", Str(cwd)));
    root = ShellForwardPath(arena, root);
#if !GPUI_OS_WASM
    FsResult made;
    Str fsError;
    utassert(FsRun(FsOperation::MakeDirectory, Str(cwd),
                   StrL("shell_open_path_test"), {}, true, &made, &fsError));
    utassert(FsRun(FsOperation::Write, root, StrL("notes.txt"), StrL("hello"),
                   false, &made, &fsError));
    made.Free();
    StrFree(fsError);
#endif
    Capabilities granted;
    granted.AddReadRoot(root);
    PolicyUpdateDefaultCapabilities(granted);
    App app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (runtime) {
        utassert(!runtime->Eval(StrL("globalThis.__open_path(undefined, "
                                     "'/etc/hosts')"),
                                StrL("open-path-outside.js"), &error));
        utassert(StrContains(error.message, StrL("capabilities.fs.read")));
#if !GPUI_OS_WASM
        Str missing = StrDup(arena, fmt("globalThis.__open_path(undefined, "
                                        "'%s/missing.txt')",
                                        root));
        ShellErrorClear(&error);
        utassert(!runtime->Eval(missing, StrL("open-path-missing.js"), &error));
        utassert(StrContains(error.message, StrL("cannot open")));
        Str notes = StrDup(arena, fmt("globalThis.__open_path(undefined, "
                                      "'%s/notes.txt')",
                                      root));
        ShellErrorClear(&error);
        utassert(!runtime->Eval(notes, StrL("open-path-file.js"), &error));
        utassert(StrContains(error.message, StrL("needs a live host call")));
        Str directory = StrDup(arena, fmt("globalThis.__open_path(undefined, "
                                          "'%s')",
                                          root));
        ShellErrorClear(&error);
        utassert(!runtime->Eval(directory, StrL("open-path-dir.js"), &error));
        utassert(StrContains(error.message, StrL("needs a live host call")));
#endif
        runtime->Release();
    }
    ShellErrorClear(&error);
    AppGlobalClear(&app);
    Capabilities denied;
    PolicyUpdateDefaultCapabilities(denied);
    ArenaDelete(arena);
}

// launch.rs programs_are_told_from_documents.
static void ProgramsAreToldFromDocuments() {
#if GPUI_OS_WASM
    // The browser filesystem cannot create the files this classification
    // reads, and an unresolved path is treated as a program.
    return;
#else
    char cwd[kMaxPath];
    PlatGetCwd(cwd, kMaxPath);
    Str root = StrDup(fmt("%s/shell_launch_test", Str(cwd)));
    FsResult made;
    Str fsError;
    utassert(FsRun(FsOperation::MakeDirectory, Str(cwd),
                   StrL("shell_launch_test"), {}, true, &made, &fsError));
    Str folder = StrDup(fmt("%s/folder", root));
    utassert(FsRun(FsOperation::MakeDirectory, root, StrL("folder"), {}, true,
                   &made, &fsError));
#if GPUI_OS_WINDOWS
    const char* programs[] = {"a.bat", "a.CMD", "a.exe", "a.lnk",
                              "a.js",  "a.msi", "a.jar"};
#elif GPUI_OS_MAC
    const char* programs[] = {"a.command", "a.TOOL", "a.app", "a.terminal",
                              "a.jar"};
#else
    const char* programs[] = {"a.desktop", "a.AppImage", "a.jar"};
#endif
    int programCount = (int)(sizeof(programs) / sizeof(programs[0]));
    for (int i = 0; i < programCount; i++) {
        utassert(FsRun(FsOperation::Write, root, Str(programs[i]), StrL(""),
                       false, &made, &fsError));
        Str path = StrDup(fmt("%s/%s", root, Str(programs[i])));
        utassert(LaunchRunsWhenOpened(path));
        StrFree(path);
    }
    const char* documents[] = {"a.txt", "a.pdf", "a.png", "README"};
    for (const char* name : documents) {
        utassert(FsRun(FsOperation::Write, root, Str(name), StrL(""), false,
                       &made, &fsError));
        Str path = StrDup(fmt("%s/%s", root, Str(name)));
        utassert(!LaunchRunsWhenOpened(path));
        StrFree(path);
    }
    utassert(!LaunchRunsWhenOpened(folder));
#if !GPUI_OS_WINDOWS && !GPUI_OS_WASM
    Str link = StrDup(fmt("%s/harmless.txt", root));
    Str target = StrDup(fmt("%s/%s", root, Str(programs[0])));
    unlink(link.s);
    utassert(symlink(target.s, link.s) == 0);
    utassert(LaunchRunsWhenOpened(link));
    StrFree(link);
    StrFree(target);
#endif
#if GPUI_OS_MAC
    Str readme = StrDup(fmt("%s/README", root));
    Str notes = StrDup(fmt("%s/a.txt", root));
    utassert(PlatMakeExecutable(readme.s));
    utassert(PlatMakeExecutable(notes.s));
    utassert(LaunchRunsWhenOpened(readme));
    utassert(!LaunchRunsWhenOpened(notes));
    utassert(FsRun(FsOperation::MakeDirectory, root, StrL("Bundle"), {}, true,
                   &made, &fsError));
    Str bundleRoot = StrDup(fmt("%s/Bundle", root));
    utassert(FsRun(FsOperation::MakeDirectory, bundleRoot, StrL("Contents"), {},
                   true, &made, &fsError));
    Str contents = StrDup(fmt("%s/Bundle/Contents", root));
    utassert(FsRun(FsOperation::MakeDirectory, contents, StrL("MacOS"), {},
                   true, &made, &fsError));
    utassert(LaunchRunsWhenOpened(bundleRoot));
    StrFree(contents);
    StrFree(readme);
    StrFree(notes);
    StrFree(bundleRoot);
#endif
    made.Free();
    StrFree(fsError);
    StrFree(folder);
    StrFree(root);
#endif
}

// host.rs open_path_runs_a_program_only_with_an_execute_grant.
static void ShellOpenPathRunsAProgramOnlyWithAnExecuteGrant() {
    Arena* arena = ArenaNew();
    char cwd[kMaxPath];
    PlatGetCwd(cwd, kMaxPath);
    Str root = StrDup(arena, fmt("%s/shell_open_program_test", Str(cwd)));
    root = ShellForwardPath(arena, root);
#if !GPUI_OS_WASM
#if GPUI_OS_WINDOWS
    const char* name = "run.bat";
#elif GPUI_OS_MAC
    const char* name = "run.command";
#else
    const char* name = "run.desktop";
#endif
    FsResult made;
    Str fsError;
    utassert(FsRun(FsOperation::MakeDirectory, Str(cwd),
                   StrL("shell_open_program_test"), {}, true, &made, &fsError));
    utassert(FsRun(FsOperation::Write, root, Str(name), StrL(""), false, &made,
                   &fsError));
    made.Free();
    StrFree(fsError);
    Str program = StrDup(arena, fmt("%s/%s", root, Str(name)));
#endif
    Capabilities read;
    read.AddReadRoot(root);
    PolicyUpdateDefaultCapabilities(read);
    App app;
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (runtime) {
#if !GPUI_OS_WASM
        Str open = StrDup(
            arena, fmt("globalThis.__open_path(undefined, '%s')", program));
        utassert(!runtime->Eval(open, StrL("open-program.js"), &error));
        utassert(StrContains(error.message, StrL("capabilities.fs.execute")));
        Str commands[1] = {program};
        Capabilities execute = read;
        execute.SetExecute(ExecuteGrant::Allowed(commands, 1));
        PolicyUpdateDefaultCapabilities(execute);
        ShellErrorClear(&error);
        utassert(!runtime->Eval(open, StrL("open-program-granted.js"), &error));
        utassert(StrContains(error.message, StrL("needs a live host call")));
#endif
        runtime->Release();
    }
    ShellErrorClear(&error);
    AppGlobalClear(&app);
    Capabilities denied;
    PolicyUpdateDefaultCapabilities(denied);
    ArenaDelete(arena);
}

static void ShellProcessCarriesSplitUtf8AndLines() {
    Utf8Carry utf8;
    Utf8CarryInit(&utf8);
    const uint8_t zhong[] = {0xE4, 0xB8, 0xAD};
    StrBuilder decoded;
    for (int i = 0; i < 3; i++) {
        Str part = Utf8CarryDecode(&utf8, zhong + i, 1);
        decoded.Append(part);
        StrFree(part);
    }
    Str whole = decoded.TakeStr();
    utassert(StrEq(whole, StrL("\xE4\xB8\xAD")));
    StrFree(whole);

    Utf8CarryInit(&utf8);
    const uint8_t grin[] = {0xF0, 0x9F, 0x98, 0x80};
    StrBuilder emoji;
    for (int i = 0; i < 4; i++) {
        Str part = Utf8CarryDecode(&utf8, grin + i, 1);
        emoji.Append(part);
        StrFree(part);
    }
    whole = emoji.TakeStr();
    utassert(StrEq(whole, StrL("\xF0\x9F\x98\x80")));
    StrFree(whole);

    Utf8CarryInit(&utf8);
    const uint8_t bad[] = {'a', 0xFF, 'b'};
    Str invalid = Utf8CarryDecode(&utf8, bad, 3);
    utassert(StrEq(invalid, StrL("a\xEF\xBF\xBD"
                                 "b")));
    StrFree(invalid);

    LineCarry lines;
    LineCarryInit(&lines);
    Vec<Str> out;
    utassert(LineCarryPush(&lines, StrL("a"), &out) == 0);
    utassert(LineCarryPush(&lines, StrL("b\nc"), &out) == 0);
    utassert(LineCarryPush(&lines, StrL("\r\nd"), &out) == 0);
    Str tail = LineCarryFinish(&lines);
    if (tail.s) VecAppend(out, tail);
    utassert(len(out) == 3);
    if (len(out) == 3) {
        utassert(StrEq(out[0], StrL("ab")));
        utassert(StrEq(out[1], StrL("c")));
        utassert(StrEq(out[2], StrL("d")));
    }
    for (int i = 0; i < len(out); i++) StrFree(out[i]);
    VecReset(out);
    LineCarryFree(&lines);

    LineCarry strict;
    LineCarryInit(&strict, 4);
    utassert(LineCarryPush(&strict, StrL("abcd\n"), &out) == 0);
    utassert(LineCarryPush(&strict, StrL("abcde\n"), &out) == -1);
    LineCarryFree(&strict);
    for (int i = 0; i < len(out); i++) StrFree(out[i]);
    VecReset(out);

    LineCarry capped;
    LineCarryInit(&capped, 4, true);
    utassert(LineCarryPush(&capped, StrL("abcd\r\nabc"), &out) == 0);
    utassert(LineCarryPush(&capped, StrL("def"), &out) == 1);
    utassert(LineCarryPush(&capped, StrL("fg\nxy\n123456\nok"), &out) == 1);
    utassert(LineCarryPush(&capped, StrL("\r"), &out) == 0);
    utassert(LineCarryPush(&capped, StrL("\n"), &out) == 0);
    utassert(len(out) == 3);
    if (len(out) == 3) {
        utassert(StrEq(out[0], StrL("abcd")));
        utassert(StrEq(out[1], StrL("xy")));
        utassert(StrEq(out[2], StrL("ok")));
    }
    for (int i = 0; i < len(out); i++) StrFree(out[i]);
    VecReset(out);
    LineCarryFree(&capped);
}

static void ARowRegistersItsOwnHandlerWithoutAccumulating() {
    App app;
    Window window;
    window.app = &app;
    component::Init(&app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui';\n"
        "import { v_flex, v_virtual_list } from 'gpui-base';\n"
        "export default class Rows extends View {\n"
        "  init() { this.range = [0, 0]; this.clicked = -1; this.refused = ''; "
        "}\n"
        "  render(cx) {\n"
        "    return v_flex().w(300).h(400).child(\n"
        "      v_flex().h(200).child(\n"
        "        v_virtual_list('rows', 500, 20, index => String(index), range "
        "=> {\n"
        "          this.range = [range.start, range.end];\n"
        "          const items = [];\n"
        "          for (let index = range.start; index < range.end; index++) "
        "{\n"
        "            const row = div().h(20).child('row ' + index);\n"
        "            const at = index;\n"
        "            row.on_click((_event, cx) => { this.refused = 'row' + at; "
        "cx.notify(); });\n"
        "            items.push(row);\n"
        "          }\n"
        "          return items;\n"
        "        }).on_item_click((key, cx) => { this.clicked = key; "
        "cx.notify(); })\n"
        "      )\n"
        "    ).child('range ' + this.range[0] + '..' + this.range[1] +\n"
        "      ' clicked ' + this.clicked + ' refused ' + this.refused);\n"
        "  }\n"
        "}\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("row-handlers.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = nullptr;
    El* root = DrawShellView(&app, &window, view, &frame);
    utassert(root != nullptr && !error.IsSet());
    Listener clicks[8];
    int clickCount = 0;
    utassert(
        CollectClickListeners(root, StrL("row 2"), clicks, 8, &clickCount));
    utassert(clickCount >= 2);
    ClickEvent click = {};
    for (int i = clickCount - 1; i >= 0 && i >= clickCount - 2; i--) {
        ListenerCall(&app, &window, clicks[i], &click);
    }
    root = DrawShellView(&app, &window, view, &frame);
    utassert(ShellTreeContains(root, StrL("refused row2")));
    utassert(ShellTreeContains(root, StrL("clicked 2")));
    int settled = runtime ? runtime->LiveCallbacks() : 0;
    for (int i = 0; i < 20; i++) {
        root = DrawShellView(&app, &window, view, &frame);
    }
    utassert(runtime && runtime->LiveCallbacks() <= settled + 2);
    if (view.IsValid()) EntityDrop(&app, view.id);
    if (frame) ArenaDelete(frame);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
}

#if GPUI_OS_WINDOWS
static void PumpShellTimers(ShellRuntime* runtime, Window* window, int slices) {
    for (int i = 0; i < slices; i++) {
        ExecDrain();
        if (runtime) {
            ShellError jobs = {};
            runtime->DrainJobs(1024, &jobs);
            ShellErrorClear(&jobs);
        }
        if (window) {
            // A due time of 0 is what a one-shot uses to mark itself dead.
            // Forcing that value makes WindowTimerTick delete every repeating
            // timer it did not reach, which is what happens when an earlier
            // child exits and cancels its own timer mid-pass. A positive
            // instant that is already due still fires, and a timer the pass
            // skipped survives to the next one.
            double now = TimeNow();
            if (now <= 0) now = 1;
            for (int t = 0; t < len(window->timers); t++)
                window->timers[t].dueAt = now;
            WindowTimerTick(window);
        }
        PlatSleepMs(20);
    }
}
#endif

static void ShellProcessSpawnStreamsAndRunTakesOptions() {
#if GPUI_OS_WINDOWS
    Arena* arena = ArenaNew();
    char cwd[kMaxPath];
    PlatGetCwd(cwd, kMaxPath);
    Str dir = ShellForwardPath(
        arena, StrDup(arena, fmt("%s/shell_proc_cwd", Str(cwd))));
    FsResult made;
    Str fsError;
    utassert(FsRun(FsOperation::MakeDirectory, Str(cwd), StrL("shell_proc_cwd"),
                   {}, true, &made, &fsError));
    made.Free();
    StrFree(fsError);

    Str commands[] = {StrL("cmd.exe"), StrL("ping.exe")};
    ExecuteGrant execute = ExecuteGrant::Allowed(commands, 2);
    Capabilities granted;
    granted.SetExecute(execute);
    granted.AddReadRoot(dir);
    PolicyUpdateDefaultCapabilities(granted);

    App app;
    Window window;
    window.app = &app;
    VecAppend(app.windows, &window);
    component::Init(&app);
    ExecInit();
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(&app, &error);
    utassert(runtime != nullptr);
    if (!runtime) {
        AppGlobalClear(&app);
        Capabilities denied;
        PolicyUpdateDefaultCapabilities(denied);
        ArenaDelete(arena);
        return;
    }

    utassert(!runtime->Eval(StrL("process.spawn('not-granted.exe', [])"),
                            StrL("spawn-denied.js"), &error));
    utassert(StrContains(error.message, StrL("is not granted")));
    ShellErrorClear(&error);
    utassert(!runtime->Eval(StrL("process.spawn('cmd.exe', [], { stdin: 'nope' "
                                 "})"),
                            StrL("spawn-stdin.js"), &error));
    utassert(StrContains(error.message, StrL("options.stdin")));
    ShellErrorClear(&error);
    utassert(!runtime->Eval(
        StrL("process.spawn('cmd.exe', [], { cwd: 'C:/Windows' })"),
        StrL("spawn-cwd.js"), &error));
    utassert(StrContains(error.message, StrL("capabilities.fs.read")));

    Str source = StrDup(
        arena,
        fmt("import { View, div } from 'gpui';\n"
            "import process from 'process';\n"
            "globalThis.processResult = 'pending';\n"
            "globalThis.lines = [];\n"
            "globalThis.exitError = 'pending';\n"
            "globalThis.wrote = 'pending';\n"
            "globalThis.bareWrite = 'pending';\n"
            "export default class Main extends View {\n"
            "  init(props, cx) { cx.spawn(async cx => {\n"
            "    try {\n"
            "      const ran = await process.run('cmd.exe', ['/D', '/C', "
            "'cd'], "
            "{ cwd: '%s', timeoutMs: 15000 });\n"
            "      processResult = ran.code + '|' + ran.stdout;\n"
            "    } catch (e) { processResult = 'ERR ' + e.message; }\n"
            "    const streamed = process.spawn('cmd.exe', ['/D', '/C', 'echo "
            "hello'], { lines: true });\n"
            "    streamed.on('stdout', (text) => { lines.push(text); });\n"
            "    const slow = process.spawn('ping.exe', ['-n', '6', "
            "'127.0.0.1'], { timeoutMs: 100 });\n"
            "    slow.on('exit', (result) => { exitError = result && "
            "result.error ? String(result.error) : ('code ' + (result && "
            "result.code)); });\n"
            "    const piped = process.spawn('cmd.exe', ['/D', '/C', 'echo "
            "z'], { stdin: 'pipe' });\n"
            "    piped.end();\n"
            "    try { piped.write('more'); wrote = 'ok'; }\n"
            "    catch (e) { wrote = String(e); }\n"
            "    const bare = process.spawn('cmd.exe', ['/D', '/C', 'echo "
            "z']);\n"
            "    try { bare.write('more'); bareWrite = 'ok'; }\n"
            "    catch (e) { bareWrite = e.name + ' ' + e.message; }\n"
            "  }); }\n"
            "  render() { return div(); }\n"
            "}\n",
            dir));
    ShellErrorClear(&error);
    ViewType* type = runtime
                         ->LoadSource(StrL("process-spawn.js"), source, &error);
    Entity<ScriptView> view =
        type ? ScriptView::New(&app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Arena* frame = ArenaNew();
    window.frameArena = frame;
    El* root =
        view.IsValid() ? EntityRender(&app, &window, frame, view.id) : nullptr;
    utassert(root != nullptr && !error.IsSet());
    // process.run starts a cold cmd.exe before the streaming children exist,
    // so a fixed slice count can end before the 100 ms deadline is polled,
    // and on a loaded machine the ping's timeout can be delivered before the
    // echo child has started, let alone written. Keep ticking until every
    // child has reported, or the wall clock runs out.
    double deadline = TimeNow() + 20.0;
    while (TimeNow() < deadline) {
        PumpShellTimers(runtime, &window, 1);
        ShellError probe = {};
        bool delivered = runtime->Eval(
            StrL("if (processResult === 'pending' || "
                 "lines.indexOf('hello') < 0 || "
                 "String(exitError).indexOf('timed out after 100 ms') < "
                 "0) throw new Error('wait')"),
            StrL("process-timeout-wait.js"), &probe);
        ShellErrorClear(&probe);
        if (delivered) break;
    }
    utassert(runtime->Eval(
        StrL("if (processResult.indexOf('shell_proc_cwd') < 0) throw new "
             "Error(processResult)"),
        StrL("process-cwd.js"), &error));
    utassert(runtime->Eval(
        StrL("if (lines.indexOf('hello') < 0) throw new Error(JSON.stringify("
             "lines))"),
        StrL("process-lines.js"), &error));
    if (!runtime->Eval(
            StrL("if (exitError.indexOf('timed out after 100 ms') < 0) throw "
                 "new Error(exitError)"),
            StrL("process-timeout.js"), &error)) {
        fprintf(stderr, "process-timeout: %.*s\n", len(error.message),
                error.message.s ? error.message.s : "");
        utassert(false);
    } else {
        utassert(true);
    }
    utassert(runtime->Eval(
        StrL("if (wrote.indexOf('stdin has already been closed') < 0) throw "
             "new Error(wrote)"),
        StrL("process-write-end.js"), &error));
    utassert(runtime->Eval(
        StrL("if (bareWrite.indexOf('TypeError') < 0 || "
             "bareWrite.indexOf('needs a child spawned') < 0 || "
             "bareWrite.indexOf('ChildProcess.write(text):') >= 0) throw new "
             "Error(bareWrite)"),
        StrL("process-write-null.js"), &error));
    if (view.IsValid()) EntityDrop(&app, view.id);
    app.windows.len = 0;
    ArenaDelete(frame);
    runtime->Release();
    ShellErrorClear(&error);
    AppGlobalClear(&app);
    Capabilities denied;
    PolicyUpdateDefaultCapabilities(denied);
    ArenaDelete(arena);
#else
    utassert(true);
#endif
}

// render.rs
// a_textarea_that_submits_on_enter_keeps_the_line_break_for_shift_enter.
// Enter submits the text as it stands. Shift+Enter still inserts a break
// and still reports submit, with shift set. The action is dispatched
// rather than the Enter key: a test window types `\n` for an unhandled
// Enter, and base passes a submitting Enter on, which would put the break
// back. The line the view paints is also left on globalThis, because a
// release frame drops the element tree before the test can read it.
static void ATextareaThatSubmitsOnEnterKeepsTheLineBreakForShiftEnter() {
    App* app = TestAppNew();
    component::Init(app);
    ShellError error = {};
    ShellRuntime* runtime = ShellRuntime::New(app, &error);
    Str source = StrL(
        "import { View, div } from 'gpui-kit';\n"
        "import { Textarea, TextareaState } from 'gpui-base';\n"
        "export default class Composer extends View {\n"
        "  init() {\n"
        "    this.draft = TextareaState.new({ rows: 4 });\n"
        "    this.draft.set_submit_on_enter(true);\n"
        "    this.submits = [];\n"
        "    this.draft.on('submit', (event, cx) => {\n"
        "      const text = this.draft.value().replace(/\\n/g, '|');\n"
        "      this.submits.push(`${event.shift ? 'shift' : "
        "'enter'}=${text}`);\n"
        "      cx.notify();\n"
        "    });\n"
        "  }\n"
        "  render() {\n"
        "    globalThis.line = `submits:${this.submits.join(',')};`;\n"
        "    return div()\n"
        "      .child(Textarea.new(this.draft).w(300).h(100))\n"
        "      .child(globalThis.line);\n"
        "  }\n"
        "}\n");
    ViewType* type =
        runtime ? runtime->LoadSource(StrL("composer.js"), source, &error)
                : nullptr;
    Entity<ScriptView> view =
        type ? ScriptView::New(app, runtime, type) : Entity<ScriptView>{};
    ViewTypeRelease(type);
    Window* win =
        view.IsValid() ? TestWindowOpen(app, view, 400, 200) : nullptr;
    utassert(win != nullptr && !error.IsSet());
    if (error.IsSet()) {
        fprintf(stderr, "textarea-submit load: %.*s\n", len(error.message),
                error.message.s ? error.message.s : "");
    }
    InputState* state = nullptr;
    if (win) {
        for (int i = 0; i < len(win->accessibility); i++) {
            InputState* field = win->accessibility[i].input;
            if (field && InputIsMultiLine(field)) state = field;
        }
    }
    utassert(state && state->submitOnEnter);
    if (state) InputFocus(state, app, win);
    TestDraw(win);
    TestSimulateInput(win, StrL("send"));
    TestDispatchAction(win, input::Enter(), 0);
    TestDraw(win);
    bool entered =
        runtime &&
        runtime->Eval(StrL("if (globalThis.line !== 'submits:enter=send;') "
                           "throw new Error(String(globalThis.line));"),
                      StrL("textarea-submit-enter.js"), &error);
    if (!entered && error.IsSet()) {
        fprintf(stderr, "textarea-submit enter: %.*s\n", len(error.message),
                error.message.s ? error.message.s : "");
    }
    utassert(entered);
    ShellErrorClear(&error);
    TestDispatchAction(win, input::Enter(), 2);
    TestSimulateInput(win, StrL("two"));
    TestDispatchAction(win, input::Enter(), 0);
    TestDraw(win);
    bool after =
        runtime &&
        runtime->Eval(StrL("if (globalThis.line !== "
                           "'submits:enter=send,shift=send|,enter=send|two;') "
                           "throw new Error(String(globalThis.line));"),
                      StrL("textarea-submit-shift.js"), &error);
    if (!after && error.IsSet()) {
        fprintf(stderr, "textarea-submit shift: %.*s\n", len(error.message),
                error.message.s ? error.message.s : "");
    }
    utassert(after);
    utassert(state && StrEq(InputValue(state), StrL("send\ntwo")));
    TestAppFree(app);
    if (runtime) runtime->Release();
    ShellErrorClear(&error);
}

// depth.rs views mounted inside one another. The window open draws the
// first frame; one more draw is the second, which is where a cached
// snapshot used to recurse.
struct NestedViews {
    App* app = nullptr;
    ShellRuntime* runtime = nullptr;
    Window* win = nullptr;
    Entity<ScriptView> root = {};
    ShellError error = {};

    bool Open(Str source) {
        app = TestAppNew();
        component::Init(app);
        runtime = ShellRuntime::New(app, &error);
        ViewType* type =
            runtime ? runtime->LoadSource(StrL("nested.js"), source, &error)
                    : nullptr;
        root =
            type ? ScriptView::New(app, runtime, type) : Entity<ScriptView>{};
        ViewTypeRelease(type);
        win = root.IsValid() ? TestWindowOpen(app, root, 400, 300) : nullptr;
        return win != nullptr && !error.IsSet();
    }

    void DrawAgain() { TestDraw(win); }

    void Close() {
        TestAppFree(app);
        if (runtime) runtime->Release();
        ShellErrorClear(&error);
    }
};

// shell/src/tests/render.rs delivers a native pinch through a script handler.
static void ScriptPinchReceivesGeometryAndCanStopPropagation() {
    NestedViews world;
    bool opened = world.Open(StrL(R"JS(
import { View, div } from "gpui-kit";
export default class Map extends View {
  init() {
    globalThis.pinches = [];
    globalThis.parentPinches = 0;
  }
  render() {
    return div().w(200).h(140).p(20)
      .on_pinch(() => { globalThis.parentPinches++; })
      .child(div().w(110).h(80)
        .on_pinch((event, cx) => {
          globalThis.pinches.push(event);
          cx.stop_propagation();
        }));
  }
}
)JS"));
    utassert(opened);
    if (opened) {
        Modifiers modifiers;
        modifiers.shift = true;
        TestSimulatePinch(world.win, {38, 42}, 0, TouchPhase::Started);
        TestSimulatePinch(world.win, {38, 42}, 0.5f, TouchPhase::Moved,
                          modifiers);
        TestSimulatePinch(world.win, {38, 42}, 0, TouchPhase::Cancelled);
        TestSimulatePinch(world.win, {350, 250}, 0.5f);
        bool delivered = world.runtime
                             ->Eval(StrL(R"JS(
const [start, move, cancel] = globalThis.pinches;
if (globalThis.pinches.length !== 3 || globalThis.parentPinches !== 0 ||
    start.phase !== "started" || move.phase !== "moved" ||
    cancel.phase !== "cancelled" || move.delta !== 0.5 ||
    !move.modifiers.shift || move.position.x !== 38 ||
    move.position.y !== 42 || move.local_position.x !== 18 ||
    move.local_position.y !== 22 || move.bounds.width !== 110 ||
    move.bounds.height !== 80) {
  throw new Error(JSON.stringify([globalThis.pinches, globalThis.parentPinches]));
}
)JS"),
                                    StrL("pinch-check.js"), &world.error);
        if (!delivered && world.error.IsSet()) {
            fprintf(stderr, "pinch payload: %.*s\n", len(world.error.message),
                    world.error.message.s);
        }
        utassert(delivered);
    }
    world.Close();
}

static Entity<ScriptView> MountedChild(App* app, Entity<ScriptView> view) {
    Entity<ScriptView> none = {};
    ScriptView* self = view.Get(app);
    if (!self || !self->snapshot || !self->runtime) return none;
    const SpecArena* arena = self->snapshot->Specs();
    if (!arena) return none;
    int count = self->snapshot->Len();
    for (int i = 0; i < count; i++) {
        const SpecNode* node = arena->Node((SpecId)i);
        if (!node || node->component.kind != ComponentKind::ChildView) continue;
        none.id = self->runtime->NestedView(node->component.handle, app);
        return none;
    }
    return {};
}

static void ViewsMountedInsideEachOtherDrawNothing() {
    NestedViews world;
    bool opened = world.Open(
        StrL("import { View, div } from 'gpui-kit';\n"
             "class A extends View { render() { return div().child('a').child("
             "globalThis.b); } }\n"
             "class B extends View { render() { return div().child('b').child("
             "globalThis.a); } }\n"
             "export default class Root extends View {\n"
             "  init(_props, cx) { globalThis.a = cx.new(A); globalThis.b = "
             "cx.new(B); }\n"
             "  render() { return div().child(globalThis.a); }\n"
             "}\n"));
    if (!opened && world.error.IsSet()) {
        fprintf(stderr, "nested mutual: %.*s\n", len(world.error.message),
                world.error.message.s ? world.error.message.s : "");
    }
    utassert(opened);
    if (opened) world.DrawAgain();
    Entity<ScriptView> a = MountedChild(world.app, world.root);
    Entity<ScriptView> b = MountedChild(world.app, a);
    Entity<ScriptView> back = MountedChild(world.app, b);
    ScriptView* aView = a.Get(world.app);
    ScriptView* bView = b.Get(world.app);
    utassert(aView && bView && back.id == a.id);
    utassert(aView && aView->refused == NestingRefusal::Reentered);
    utassert(bView && bView->refused == NestingRefusal::None);
    utassert(world.runtime && world.runtime->ReadMetrics().scriptRenders == 3);
    world.Close();
}

static void AViewMountedInsideItselfDrawsNothing() {
    NestedViews world;
    bool opened = world.Open(
        StrL("import { View, div } from 'gpui-kit';\n"
             "class A extends View { render() { return div().child('a').child("
             "globalThis.a); } }\n"
             "export default class Root extends View {\n"
             "  init(_props, cx) { globalThis.a = cx.new(A); }\n"
             "  render() { return div().child(globalThis.a); }\n"
             "}\n"));
    if (!opened && world.error.IsSet()) {
        fprintf(stderr, "nested self: %.*s\n", len(world.error.message),
                world.error.message.s ? world.error.message.s : "");
    }
    utassert(opened);
    if (opened) world.DrawAgain();
    Entity<ScriptView> a = MountedChild(world.app, world.root);
    Entity<ScriptView> inner = MountedChild(world.app, a);
    ScriptView* aView = a.Get(world.app);
    utassert(aView && inner.id == a.id);
    utassert(aView && aView->refused == NestingRefusal::Reentered);
    utassert(world.runtime && world.runtime->ReadMetrics().scriptRenders == 2);
    world.Close();
}

static void APanelThatMountsItsOwnDockDrawsNothing() {
    NestedViews world;
    bool opened = world.Open(StrL(
        "import { View, div } from 'gpui-kit';\n"
        "import { DockArea, dock_area } from 'gpui-base';\n"
        "class Panel extends View {\n"
        "  render() { return div().size_full().child(dock_area("
        "globalThis.dock)); }\n"
        "}\n"
        "export default class Root extends View {\n"
        "  init(_props, cx) {\n"
        "    DockArea.register_panel('panel', Panel);\n"
        "    globalThis.dock = DockArea.new('cycle');\n"
        "    globalThis.dock.add_panel(cx.new(Panel), { name: 'panel' });\n"
        "  }\n"
        "  render() { return div().size_full().child(dock_area("
        "globalThis.dock)); }\n"
        "}\n"));
    if (!opened && world.error.IsSet()) {
        fprintf(stderr, "nested dock: %.*s\n", len(world.error.message),
                world.error.message.s ? world.error.message.s : "");
    }
    utassert(opened);
    if (opened) world.DrawAgain();
    utassert(world.runtime && world.runtime->ReadMetrics().scriptRenders == 2);
    world.Close();
}

static void AChainOfViewsIsCutAtTheNestingBound() {
    NestedViews world;
    bool opened = world.Open(
        StrL("import { View, div } from 'gpui-kit';\n"
             "class Link extends View {\n"
             "  init(props) { this.index = props.index; }\n"
             "  render() {\n"
             "    const next = globalThis.chain[this.index + 1];\n"
             "    return next ? div().child(next) : div().child('end');\n"
             "  }\n"
             "}\n"
             "export default class Root extends View {\n"
             "  init(_props, cx) {\n"
             "    globalThis.chain = [];\n"
             "    for (let i = 0; i < 500; i++) "
             "globalThis.chain.push(cx.new(Link, { index: i }));\n"
             "  }\n"
             "  render() { return div().child(globalThis.chain[0]); }\n"
             "}\n"));
    if (!opened && world.error.IsSet()) {
        fprintf(stderr, "nested chain: %.*s\n", len(world.error.message),
                world.error.message.s ? world.error.message.s : "");
    }
    utassert(opened);
    if (opened) world.DrawAgain();
    Entity<ScriptView> chain[32];
    int count = 0;
    if (world.root.IsValid()) {
        chain[0] = world.root;
        count = 1;
        while (count < 32) {
            Entity<ScriptView> next = MountedChild(world.app, chain[count - 1]);
            if (!next.IsValid()) break;
            chain[count++] = next;
        }
    }
    int drawn = (int)(kMaxNestedViewDepth / 3);
    utassert(count == drawn + 2);
    for (int i = 0; i < drawn && i < count; i++) {
        ScriptView* view = chain[i].Get(world.app);
        utassert(view && view->refused == NestingRefusal::None);
    }
    ScriptView* cut = count > drawn ? chain[drawn].Get(world.app) : nullptr;
    utassert(cut && cut->refused == NestingRefusal::TooDeep);
    ScriptView* past =
        count > drawn + 1 ? chain[drawn + 1].Get(world.app) : nullptr;
    utassert(past && past->snapshot == nullptr);
    world.Close();
}

static void ViewsAtTheNestingBoundAreDrawn() {
    int second = (int)kMaxNestedViewDepth - 3 - 41 - 1;
    TempStr source =
        fmt("import { View, div } from 'gpui-kit';\n"
            "import { Checkbox } from 'gpui-base';\n"
            "class Link extends View {\n"
            "  init(props) { this.index = props.index; }\n"
            "  render() {\n"
            "    const next = globalThis.chain[this.index + 1];\n"
            "    let node = next ? div().child(next) : div().child('end');\n"
            "    const levels = [40, %d, 2][this.index];\n"
            "    for (let level = 3; level <= levels; level++) {\n"
            "      node = Checkbox.new('checkbox-' + level).child(node);\n"
            "    }\n"
            "    return node;\n"
            "  }\n"
            "}\n"
            "export default class Root extends View {\n"
            "  init(_props, cx) {\n"
            "    globalThis.chain = [0, 1, 2].map((index) => cx.new(Link, { "
            "index }));\n"
            "  }\n"
            "  render() { return div().child(globalThis.chain[0]); }\n"
            "}\n",
            second);
    NestedViews world;
    bool opened = world.Open(source);
    if (!opened && world.error.IsSet()) {
        fprintf(stderr, "nested bound: %.*s\n", len(world.error.message),
                world.error.message.s ? world.error.message.s : "");
    }
    utassert(opened);
    if (opened) world.DrawAgain();
    Entity<ScriptView> chain[8];
    int count = 0;
    if (world.root.IsValid()) {
        chain[0] = world.root;
        count = 1;
        while (count < 8) {
            Entity<ScriptView> next = MountedChild(world.app, chain[count - 1]);
            if (!next.IsValid()) break;
            chain[count++] = next;
        }
    }
    utassert(count == 4);
    for (int i = 0; i < 3 && i < count; i++) {
        ScriptView* view = chain[i].Get(world.app);
        utassert(view && view->refused == NestingRefusal::None);
        if (view && view->snapshot) {
            uint32_t expect = i == 0 ? 2u : i == 1 ? 40u : (uint32_t)second;
            utassert(view->snapshot->Height() == expect);
        }
    }
    ScriptView* last = count > 3 ? chain[3].Get(world.app) : nullptr;
    utassert(last && last->refused == NestingRefusal::TooDeep);
    world.Close();
}

static void AViewUnderTwoParentsIsDrawnUnderBoth() {
    NestedViews world;
    bool opened = world.Open(StrL(
        "import { View, div } from 'gpui-kit';\n"
        "class Shared extends View { render() { return div().child('shared'); "
        "} }\n"
        "class Holder extends View { render() { return "
        "div().child(globalThis.shared); } }\n"
        "export default class Root extends View {\n"
        "  init(_props, cx) {\n"
        "    globalThis.shared = cx.new(Shared);\n"
        "    this.left = cx.new(Holder);\n"
        "    this.right = cx.new(Holder);\n"
        "  }\n"
        "  render() { return div().child(this.left).child(this.right); }\n"
        "}\n"));
    if (!opened && world.error.IsSet()) {
        fprintf(stderr, "nested shared: %.*s\n", len(world.error.message),
                world.error.message.s ? world.error.message.s : "");
    }
    utassert(opened);
    if (opened) world.DrawAgain();
    Entity<ScriptView> left = MountedChild(world.app, world.root);
    Entity<ScriptView> shared = MountedChild(world.app, left);
    ScriptView* sharedView = shared.Get(world.app);
    utassert(sharedView && sharedView->refused == NestingRefusal::None);
    utassert(sharedView && sharedView->snapshot != nullptr);
    utassert(world.runtime && world.runtime->ReadMetrics().scriptRenders == 4);
    world.Close();
}

void TestShellCore() {
    TestSuite("shell_core");
    BridgedValuesMatchJavaScriptConversions();
    RuntimeMetricsSeparateScriptNativeAndFrames();
    CapabilitiesAreDenyFirstAndScoped();
    AGetNeedsAGrantForItsSchemeHostPortAndPath();
    FilesystemGrantsReturnRootRelativeAuthority();
    PoliciesFreezeCapabilityGrants();
    ScopeGenerationsExpireAdoptAndRefuseReentry();
    SpecElementsAreSingleUseValues();
    SpecDescriptionDepthIsBounded();
    ScriptPinchReceivesGeometryAndCanStopPropagation();
    ViewsMountedInsideEachOtherDrawNothing();
    AViewMountedInsideItselfDrawsNothing();
    APanelThatMountsItsOwnDockDrawsNothing();
    AChainOfViewsIsCutAtTheNestingBound();
    ViewsAtTheNestingBoundAreDrawn();
    AViewUnderTwoParentsIsDrawnUnderBoth();
    SpecsAndSnapshotsDumpWithoutEnteringTheVm();
    ThemeTokenNamesAndValuesComeFromTheTheme();
    RenderContextExposesFrozenGenerationBoundTheme();
    ScriptThemesAndOpenUrlsFollowHostScopeRules();
    RuntimeLoadsRendersAndRetiresCallbacks();
    CallbackArenaRetiresOnlyIndexedGenerations();
    PlainInlineDelegateSkipsItsCallbackSnapshot();
    RuntimeAbortsFailedSnapshotTransactions();
    ScriptFailuresFoldToOneLine();
    ScriptThrowsSayWhatWasThrown();
    ShellTemplatesRecordOnceAndFillPerCall();
    ShellStructureFingerprintsCountRepeatedShapes();
    RuntimeLoadsOnlyModulesInsideTheApplicationRoot();
    ShellSourceWatchReloadsAtomically();
    ShellHostModulesBridgePlainDataAndPromises();
    ShellTypeDeclarationsMatchRuntimeAndRefreshImportDirectories();
    AnImportWithoutJsKeepsTheDotsInItsName();
    PublishedSnapshotsMaterializeToNativeElements();
    ShellHostsHtmlAndMarkdownTextViews();
    TextViewDocumentImageUrlsObeyGetGrants();
    TextViewDocumentImageRedirectsReauthorizeEachHop();
    TextViewDocumentImageRedirectsPreserveAuthorizedGet();
    TextViewDocumentImageRequestsBoundBodiesAndRedirects();
    TextViewDocumentSvgImagesCannotReadLocalFiles();
    TextViewDocumentImagesRequirePolicy();
    TextViewDataImagesCannotBypassPolicy();
    TextViewDocumentImagesKeepPoliciesSeparate();
    TextViewDocumentImagesGoWithTheView();
    TextViewDocumentImageDeadlineCoversEveryRedirect();
    ImageElementsRequirePolicy();
    ApplicationImagesKeepLoadingFromAssets();
    TheLastDashArrayCallWins();
    ShellMaterializesStateTemplatesInputsAndPaths();
    ShellWithoutCatalogRefusesGpuiComponent();
    ShellHostsInlineTokenOperationsAndRenderers();
    ShellRootHostsDialogsSheetsAndToasts();
    ScriptViewsReuseSnapshotsUntilNotified();
    ALoopSwingsBetweenItsValuesWithoutTheScript();
    MotionRejectsInvalidRepeatingPolicies();
    FramesAndSpinSurviveTheScriptRender();
    NativeRepeatingMotionCosts();
    RetainedScriptStateSurvivesFramesAndDispatchesEvents();
    InputAndTextareaStatesReadBackTheirSelection();
    NestedScriptViewsRetainUpdateRollbackAndRelease();
    AScriptCatchesTheRetainedEntityLimitOfAView();
    VirtualListsRenderOneVisibleBatch();
    VirtualListRowsReportASecondaryPress();
    AVirtualListScrollHandleReportsItsPosition();
    OverflowScrollbarScrollsBothAxes();
    AUniformListDescribesOnlyTheVisibleWindowAndFollowsTheScroll();
    AUniformListReportsWhichRowWasClicked();
    AListMeasuresEachItemAndFollowsTheScroll();
    AListReportsWhichItemWasClicked();
    TheSearchTriesTheLikelyPlacesFirstAndEveryIndexOnce();
    AListKeepsTheReaderOnTheirItemWhenTheCountChanges();
    AListReportsItsVisibleRangeHoweverItChanged();
    AListReportsOnlyItemsVisibleAfterItsPadding();
    AListCanLoadOlderItemsWhenTheReaderReachesTheTop();
    AListFollowingItsTailStaysAtTheEndUntilTheReaderScrollsUp();
    AFollowModeOtherThanNormalOrTailIsRefused();
    AListReportsItsVisibleRangeWhileFollowingItsTail();
    ATextareaThatSubmitsOnEnterKeepsTheLineBreakForShiftEnter();
    LazyListsShareTheItemBudgetAndRefuseNesting();
    EveryCloseDismissesBeforeItCloses();
    ScriptThemesCarryATypeScale();
    ScriptViewsRebuildOnlyWhenThePaletteMoves();
    ScriptOverlaysRebuildFromTheStateTheyCloseOver();
    ScriptsSwitchOnARootOwnedPerformanceHud();
    ShellSandboxWithholdsCompilersAndSharedPrototypeWrites();
    ShellSchedulerResumesPromisesInTaskScope();
    ShellStorageAndAuthorityFreeModulesWork();
    ShellStorageWritesRevisionsInOrderAndFlushes();
    StorageAccountsForEscapesBeforeMutating();
    ShellProcessRefusesUnsafeBatchArguments();
    ShellProcessRunIsBoundedAndPromiseBased();
    ShellFilesystemUsesGrantedHandleRelativePaths();
    ShellAssetsStayInsideTheApplicationRoot();
    ShellCryptoAndCompressionMatchStandardRuntime();
    DecompressionStopsAtMaxOutputLength();
    ShellFetchFollowsOnlyLocationRedirectStatuses();
    ShellFetchRedirectsRewriteMethodAndBody();
    ShellFetchOriginComparesSchemeHostAndEffectivePort();
    ShellFetchRedirectsKeepCredentialsOnTheirOrigin();
    ShellFetchGrantsBindMethodSchemePortAndPath();
    ShellHttpGrantRefusesEncodedSeparatorsAndDotSegments();
    ShellFetchProhibitsTheHeadersTheClientOwns();
    ShellFetchRejectsMalformedHeaders();
    ShellFetchChecksEveryGetTargetBeforeContact();
    ShellAccessibilityRolesMirrorUpstream();
    ShellDockPanelsPersistAndChromeRunsInLayoutScope();
    AnExecuteStringOtherThanTheWildcardIsRefused();
    ShellPluginManifestsDiscoverAuthorizeAndUnload();
    IncompatibleShellVersionsAreRejectedBeforeDiscovery();
    MalformedShellVersionsAreErrorsNotPanics();
    APluginCanImportEveryManagerHostModule();
    ShellDefaultEnvironmentStaysPlain();
    ShellTextCodingAndProcessSurface();
    LoggingAnErrorSaysWhatWentWrongAndWhere();
    ShellLongTypeErrorStaysWhole();
    ShellSetsNoHeapCeiling();
    AHeapLimitStopsTheScriptAndNotTheRuntime();
    AHeapLimitCanBeLiftedFromAHostFunction();
    ShellExplainsRunningOutOfMemory();
    ShellOpenPathIsConfinedToTheReadGrant();
    ProgramsAreToldFromDocuments();
    ShellOpenPathRunsAProgramOnlyWithAnExecuteGrant();
    ShellProcessCarriesSplitUtf8AndLines();
    ARowRegistersItsOwnHandlerWithoutAccumulating();
    ShellProcessSpawnStreamsAndRunTakesOptions();
}
