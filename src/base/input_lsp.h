#ifndef GPUI_BASE_INPUT_LSP_H_
#define GPUI_BASE_INPUT_LSP_H_
/* Source-shaped LSP contracts from crates/base/src/input/editor/lsp.

   Rust's providers return Task<Result<T>>. Async tasks are outside this
   runtime's standing scope, so these trait objects are explicit function
   tables over the synchronous provider callbacks InputState already runs.
   The data, ownership, limits, menus, and cache/update boundaries remain the
   same. */

#include "base/input_editor.h"

namespace gpui {

struct CompletionMenuOptions {
    float maxWidth = kCompletionMenuMaxW;

    static CompletionMenuOptions Default() { return {}; }
};

struct CompletionProvider {
    void* data = nullptr;
    CompletionFn completions = nullptr;
    InlineCompletionFn inlineCompletion = nullptr;
    CompletionTriggerFn isCompletionTrigger = nullptr;
    CompletionResolveFn resolveCompletions = nullptr;
    float inlineCompletionDebounceMs = kInlineCompletionDebounceMs;

    bool IsValid() const { return completions != nullptr; }
    void Install(InputState* state, CompletionMenuOptions options = {}) const;
};

struct CodeActionProvider {
    void* data = nullptr;
    Str (*id)(void* data) = nullptr;
    CodeActionFn codeActions = nullptr;
    CodeActionPerformFn performCodeAction = nullptr;

    bool IsValid() const { return codeActions != nullptr; }
    Str Id() const { return id ? id(data) : Str{}; }
    void Install(InputState* state) const;
};

struct DefinitionProvider {
    void* data = nullptr;
    DefinitionFn definitions = nullptr;

    bool IsValid() const { return definitions != nullptr; }
    void Install(InputState* state) const;
};

struct DocumentColorProvider {
    void* data = nullptr;
    DocumentColorFn documentColors = nullptr;

    bool IsValid() const { return documentColors != nullptr; }
    void Install(InputState* state) const;
};

// A provider of document highlights: the places in the document that use the
// name at the caret.
//
// This is the editor counterpart of the LSP `textDocument/documentHighlight`
// request. The editor asks when the caret has rested for a moment on or beside
// a word, or a selection inside one word has, and fills the background of the
// ranges of the answer while it has focus in the active window. A range of kind
// Write gets a stronger fill.
//
// Moving the caret to another highlighted range keeps them all. Moving it
// elsewhere, or editing the text, removes them, and the editor asks again when
// the caret is at a word.
struct DocumentHighlightProvider {
    void* data = nullptr;
    DocumentHighlightsFn documentHighlights = nullptr;

    bool IsValid() const { return documentHighlights != nullptr; }
    void Install(InputState* state) const;
};

struct HoverProvider {
    void* data = nullptr;
    HoverFn hover = nullptr;

    bool IsValid() const { return hover != nullptr; }
    void Install(InputState* state) const;
};

// The signature of the call the caret is in, shown while its arguments are
// typed, with the parameter being typed highlighted. It opens on
// input::ShowSignatureHelp, or when text is typed for which
// isSignatureHelpTrigger answers true. While it is open, edits and caret moves
// ask again. An answer without signatures closes it, and so do Escape and
// losing focus.
struct SignatureHelpProvider {
    void* data = nullptr;
    SignatureHelpFn signatureHelp = nullptr;
    SignatureHelpTriggerFn isSignatureHelpTrigger = nullptr;

    bool IsValid() const { return signatureHelp != nullptr; }
    void Install(InputState* state) const;
};

// Finds the symbol at the caret and the edits that give it a new name, for
// input::Rename. Null `prepareRename` renames the word at the caret.
struct RenameProvider {
    void* data = nullptr;
    RenameFn rename = nullptr;
    PrepareRenameFn prepareRename = nullptr;

    bool IsValid() const { return rename != nullptr; }
    void Install(InputState* state) const;
};

struct DocumentRangeSemanticTokensProvider {
    void* data = nullptr;
    const Str* legend = nullptr;
    int nLegend = 0;
    SemanticTokensFn semanticTokens = nullptr;

    bool IsValid() const { return semanticTokens != nullptr; }
    void Install(InputState* state) const;
};

// Read-only labels placed between the editor's characters. The provider is
// asked for the whole document after a 100 ms debounce. A hint is drawn in the
// muted foreground color unless inlayHintColor gives another one.
struct InlayHintProvider {
    void* data = nullptr;
    InlayHintsFn inlayHints = nullptr;
    InlayHintColorFn inlayHintColor = nullptr;

    bool IsValid() const { return inlayHints != nullptr; }
    void Install(InputState* state) const;
};

// Rc<dyn Fn> in Rust: function plus explicit capture here.
struct ShowDocumentHandler {
    void* data = nullptr;
    ShowDocumentFn show = nullptr;

    bool IsValid() const { return show != nullptr; }
    bool Show(Str uri, bool external, Selection selection) const;
    void Install(InputState* state) const;
};

// Borrowed views of the retained overlay records. `Of` is the equivalent of
// Rust returning `&CompletionMenuState` / `&CodeActionMenuState`.
struct CompletionMenuState {
    bool open = false;
    int triggerStartOffset = -1;
    Str query = {};
    const CompletionItem* items = nullptr;
    int nItems = 0;
    int selected = 0;
    uint64_t revision = 0;

    static CompletionMenuState Of(const InputState* state);
    bool IsOpen() const { return open; }
    uint64_t Revision() const { return revision; }
};

struct CodeActionMenuState {
    bool open = false;
    const CodeActionItem* items = nullptr;
    int nItems = 0;
    int selected = 0;
    uint64_t revision = 0;

    static CodeActionMenuState Of(const InputState* state);
    bool IsOpen() const { return open; }
    uint64_t Revision() const { return revision; }
};

struct HoverPopoverState {
    Selection symbolRange = {};
    Str hover = {};
    bool open = false;

    static HoverPopoverState Of(const InputState* state);
};

// ServerCapabilities. Provider records are retained here and installed into
// the flattened InputState in one operation, instead of requiring callers to
// populate runtime fields piecemeal.
struct Lsp {
    InputState* state = nullptr;
    CompletionProvider completionProvider = {};
    Vec<CodeActionProvider> codeActionProviders;
    HoverProvider hoverProvider = {};
    DefinitionProvider definitionProvider = {};
    DocumentColorProvider documentColorProvider = {};
    DocumentHighlightProvider documentHighlightProvider = {};
    DocumentRangeSemanticTokensProvider semanticTokensProvider = {};
    InlayHintProvider inlayHintProvider = {};
    SignatureHelpProvider signatureHelpProvider = {};
    // Renames the symbol at the caret for input::Rename, which does nothing
    // without one.
    RenameProvider renameProvider = {};
    ShowDocumentHandler showDocument = {};
    CompletionMenuOptions completionMenu = {};
    // completion_highlighter. Private in Rust; the three methods below are
    // how a host reads and replaces it. Defaults to highlight_prefix.
    CompletionHighlighter completionHighlighter = {nullptr, HighlightPrefix};

    Lsp() = default;
    Lsp(const Lsp&) = delete;
    Lsp& operator=(const Lsp&) = delete;

    Lsp& Completion(const CompletionProvider& provider);
    Lsp& AddCodeAction(const CodeActionProvider& provider);
    Lsp& Hover(const HoverProvider& provider);
    Lsp& Definition(const DefinitionProvider& provider);
    Lsp& DocumentColors(const DocumentColorProvider& provider);
    Lsp& DocumentHighlights(const DocumentHighlightProvider& provider);
    Lsp& SemanticTokens(const DocumentRangeSemanticTokensProvider& provider);
    Lsp& InlayHints(const InlayHintProvider& provider);
    Lsp& SignatureHelp(const SignatureHelpProvider& provider);
    Lsp& Rename(const RenameProvider& provider);
    Lsp& ShowDocuments(const ShowDocumentHandler& handler);
    Lsp& CompletionMenu(const CompletionMenuOptions& options);
    // with_completion_highlighter / set_completion_highlighter /
    // completion_highlighter. Set copies the matcher onto an installed
    // editor and asks that window to repaint an open menu.
    Lsp& WithCompletionHighlighter(CompletionHighlighter highlighter);
    void SetCompletionHighlighter(CompletionHighlighter highlighter);
    CompletionHighlighter GetCompletionHighlighter() const;
    void Install(InputState* input);
    void Update();
    void Reset();
    int DocumentColorsForRange(Selection visible, DocumentColor* out,
                               int cap) const;
    int SemanticTokensForRange(Selection visible,
                               const HighlightStyleResolver& resolver,
                               TextSpan* out, int cap) const;
};

} // namespace gpui
#endif // GPUI_BASE_INPUT_LSP_H_
