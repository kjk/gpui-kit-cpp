/* crates/base/src/input/editor data and projection facades. */

#include "base/input_editor.h"
#include "base/input.h"
#include "base/input_tokens.h"
#include "unicode-linebreak/unicode_linebreak.h"

#include <math.h>

namespace gpui {

// Deletes the entry with `id` from a list of owned entries, keeping the
// order of the rest. False when there is none.
template <typename T>
static bool RemoveOwnedById(Vec<T*>* entries, uint64_t id) {
    for (int i = 0; i < len(entries); i++) {
        if ((*entries)[i]->id == id) {
            delete (*entries)[i];
            for (int k = i; k + 1 < len(entries); k++) {
                (*entries)[k] = (*entries)[k + 1];
            }
            entries->len--;
            return true;
        }
    }
    return false;
}

static const SyntaxContext kDefaultNotIn[] = {SyntaxContext::String,
                                              SyntaxContext::Comment};
static const BracketPair kDefaultBrackets[] = {
    {StrL("("), StrL(")")},
    {StrL("["), StrL("]")},
    {StrL("{"), StrL("}")},
};
static const AutoClosingPair kDefaultClosingPairs[] = {
    {StrL("("), StrL(")"), kDefaultNotIn, 2},
    {StrL("["), StrL("]"), kDefaultNotIn, 2},
    {StrL("{"), StrL("}"), kDefaultNotIn, 2},
    {StrL("\""), StrL("\""), kDefaultNotIn, 2},
    {StrL("'"), StrL("'"), kDefaultNotIn, 2},
};

LanguageConfig LanguageConfig::Default() {
    LanguageConfig out;
    out.brackets = kDefaultBrackets;
    out.nBrackets = dimof(kDefaultBrackets);
    out.autoClosingPairs = kDefaultClosingPairs;
    out.nAutoClosingPairs = dimof(kDefaultClosingPairs);
    out.hasAutoClosingPairs = true;
    out.autoCloseBefore = StrL(";:.,=}])>");
    return out;
}

static bool IndentClassMatch(Str cls, uint32_t c) {
    for (int i = 0; i < len(cls);) {
        if (cls.s[i] == '\\' && i + 1 < len(cls)) {
            i++;
        }
        uint32_t got = (uint8_t)cls.s[i];
        if (got == c) {
            return true;
        }
        i++;
    }
    return false;
}

static bool IndentAtom(Str pat, int* pi, Str text, int* ti);

// The `]` closing a character class whose body starts at `start`, stepping
// over escapes; -1 when the class is unterminated.
static int IndentClassEnd(Str pat, int start) {
    int end = start;
    while (end < len(pat) && pat.s[end] != ']') {
        if (pat.s[end] == '\\' && end + 1 < len(pat)) {
            end += 2;
        } else {
            end++;
        }
    }
    return end < len(pat) ? end : -1;
}

// Walk one atom in the pattern without looking at the text, so a following
// quantifier can be seen even when the atom matches zero times.
static bool IndentSkipAtom(Str pat, int* pi) {
    if (*pi >= len(pat)) {
        return false;
    }
    char c = pat.s[*pi];
    if (c == '^' || c == '$' || c == '*' || c == '+' || c == '?') {
        return false;
    }
    if (c == '.') {
        (*pi)++;
        return true;
    }
    if (c == '\\' && *pi + 1 < len(pat)) {
        *pi += 2;
        return true;
    }
    if (c == '[') {
        int end = IndentClassEnd(pat, *pi + 1);
        if (end < 0) {
            return false;
        }
        *pi = end + 1;
        return true;
    }
    (*pi)++;
    return true;
}

static bool IndentHere(Str pat, int pi, Str text, int ti) {
    for (;;) {
        if (pi >= len(pat)) {
            return ti >= len(text);
        }
        if (pat.s[pi] == '$') {
            return ti >= len(text) && IndentHere(pat, pi + 1, text, ti);
        }
        if (pat.s[pi] == '^') {
            if (ti != 0) {
                return false;
            }
            pi++;
            continue;
        }
        int atomPi = pi;
        if (!IndentSkipAtom(pat, &pi)) {
            return false;
        }
        char quant = 0;
        if (pi < len(pat) &&
            (pat.s[pi] == '*' || pat.s[pi] == '+' || pat.s[pi] == '?')) {
            quant = pat.s[pi++];
        }
        int afterAtom = pi;
        if (!quant) {
            int tryPi = atomPi;
            if (!IndentAtom(pat, &tryPi, text, &ti)) {
                return false;
            }
            continue;
        }
        int minN = quant == '+' ? 1 : 0;
        int maxN = quant == '?' ? 1 : 1024;
        int n = 0;
        int t = ti;
        while (n < maxN) {
            int tryT = t;
            int tryP = atomPi;
            if (!IndentAtom(pat, &tryP, text, &tryT)) {
                break;
            }
            t = tryT;
            n++;
        }
        while (n >= minN) {
            if (IndentHere(pat, afterAtom, text, t)) {
                return true;
            }
            if (n == minN) {
                break;
            }
            n--;
            t = ti;
            for (int k = 0; k < n; k++) {
                int tryP = atomPi;
                if (!IndentAtom(pat, &tryP, text, &t)) {
                    return false;
                }
            }
        }
        return false;
    }
}

static bool IndentEscape(char e, uint32_t c) {
    switch (e) {
        case 's':
            return c == ' ' || c == '\t' || c == '\n' || c == '\r';
        case 'S':
            return !(c == ' ' || c == '\t' || c == '\n' || c == '\r');
        case 'd':
            return c >= '0' && c <= '9';
        case 'w':
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '_';
        default:
            return (uint32_t)(uint8_t)e == c;
    }
}

// Match one atom of the pattern against the character at *ti, stepping *pi
// past the atom (as IndentSkipAtom does) and *ti past the character when it
// matched.
static bool IndentAtom(Str pat, int* pi, Str text, int* ti) {
    int start = *pi;
    if (!IndentSkipAtom(pat, pi)) {
        return false;
    }
    if (*ti >= len(text)) {
        return false;
    }
    char c = pat.s[start];
    uint32_t t = (uint8_t)text.s[*ti];
    bool ok = false;
    if (c == '.') {
        ok = true;
    } else if (c == '\\' && *pi - start == 2) {
        ok = IndentEscape(pat.s[start + 1], t);
    } else if (c == '[') {
        ok = IndentClassMatch(Str(pat.s + start + 1, *pi - start - 2), t);
    } else {
        ok = text.s[*ti] == c;
    }
    if (ok) {
        (*ti)++;
    }
    return ok;
}

bool IndentPatternMatch(Str pattern, Str text) {
    if (!pattern.s) {
        return false;
    }
    // Rust Regex::is_match is unanchored unless the pattern starts with `^`.
    if (len(pattern) > 0 && pattern.s[0] == '^') {
        return IndentHere(pattern, 0, text, 0);
    }
    for (int i = 0; i <= len(text); i++) {
        if (IndentHere(pattern, 0, text, i)) {
            return true;
        }
    }
    return false;
}

IndentationRules IndentationRules::FromPatterns(Str increase, Str decrease) {
    IndentationRules out;
    out.increasePattern = increase;
    out.decreasePattern = decrease;
    return out;
}

struct RegisteredLanguageConfig {
    Str name = {};
    LanguageConfig config = {};
};

struct LanguageSettings {
    Arena* arena = nullptr;
    LanguageProvider provider = {};
    // Bumped by every set_language_provider: Rust compares the provider's
    // Rc by pointer, and a replaced provider is a new one.
    uint64_t providerGeneration = 0;
    ArenaVec<RegisteredLanguageConfig> configs;

    LanguageSettings() { arena = ArenaNew(); }
    ~LanguageSettings() { ArenaDelete(arena); }
};

static Str LanguageCanonical(const LanguageSettings* settings, Arena* a,
                             Str name) {
    if (settings->provider.languageName) {
        return settings->provider
            .languageName(settings->provider.data, a, name);
    }
    char* copy = (char*)Alloc(a, len(name) + 1);
    if (!copy) {
        return {};
    }
    for (int i = 0; i < len(name); i++) {
        char c = name.s[i];
        copy[i] = c >= 'A' && c <= 'Z' ? (char)(c + ('a' - 'A')) : c;
    }
    copy[len(name)] = 0;
    return Str(copy, len(name));
}

static LanguageConfig LanguageConfigCopy(Arena* a,
                                         const LanguageConfig& source) {
    LanguageConfig out = source;
    out.autoCloseBefore = StrDup(a, source.autoCloseBefore);
    out.indentation
        .increasePattern = StrDup(a, source.indentation.increasePattern);
    out.indentation
        .decreasePattern = StrDup(a, source.indentation.decreasePattern);
    if (source.nBrackets > 0 && source.brackets) {
        BracketPair* pairs =
            (BracketPair*)Alloc(a, (int)sizeof(BracketPair) * source.nBrackets);
        out.brackets = pairs;
        for (int i = 0; i < source.nBrackets; i++) {
            pairs[i] = {StrDup(a, source.brackets[i].open),
                        StrDup(a, source.brackets[i].close)};
        }
    }
    if (source.nAutoClosingPairs > 0 && source.autoClosingPairs) {
        AutoClosingPair* pairs = (AutoClosingPair*)Alloc(
            a, (int)sizeof(AutoClosingPair) * source.nAutoClosingPairs);
        out.autoClosingPairs = pairs;
        for (int i = 0; i < source.nAutoClosingPairs; i++) {
            pairs[i] = source.autoClosingPairs[i];
            pairs[i].open = StrDup(a, source.autoClosingPairs[i].open);
            pairs[i].close = StrDup(a, source.autoClosingPairs[i].close);
            if (pairs[i].nNotIn > 0 && pairs[i].notIn) {
                auto* contexts = (SyntaxContext*)Alloc(
                    a, (int)sizeof(SyntaxContext) * pairs[i].nNotIn);
                memcpy(contexts, pairs[i].notIn,
                       (size_t)sizeof(SyntaxContext) * pairs[i].nNotIn);
                pairs[i].notIn = contexts;
            }
        }
    }
    return out;
}

void InputSetLanguageProvider(App* app, const LanguageProvider& provider) {
    if (app) {
        LanguageSettings* settings = AppGlobalEnsure<LanguageSettings>(app);
        settings->provider = provider;
        settings->providerGeneration++;
    }
}

void InputSetLanguageConfig(App* app, Str language,
                            const LanguageConfig& config) {
    if (!app || !language) {
        return;
    }
    LanguageSettings* settings = AppGlobalEnsure<LanguageSettings>(app);
    Str canonical = LanguageCanonical(settings, settings->arena, language);
    for (int i = len(settings->configs) - 1; i >= 0; i--) {
        if (StrEq(settings->configs[i].name, canonical)) {
            settings->configs[i]
                .config = LanguageConfigCopy(settings->arena, config);
            return;
        }
    }
    settings->configs
        .Append(settings->arena, {StrDup(settings->arena, canonical),
                                  LanguageConfigCopy(settings->arena, config)});
}

Str InputCanonicalLanguage(App* app, Arena* a, Str language) {
    if (!app) return language;
    return LanguageCanonical(AppGlobalEnsure<LanguageSettings>(app), a,
                             language);
}

LanguageConfig InputLanguageConfig(App* app, Str language) {
    if (!app) {
        return LanguageConfig::Default();
    }
    LanguageSettings* settings = AppGlobalEnsure<LanguageSettings>(app);
    Arena* temp = GetTempArena();
    Str canonical = LanguageCanonical(settings, temp, language);
    for (int i = len(settings->configs) - 1; i >= 0; i--) {
        Str registered =
            LanguageCanonical(settings, temp, settings->configs[i].name);
        if (StrEq(registered, canonical)) {
            return settings->configs[i].config;
        }
    }
    LanguageConfig out;
    if (settings->provider.config &&
        settings->provider.config(settings->provider.data, canonical, &out)) {
        return out;
    }
    return LanguageConfig::Default();
}

SyntaxContextProvider InputSyntaxContextProvider(App* app, Str language) {
    SyntaxContextProvider out;
    if (!app) {
        return out;
    }
    LanguageSettings* settings = AppGlobalEnsure<LanguageSettings>(app);
    Str canonical = LanguageCanonical(settings, GetTempArena(), language);
    if (settings->provider.syntaxContextProvider) {
        settings->provider
            .syntaxContextProvider(settings->provider.data, canonical, &out);
    }
    return out;
}

struct InputSyntaxCache {
    App* app = nullptr;
    uint64_t generation = 0;
    Str language = {}; // owned
    SyntaxContextProvider provider = {};
};

SyntaxContext InputSyntaxContextAt(InputState* s, App* app, Str text,
                                   int offset) {
    if (!s || !app) {
        return SyntaxContext::Code;
    }
    LanguageSettings* settings = AppGlobalEnsure<LanguageSettings>(app);
    Str language = s->highlighter.Language();
    InputSyntaxCache* cache = s->syntaxCache;
    if (!cache) {
        cache = new InputSyntaxCache();
        s->syntaxCache = cache;
    } else if (cache->app == app &&
               cache->generation == settings->providerGeneration &&
               StrEq(cache->language, language)) {
        return cache->provider.ContextAt(text, offset);
    }
    cache->app = app;
    cache->generation = settings->providerGeneration;
    StrFree(cache->language);
    cache->language = StrDup(language);
    cache->provider = InputSyntaxContextProvider(app, language);
    return cache->provider.ContextAt(text, offset);
}

void InputSyntaxCacheFree(InputState* s) {
    if (!s || !s->syntaxCache) {
        return;
    }
    StrFree(s->syntaxCache->language);
    delete s->syntaxCache;
    s->syntaxCache = nullptr;
}

Str TabSize::ToString(Arena* a) const {
    if (hardTabs) {
        return StrDup(a, StrL("\t"));
    }
    int n = std::max(0, tabSize);
    char* s = (char*)Alloc(a, n + 1);
    if (!s) {
        return {};
    }
    memset(s, ' ', (size_t)n);
    s[n] = 0;
    return Str(s, n);
}

int TabSize::OutdentLen(Str line) const {
    if (len(line) > 0 && line.s[0] == '\t') {
        return 1;
    }
    int n = 0;
    while (n < tabSize && n < len(line) && line.s[n] == ' ') {
        n++;
    }
    return n;
}

int TabSize::IndentCount(Str line) const {
    int tab = tabSize;
    int count = 0;
    for (int i = 0; i < len(line);) {
        uint32_t c = 0;
        int n = Utf8At(line, i, &c);
        if (n <= 0) {
            break;
        }
        if (c == '\t') {
            // The next stop, not another `tab_size` columns past the current
            // one: two spaces and a tab of 4 land on column 4.
            if (tab > 0) {
                count += tab - count % tab;
            }
        } else if (c == ' ') {
            count++;
        } else {
            break;
        }
        i += n;
    }
    return count;
}

namespace {

struct TabGlyph {
    int index = 0;
    float x = 0;
};

} // namespace

Str TextNoLineBreaks(Arena* a, Str text) {
    char* out = nullptr;
    for (int i = 0; i < len(text); i++) {
        unsigned char c = (unsigned char)text.s[i];
        unsigned char next =
            i + 1 < len(text) ? (unsigned char)text.s[i + 1] : 0;
        unsigned char third =
            i + 2 < len(text) ? (unsigned char)text.s[i + 2] : 0;
        bool ascii = c == 0x0b || c == 0x0c || c == 0x0d;
        bool nel = c == 0xc2 && next == 0x85;
        bool sep =
            c == 0xe2 && next == 0x80 && (third == 0xa8 || third == 0xa9);
        if (!ascii && !nel && !sep) {
            continue;
        }
        if (!out) {
            out = (char*)Alloc(a, len(text) + 1);
            if (!out) {
                return text;
            }
            memcpy(out, text.s, (size_t)len(text));
            out[len(text)] = 0;
        }
        if (ascii) {
            out[i] = ' ';
        } else if (nel) {
            out[i + 1] = '\xa0'; // U+00A0
        } else {
            out[i + 2] = '\x82'; // U+2002
        }
    }
    return out ? Str(out, len(text)) : text;
}

static double TabSnapped(double x) {
    // Glyph positions just short of a stop due to rounding count as on it.
    double snap = std::min(0.5, std::max(0.01, x * 1e-4));
    return x + snap;
}

double TabNextStop(double x, float stop) {
    double q = TabSnapped(x) / (double)stop;
    return (double)stop * (floor(q) + 1.0);
}

bool TabCertainStop(double x, double error, float stop, double* end) {
    if (stop <= 0) {
        return false;
    }
    double start = TabSnapped(x);
    double next = (double)stop * (floor(start / (double)stop) + 1.0);
    // The snap distance changes with the start, but by much less.
    error *= 1.0 + 1e-4;
    if (start - error >= next - (double)stop && start + error < next) {
        if (end) {
            *end = next;
        }
        return true;
    }
    return false;
}

float TabExpandedWidth(Str text, float stop,
                       float (*measure)(void* user, Str text), void* user) {
    if (!measure || len(text) <= 0) {
        return 0;
    }
    bool has = false;
    for (int i = 0; i < len(text); i++) {
        if (text.s[i] == '\t') {
            has = true;
            break;
        }
    }
    if (!has || stop <= 0.f) {
        return measure(user, text);
    }
    return TabWalk(
        text, stop, [&](Str slice) { return measure(user, slice); },
        [](const TabSegment&) { return true; });
}

bool TabExpandGlyphXs(Str text, float stop, float advance, float tabAdvance,
                      float* xs, int cap, int* nOut, float* width) {
    struct Adv {
        float advance;
        float tabAdvance;
    };
    Adv adv = {advance, tabAdvance};
    auto measure = [](void* user, Str slice) -> float {
        Adv* a = (Adv*)user;
        float w = 0;
        for (int i = 0; i < len(slice);) {
            uint32_t c = 0;
            int n = Utf8At(slice, i, &c);
            if (n <= 0) {
                break;
            }
            w += c == '\t' ? a->tabAdvance : a->advance;
            i += n;
        }
        return w;
    };
    float shapedW = measure(&adv, text);
    if (width) {
        *width = shapedW;
    }
    Vec<TabGlyph> glyphs;
    float x = 0;
    for (int i = 0; i < len(text);) {
        uint32_t c = 0;
        int n = Utf8At(text, i, &c);
        if (n <= 0) {
            break;
        }
        TabGlyph g;
        g.index = i;
        g.x = x;
        VecAppend(glyphs, g);
        x += c == '\t' ? tabAdvance : advance;
        i += n;
    }
    if (nOut) {
        *nOut = len(glyphs);
    }
    bool has = false;
    for (int i = 0; i < len(text); i++) {
        if (text.s[i] == '\t') {
            has = true;
            break;
        }
    }
    if (!has || stop <= 0.f) {
        if (xs) {
            for (int i = 0; i < len(glyphs) && i < cap; i++) {
                xs[i] = glyphs[i].x;
            }
        }
        return false;
    }
    // Tab indexes only increase, so the glyph cursor walks forward once.
    // Restarting the scan per tab is what makes a long line quadratic.
    Vec<int> tabAt;
    Vec<float> tabShift;
    double shift = 0;
    int gCursor = 0;
    for (int i = 0; i < len(text); i++) {
        if (text.s[i] != '\t') {
            continue;
        }
        while (gCursor < len(glyphs) && glyphs[gCursor].index < i) {
            gCursor++;
        }
        float startX = gCursor < len(glyphs) ? glyphs[gCursor].x : shapedW;
        int gEnd = gCursor;
        while (gEnd < len(glyphs) && glyphs[gEnd].index < i + 1) {
            gEnd++;
        }
        float endX = gEnd < len(glyphs) ? glyphs[gEnd].x : shapedW;
        double start = (double)startX + shift;
        double next = TabNextStop(start, stop);
        shift = next - (double)endX;
        VecAppend(tabAt, i);
        VecAppend(tabShift, (float)shift);
    }
    if (xs) {
        int t = 0;
        float s = 0;
        for (int i = 0; i < len(glyphs) && i < cap; i++) {
            while (t < len(tabAt) && tabAt[t] < glyphs[i].index) {
                s = tabShift[t];
                t++;
            }
            xs[i] = glyphs[i].x + s;
        }
    }
    if (width) {
        *width =
            shapedW + (len(tabShift) > 0 ? tabShift[len(tabShift) - 1] : 0.f);
    }
    return true;
}

TextDecoration TextDecoration::New(Selection range, const TextSpan& style) {
    TextDecoration result;
    result.range = range;
    result.style = style;
    result.style.lo = range.start;
    result.style.hi = range.end;
    return result;
}

struct DecorationCollectionEntry {
    uint64_t id = 0;
    Vec<TextDecoration> decorations;
};

struct DecorationCollectionsState {
    int refs = 1;
    bool ownerAlive = true;
    InputState* input = nullptr;
    uint64_t nextId = 1;
    uint64_t revision = 0;
    Vec<DecorationCollectionEntry*> entries;
};

static void DecorationsRetain(DecorationCollectionsState* state) {
    if (state) {
        state->refs++;
    }
}

static void DecorationsRelease(DecorationCollectionsState* state) {
    if (!state || --state->refs > 0) {
        return;
    }
    for (int i = 0; i < len(state->entries); i++) {
        delete state->entries[i];
    }
    delete state;
}

static DecorationCollectionEntry* DecorationEntry(
    DecorationCollectionsState* state, uint64_t id) {
    if (!state || !state->ownerAlive) {
        return nullptr;
    }
    for (int i = 0; i < len(state->entries); i++) {
        DecorationCollectionEntry* entry = state->entries[i];
        if (entry && entry->id == id) {
            return entry;
        }
    }
    return nullptr;
}

static bool NormalizeDecoration(Str text, const TextDecoration& in,
                                TextDecoration* out) {
    int start = RopeClipOffset(text, in.range.start, Bias::Left);
    int end = RopeClipOffset(text, in.range.end, Bias::Right);
    if (end <= start) {
        return false;
    }
    *out = in;
    out->range = {start, end};
    out->style.lo = start;
    out->style.hi = end;
    return true;
}

static Str DecorationsText(const DecorationCollectionsState* state) {
    return state && state->input ? InputValue(state->input) : Str{};
}

static void NotifyInputDecorations(const InputState* input);

TextDecorationCollection::TextDecorationCollection(
    const TextDecorationCollection& other)
    : state(other.state), id(other.id) {
    DecorationsRetain(state);
}

TextDecorationCollection& TextDecorationCollection::operator=(
    const TextDecorationCollection& other) {
    if (this == &other) {
        return *this;
    }
    DecorationsRetain(other.state);
    DecorationsRelease(state);
    state = other.state;
    id = other.id;
    return *this;
}

TextDecorationCollection::~TextDecorationCollection() {
    DecorationsRelease(state);
}

bool TextDecorationCollection::Set(const TextDecoration* decorations, int n) {
    DecorationCollectionEntry* entry = DecorationEntry(state, id);
    if (!entry) {
        return false;
    }
    VecClear(entry->decorations);
    return Append(decorations, n);
}

bool TextDecorationCollection::Append(const TextDecoration* decorations,
                                      int n) {
    DecorationCollectionEntry* entry = DecorationEntry(state, id);
    if (!entry) {
        return false;
    }
    Str text = DecorationsText(state);
    for (int i = 0; decorations && i < n; i++) {
        TextDecoration normalized;
        if (NormalizeDecoration(text, decorations[i], &normalized)) {
            VecAppend(entry->decorations, normalized);
        }
    }
    state->revision++;
    NotifyInputDecorations(state->input);
    return true;
}

void TextDecorationCollection::Clear() {
    Set(nullptr, 0);
}

int TextDecorationCollection::GetRanges(Selection* out, int cap) const {
    DecorationCollectionEntry* entry = DecorationEntry(state, id);
    if (!entry) {
        return 0;
    }
    for (int i = 0; out && i < len(entry->decorations) && i < cap; i++) {
        out[i] = entry->decorations[i].range;
    }
    return len(entry->decorations);
}

bool TextDecorationCollection::IsValid() const {
    return DecorationEntry(state, id) != nullptr;
}

DecorationCollections::DecorationCollections(InputState* input) {
    state = new DecorationCollectionsState();
    state->input = input;
}

DecorationCollections::~DecorationCollections() {
    if (state) {
        state->ownerAlive = false;
        state->input = nullptr;
    }
    DecorationsRelease(state);
}

static TextDecorationCollection DecorationsCreate(
    DecorationCollectionsState* state, const TextDecoration* decorations,
    int n) {
    TextDecorationCollection result;
    if (!state || !state->ownerAlive) {
        return result;
    }
    DecorationCollectionEntry* entry = new DecorationCollectionEntry();
    entry->id = state->nextId++;
    VecAppend(state->entries, entry);
    result.state = state;
    result.id = entry->id;
    DecorationsRetain(state);
    result.Append(decorations, n);
    return result;
}

static Selection AdjustDecorationRange(Selection range, Selection edit,
                                       int insertedLen) {
    int removedLen = std::max(0, edit.end - edit.start);
    int delta = insertedLen - removedLen;
    auto shift = [delta](int offset) { return std::max(0, offset + delta); };
    if (edit.start == edit.end) {
        int start = range.start < edit.start ? range.start : shift(range.start);
        int end = range.end <= edit.start ? range.end : shift(range.end);
        return {start, end};
    }
    int insertedEnd = edit.start + insertedLen;
    int start = range.start <= edit.start ? range.start
                : range.start >= edit.end ? shift(range.start)
                                          : edit.start;
    int end = range.end <= edit.start ? range.end
              : range.end >= edit.end ? shift(range.end)
                                      : insertedEnd;
    return {start, end};
}

void AdjustFontSpans(Vec<TextFontRange>* spans, Selection editedRange,
                     int insertedLen) {
    int write = 0;
    for (TextFontRange span : *spans) {
        Selection range =
            AdjustDecorationRange({span.lo, span.hi}, editedRange, insertedLen);
        if (!range.IsEmpty()) {
            span.lo = range.start;
            span.hi = range.end;
            (*spans)[write++] = span;
        }
    }
    spans->len = write;
}

static void DecorationsAdjust(DecorationCollectionsState* state,
                              Selection editedRange, int insertedLen) {
    if (!state || !state->ownerAlive) {
        return;
    }
    for (int i = 0; i < len(state->entries); i++) {
        Vec<TextDecoration>& ds = state->entries[i]->decorations;
        int write = 0;
        for (int j = 0; j < len(ds); j++) {
            TextDecoration d = ds[j];
            d.range = AdjustDecorationRange(d.range, editedRange, insertedLen);
            if (!d.range.IsEmpty()) {
                d.style.lo = d.range.start;
                d.style.hi = d.range.end;
                ds[write++] = d;
            }
        }
        ds.len = write;
    }
}

static void DecorationsClear(DecorationCollectionsState* state) {
    if (!state || !state->ownerAlive) {
        return;
    }
    for (int i = 0; i < len(state->entries); i++) {
        VecClear(state->entries[i]->decorations);
    }
}

static bool DecorationsBuildSpans(const DecorationCollectionsState* state,
                                  Vec<TextSpan>* out, bool fontOnly) {
    if (!state || !state->ownerAlive) return true;

    // The first collection has precedence. Within a collection, a later
    // decoration overrides only the properties it sets.
    Vec<TextSpan> layers;
    bool disjoint = true;
    for (int i = len(state->entries) - 1; i >= 0; i--) {
        for (const TextDecoration& item : state->entries[i]->decorations) {
            TextSpan run = item.style;
            if (fontOnly) {
                if (run.fontWeight == FontWeight{} &&
                    run.fontStyle == HighlightFontStyle::Inherit)
                    continue;
                run = TextSpan{};
                run.lo = item.style.lo;
                run.hi = item.style.hi;
                run.fontWeight = item.style.fontWeight;
                run.fontStyle = item.style.fontStyle;
            }
            if (len(layers) && layers[len(layers) - 1].hi > run.lo)
                disjoint = false;
            if (!VecAppend(layers, run)) return false;
        }
    }
    if (disjoint) {
        *out = std::move(layers);
        return true;
    }

    // At most two endpoints per decoration can create span boundaries.
    int count = len(layers);
    if (count > INT32_MAX / 2) return false;
    int capacity = count * 2;
    Vec<TextSpan> scratch;
    if (!VecResize(*out, capacity) || !VecResize(scratch, capacity))
        return false;
    int composed = InputComposeSpans(out->els, 0, layers.els, count, capacity,
                                     scratch.els);
    out->len = composed;
    return true;
}

TextDecorationCollection DecorationCollections::Create(
    const TextDecoration* decorations, int n) {
    return DecorationsCreate(state, decorations, n);
}

void DecorationCollections::AdjustForEdit(Selection editedRange,
                                          int insertedLen) {
    DecorationsAdjust(state, editedRange, insertedLen);
}

void DecorationCollections::Clear() {
    DecorationsClear(state);
}

static int DecorationsCopySpans(const DecorationCollectionsState* state,
                                TextSpan* out, int cap) {
    Vec<TextSpan> spans;
    if (!DecorationsBuildSpans(state, &spans, false)) return 0;
    for (int i = 0; out && i < len(spans) && i < cap; i++) out[i] = spans[i];
    return len(spans);
}

int DecorationCollections::BuildSpans(TextSpan* out, int cap) const {
    return DecorationsCopySpans(state, out, cap);
}

TextDecorationCollection InputCreateDecorationsCollection(
    InputState* s, const TextDecoration* decorations, int n) {
    if (!s || s->kind != InputKind::Editor) {
        return TextDecorationCollection{};
    }
    if (!s->textDecorations) {
        s->textDecorations = new DecorationCollectionsState();
        s->textDecorations->input = s;
    }
    return DecorationsCreate(s->textDecorations, decorations, n);
}

void InputSetDecorations(InputState* s, const TextDecoration* items, int n,
                         Ctx* cx) {
    if (!s || s->kind == InputKind::Editor) return;
    Vec<TextDecoration> next;
    Str text = InputValue(s);
    for (int i = 0; items && i < n; i++) {
        TextDecoration item;
        if (NormalizeDecoration(text, items[i], &item)) VecAppend(next, item);
    }
    if (!s->textDecorations) {
        if (len(next) == 0) return;
        s->textDecorations = new DecorationCollectionsState();
        s->textDecorations->input = s;
        DecorationsCreate(s->textDecorations, nullptr, 0);
    }
    Vec<TextDecoration>& old = s->textDecorations->entries[0]->decorations;
    bool same = len(old) == len(next);
    for (int i = 0; same && i < len(next); i++) {
        const TextSpan& a = old[i].style;
        const TextSpan& b = next[i].style;
        same = a.lo == b.lo && a.hi == b.hi && InputSpanStyleEqual(a, b);
    }
    if (!same) {
        old = std::move(next);
        s->textDecorations->revision++;
        if (cx) Notify(cx);
    }
}

const TextDecoration* InputDecorations(const InputState* s, int* count) {
    if (count) *count = 0;
    if (!s || s->kind == InputKind::Editor || !s->textDecorations)
        return nullptr;
    const auto& items = s->textDecorations->entries[0]->decorations;
    if (count) *count = len(items);
    return items.els;
}

void InputTextareaSetDecorations(InputState* s, const TextDecoration* items,
                                 int n, Ctx* cx) {
    if (s && s->kind == InputKind::Textarea)
        InputSetDecorations(s, items, n, cx);
}

const TextDecoration* InputTextareaDecorations(const InputState* s,
                                               int* count) {
    return InputDecorations(s && s->kind == InputKind::Textarea ? s : nullptr,
                            count);
}

int InputDecorationSpans(const InputState* s, TextSpan* out, int cap) {
    return s ? DecorationsCopySpans(s->textDecorations, out, cap) : 0;
}

uint64_t InputDecorationsRevision(const InputState* s) {
    return s->textDecorations ? s->textDecorations->revision : 0;
}

bool InputDecorationFontSpans(const InputState* s, Vec<TextFontRange>* out) {
    Vec<TextSpan> composed;
    if (!DecorationsBuildSpans(s->textDecorations, &composed, true))
        return false;
    int textLen = len(InputValue(s));
    for (const TextSpan& span : composed) {
        int end = std::min(span.hi, textLen);
        if (end <= span.lo) continue;
        uint16_t weight = FontWeightBits(span.fontWeight, 0);
        HighlightFontStyle style = span.fontStyle;
        if (!weight && style == HighlightFontStyle::Inherit) continue;
        if (len(*out) > 0) {
            TextFontRange& last = (*out)[len(*out) - 1];
            if (last.hi == span.lo && last.weight == weight &&
                last.style == style) {
                last.hi = end;
                continue;
            }
        }
        if (!VecAppend(*out, {span.lo, end, weight, style})) return false;
    }
    return true;
}

// ─── range decorations (decorations.rs) ────────────────────────────────────

// The interval index both decoration kinds keep: `indices` orders the entries
// by start (ties by insertion), and each midpoint of that order stores in
// `maxEnds` the maximum end of its subtree.
template <typename T>
static void IntervalSortByStart(int* indices, int n, const T* decorations) {
    std::sort(indices, indices + n, [decorations](int a, int b) {
        int sa = decorations[a].range.start;
        int sb = decorations[b].range.start;
        return sa < sb || (sa == sb && a < b);
    });
}

template <typename T>
static int IntervalBuild(const T* decorations, const int* indices, int* maxEnds,
                         int lo, int hi) {
    if (hi <= lo) {
        return 0;
    }
    int mid = lo + (hi - lo) / 2;
    int end = decorations[indices[mid]].range.end;
    end = std::max(end, IntervalBuild(decorations, indices, maxEnds, lo, mid));
    end = std::max(end,
                   IntervalBuild(decorations, indices, maxEnds, mid + 1, hi));
    maxEnds[mid] = end;
    return end;
}

template <typename T>
static void IntervalRebuild(const T* decorations, int n, Vec<int>& indices,
                            Vec<int>& maxEnds) {
    VecClear(indices);
    VecClear(maxEnds);
    if (n <= 0) {
        return;
    }
    VecResize(indices, n);
    VecResize(maxEnds, n);
    for (int i = 0; i < n; i++) {
        indices[i] = i;
        maxEnds[i] = 0;
    }
    IntervalSortByStart(indices.els, n, decorations);
    IntervalBuild(decorations, indices.els, maxEnds.els, 0, n);
}

// Appends the indices of entries in [lo, hi) of the index that intersect
// `range` and returns the number of visited nodes. With `emptyTouches`, an
// empty entry touches the span when it lies inside it, including at its
// start; the subtree max is then tested as if it could be empty, so a
// boundary at the span's start is not pruned.
template <typename T>
static int IntervalQuery(const T* decorations, const int* indices,
                         const int* maxEnds, int lo, int hi, Selection range,
                         bool emptyTouches, Vec<int>* matches) {
    if (hi <= lo || range.start >= range.end) {
        return 0;
    }
    auto touches = [&](int end, bool empty) {
        return end > range.start ||
               (emptyTouches && empty && end == range.start);
    };
    int mid = lo + (hi - lo) / 2;
    if (!touches(maxEnds[mid], true)) {
        return 1;
    }
    int visited = 1 + IntervalQuery(decorations, indices, maxEnds, lo, mid,
                                    range, emptyTouches, matches);
    int ix = indices[mid];
    Selection candidate = decorations[ix].range;
    if (candidate.start < range.end) {
        if (touches(candidate.end, candidate.IsEmpty())) {
            VecAppend(*matches, ix);
        }
        visited += IntervalQuery(decorations, indices, maxEnds, mid + 1, hi,
                                 range, emptyTouches, matches);
    }
    return visited;
}

// Sorts one collection's query matches and hands each distinct entry out once
// (several ranges can match the same entry). Returns the running count.
template <typename T>
static int IntervalEmitMatches(Vec<int>& matches, const T* decorations,
                               const T** out, int cap, int count) {
    std::sort(matches.els, matches.els + len(matches));
    int prev = -1;
    for (int i = 0; i < len(matches); i++) {
        if (matches[i] == prev) {
            continue;
        }
        prev = matches[i];
        if (out && count < cap) {
            out[count] = &decorations[matches[i]];
        }
        count++;
    }
    return count;
}

RangeDecoration RangeDecoration::New(Selection range) {
    RangeDecoration out;
    out.range = range;
    return out;
}

bool RangeDecoration::Color(Rgba* out) const {
    if (hasColor && out) {
        *out = color;
    }
    return hasColor;
}

RangeDecoration RangeDecoration::WithStyle(RangeDecorationStyle value) const {
    RangeDecoration out = *this;
    out.style = value;
    return out;
}

RangeDecoration RangeDecoration::WithColor(Rgba value) const {
    RangeDecoration out = *this;
    out.color = value;
    out.hasColor = true;
    return out;
}

int DecorationIndex::Build(const RangeDecoration* decorations, int lo, int hi) {
    return IntervalBuild(decorations, indices.els, maxEnds.els, lo, hi);
}

void DecorationIndex::Rebuild(const RangeDecoration* decorations, int n) {
    IntervalRebuild(decorations, n, indices, maxEnds);
}

int DecorationIndex::Query(const RangeDecoration* decorations, int lo, int hi,
                           Selection range, Vec<int>* matches) const {
    return IntervalQuery(decorations, indices.els, maxEnds.els, lo, hi, range,
                         false, matches);
}

void RangeDecorationEntries::Reindex() {
    index.Rebuild(decorations.els, len(decorations));
}

RangeDecorationCollections::~RangeDecorationCollections() {
    for (int i = 0; i < len(entries); i++) {
        delete entries[i];
    }
}

uint64_t RangeDecorationCollections::Create(const RangeDecoration* decorations,
                                            int n) {
    RangeDecorationEntries* entry = new RangeDecorationEntries();
    entry->id = nextId++;
    for (int i = 0; decorations && i < n; i++) {
        VecAppend(entry->decorations, decorations[i]);
    }
    entry->Reindex();
    VecAppend(entries, entry);
    return entry->id;
}

RangeDecorationEntries* RangeDecorationCollections::Get(uint64_t id) const {
    for (int i = 0; i < len(entries); i++) {
        if (entries[i]->id == id) {
            return entries[i];
        }
    }
    return nullptr;
}

bool RangeDecorationCollections::Set(uint64_t id,
                                     const RangeDecoration* decorations,
                                     int n) {
    RangeDecorationEntries* entry = Get(id);
    if (!entry) {
        return false;
    }
    VecClear(entry->decorations);
    for (int i = 0; decorations && i < n; i++) {
        VecAppend(entry->decorations, decorations[i]);
    }
    entry->Reindex();
    return true;
}

bool RangeDecorationCollections::Append(uint64_t id,
                                        const RangeDecoration* decorations,
                                        int n) {
    RangeDecorationEntries* entry = Get(id);
    if (!entry) {
        return false;
    }
    for (int i = 0; decorations && i < n; i++) {
        VecAppend(entry->decorations, decorations[i]);
    }
    entry->Reindex();
    return true;
}

bool RangeDecorationCollections::Remove(uint64_t id) {
    return RemoveOwnedById(&entries, id);
}

void RangeDecorationCollections::AdjustForEdit(Selection editedRange,
                                               int insertedLen) {
    for (int e = 0; e < len(entries); e++) {
        RangeDecorationEntries* entry = entries[e];
        int n = len(entry->decorations);
        // The root's max end: nothing ends after the edit starts, so nothing
        // can move.
        if (n == 0 || entry->index.maxEnds[n / 2] <= editedRange.start) {
            continue;
        }
        Vec<int> remap;
        VecResize(remap, n);
        int retained = 0;
        for (int i = 0; i < n; i++) {
            RangeDecoration d = entry->decorations[i];
            d.range = AdjustDecorationRange(d.range, editedRange, insertedLen);
            bool keep = !d.range.IsEmpty();
            remap[i] = keep ? retained : -1;
            if (keep) {
                entry->decorations[retained++] = d;
            }
        }
        VecResize(entry->decorations, retained);
        // Anchor transforms are monotone. Preserve start ordering and remap
        // removed entries rather than sorting on every keystroke: O(n).
        Vec<int>& indices = entry->index.indices;
        int write = 0;
        for (int i = 0; i < len(indices); i++) {
            int ix = remap[indices[i]];
            if (ix >= 0) {
                indices[write++] = ix;
            }
        }
        VecResize(indices, write);
        VecResize(entry->index.maxEnds, retained);
        entry->index.Build(entry->decorations.els, 0, retained);
    }
}

void RangeDecorationCollections::Clear() {
    for (int i = 0; i < len(entries); i++) {
        VecClear(entries[i]->decorations);
        entries[i]->Reindex();
    }
}

int RangeDecorationCollections::Intersecting(const Selection* ranges,
                                             int nRanges,
                                             const RangeDecoration** out,
                                             int cap) const {
    int count = 0;
    Vec<int> matches;
    for (int e = 0; e < len(entries); e++) {
        const RangeDecorationEntries* entry = entries[e];
        VecClear(matches);
        for (int r = 0; ranges && r < nRanges; r++) {
            entry->index.Query(entry->decorations.els, 0,
                               len(entry->decorations), ranges[r], &matches);
        }
        count = IntervalEmitMatches(matches, entry->decorations.els, out, cap,
                                    count);
    }
    return count;
}

int RangeDecorationsNormalize(Str text, const RangeDecoration* in, int n,
                              Vec<RangeDecoration>* out) {
    int added = 0;
    for (int i = 0; in && i < n; i++) {
        // Reject reversed ranges before clipping, which could otherwise turn
        // a reversed pair within a multibyte character into a nonempty range.
        if (in[i].range.start >= in[i].range.end) {
            continue;
        }
        int start = RopeClipOffset(text, in[i].range.start, Bias::Left);
        int end = RopeClipOffset(text, in[i].range.end, Bias::Right);
        if (end <= start) {
            continue;
        }
        RangeDecoration d = in[i];
        d.range = {start, end};
        VecAppend(*out, d);
        added++;
    }
    return added;
}

// The editor end of the collection handles: reference-counted so a handle
// outliving its editor is a harmless no-op, as Rust's weak entity makes it.
struct LineDecorationEntry {
    uint64_t id = 0;
    LineDecorationProvider provider;
};

struct InputDecorationApp {
    App* app = nullptr;
    int refs = 1;

    void Release() {
        if (--refs == 0) delete this;
    }
};

// AppGlobalClear can precede a standalone editor's destruction.
static void DetachInputDecorationApp(void* data) {
    auto* binding = static_cast<InputDecorationApp*>(data);
    binding->app = nullptr;
    binding->Release();
}

struct RangeDecorationsState {
    int refs = 1;
    bool ownerAlive = true;
    InputState* input = nullptr;
    RangeDecorationCollections collections;
    Vec<LineDecorationEntry> lineProviders;
    uint64_t nextLineId = 0;
    InputDecorationApp* renderApp = nullptr;
    EntityId renderOwner = {};

    ~RangeDecorationsState() {
        if (renderApp) renderApp->Release();
    }
};

static void NotifyInputDecorations(const InputState* input) {
    const RangeDecorationsState* state =
        input ? input->rangeDecorations : nullptr;
    if (!state || !state->renderApp) return;
    App* app = state->renderApp->app;
    if (app && EntityGet(app, state->renderOwner)) {
        NotifyEntity(app, state->renderOwner, nullptr);
    }
}

static void RangeDecorationsRetain(RangeDecorationsState* state) {
    if (state) {
        state->refs++;
    }
}

static void RangeDecorationsRelease(RangeDecorationsState* state) {
    if (state && --state->refs <= 0) {
        delete state;
    }
}

static RangeDecorationCollections* RangeDecorationsLive(
    RangeDecorationsState* state) {
    return state && state->ownerAlive && state->input ? &state->collections
                                                      : nullptr;
}

RangeDecorationCollection::RangeDecorationCollection(
    const RangeDecorationCollection& other)
    : state(other.state), id(other.id) {
    RangeDecorationsRetain(state);
}

RangeDecorationCollection& RangeDecorationCollection::operator=(
    const RangeDecorationCollection& other) {
    if (this == &other) {
        return *this;
    }
    RangeDecorationsRetain(other.state);
    RangeDecorationsRelease(state);
    state = other.state;
    id = other.id;
    return *this;
}

RangeDecorationCollection::~RangeDecorationCollection() {
    RangeDecorationsRelease(state);
}

void RangeDecorationCollection::Set(const RangeDecoration* decorations, int n) {
    RangeDecorationCollections* live = RangeDecorationsLive(state);
    if (!live) {
        return;
    }
    Vec<RangeDecoration> normalized;
    RangeDecorationsNormalize(InputValue(state->input), decorations, n,
                              &normalized);
    if (live->Set(id, normalized.els, len(normalized))) {
        NotifyInputDecorations(state->input);
    }
}

void RangeDecorationCollection::Append(const RangeDecoration* decorations,
                                       int n) {
    RangeDecorationCollections* live = RangeDecorationsLive(state);
    if (!live) {
        return;
    }
    Vec<RangeDecoration> normalized;
    RangeDecorationsNormalize(InputValue(state->input), decorations, n,
                              &normalized);
    if (live->Append(id, normalized.els, len(normalized))) {
        NotifyInputDecorations(state->input);
    }
}

void RangeDecorationCollection::Clear() {
    Set(nullptr, 0);
}

void RangeDecorationCollection::Dispose() {
    if (RangeDecorationCollections* live = RangeDecorationsLive(state)) {
        if (live->Remove(id)) NotifyInputDecorations(state->input);
    }
}

int RangeDecorationCollection::GetRanges(Selection* out, int cap) const {
    RangeDecorationCollections* live = RangeDecorationsLive(state);
    RangeDecorationEntries* entry = live ? live->Get(id) : nullptr;
    if (!entry) {
        return 0;
    }
    for (int i = 0; out && i < len(entry->decorations) && i < cap; i++) {
        out[i] = entry->decorations[i].range;
    }
    return len(entry->decorations);
}

bool RangeDecorationCollection::IsValid() const {
    RangeDecorationCollections* live = RangeDecorationsLive(state);
    return live && live->Get(id);
}

static RangeDecorationsState* EnsureEditorDecorations(InputState* s) {
    if (!s->rangeDecorations) {
        s->rangeDecorations = new RangeDecorationsState();
        s->rangeDecorations->input = s;
    }
    return s->rangeDecorations;
}

void InputBindDecorationOwner(InputState* input, Ctx* cx) {
    if (!cx->app || !cx->self.IsValid()) return;
    RangeDecorationsState* state = EnsureEditorDecorations(input);
    InputDecorationApp* binding = AppGlobalGet<InputDecorationApp>(cx->app);
    if (!binding) {
        binding = new InputDecorationApp();
        binding->app = cx->app;
        AppGlobalSetRaw(cx->app, AppGlobalKey<InputDecorationApp>(), binding,
                        &DetachInputDecorationApp);
    }
    if (state->renderApp != binding) {
        if (state->renderApp) state->renderApp->Release();
        state->renderApp = binding;
        binding->refs++;
    }
    state->renderOwner = cx->self;
}

RangeDecorationCollection InputCreateRangeDecorationsCollection(
    InputState* s, const RangeDecoration* decorations, int n) {
    RangeDecorationCollection result;
    if (!s) {
        return result;
    }
    Vec<RangeDecoration> normalized;
    RangeDecorationsNormalize(InputValue(s), decorations, n, &normalized);
    result.state = EnsureEditorDecorations(s);
    result.id = result.state->collections
                    .Create(normalized.els, len(normalized));
    RangeDecorationsRetain(result.state);
    NotifyInputDecorations(s);
    return result;
}

LineDecorationCollection::LineDecorationCollection(
    const LineDecorationCollection& other)
    : state(other.state), id(other.id) {
    RangeDecorationsRetain(state);
}

LineDecorationCollection& LineDecorationCollection::operator=(
    const LineDecorationCollection& other) {
    RangeDecorationsRetain(other.state);
    RangeDecorationsRelease(state);
    state = other.state;
    id = other.id;
    return *this;
}

LineDecorationCollection::~LineDecorationCollection() {
    RangeDecorationsRelease(state);
}

static int LineProviderIndex(const RangeDecorationsState* state, uint64_t id) {
    if (state && state->ownerAlive) {
        for (int i = 0; i < len(state->lineProviders); i++) {
            if (state->lineProviders[i].id == id) {
                return i;
            }
        }
    }
    return -1;
}

void LineDecorationCollection::SetProvider(LineDecorationProvider provider,
                                           Ctx* cx) {
    int index = LineProviderIndex(state, id);
    if (index >= 0) {
        state->lineProviders[index].provider = provider;
        if (cx)
            Notify(cx);
        else
            NotifyInputDecorations(state->input);
    }
}

void LineDecorationCollection::Clear(Ctx* cx) {
    SetProvider({}, cx);
}

void LineDecorationCollection::Dispose(Ctx* cx) {
    int index = LineProviderIndex(state, id);
    if (index >= 0) {
        VecRemoveAt(state->lineProviders, index);
        if (cx)
            Notify(cx);
        else
            NotifyInputDecorations(state->input);
    }
}

bool LineDecorationCollection::HasProvider() const {
    int index = LineProviderIndex(state, id);
    return index >= 0 && state->lineProviders[index].provider.query;
}

LineDecorationCollection InputCreateLineDecorationsCollection(
    InputState* s, LineDecorationProvider provider, Ctx* cx) {
    LineDecorationCollection result;
    if (!s || s->kind != InputKind::Editor) {
        return result;
    }
    RangeDecorationsState* state = EnsureEditorDecorations(s);
    LineDecorationEntry entry = {++state->nextLineId, provider};
    if (VecAppend(state->lineProviders, entry)) {
        result.state = state;
        result.id = entry.id;
        RangeDecorationsRetain(state);
        if (cx)
            Notify(cx);
        else
            NotifyInputDecorations(s);
    }
    return result;
}

bool InputHasLineDecorationProviders(const InputState* s) {
    if (s && s->rangeDecorations) {
        for (const auto& entry : s->rangeDecorations->lineProviders) {
            if (entry.provider.query) {
                return true;
            }
        }
    }
    return false;
}

bool InputHasLineDecorationIcons(const InputState* s) {
    if (s && s->rangeDecorations) {
        for (const auto& entry : s->rangeDecorations->lineProviders) {
            if (entry.provider.query && entry.provider.hasGutterIcons) {
                return true;
            }
        }
    }
    return false;
}

void InputLineDecorationsForRows(const InputState* s, Selection rows, Ctx* cx,
                                 ArenaVec<LineDecoration>* out) {
    if (!s || !s->rangeDecorations || rows.start >= rows.end) {
        return;
    }
    for (const auto& entry : s->rangeDecorations->lineProviders) {
        const auto& provider = entry.provider;
        if (!provider.query) {
            continue;
        }
        int first = len(*out);
        provider.query(s, rows, cx->app, cx->a, out, provider.data);
        int write = first;
        for (int i = first; i < len(*out); i++) {
            auto decoration = (*out)[i];
            if (decoration.row >= rows.start && decoration.row < rows.end) {
                if (!provider.hasGutterIcons) decoration.gutterIcon = {};
                (*out)[write++] = decoration;
            }
        }
        out->Truncate(write);
    }
}

int InputRangeDecorations(const InputState* s, const Selection* ranges,
                          int nRanges, const RangeDecoration** out, int cap) {
    if (!s || !s->rangeDecorations) {
        return 0;
    }
    return s->rangeDecorations->collections
        .Intersecting(ranges, nRanges, out, cap);
}

static void GutterDecorationsReleaseOwner(InputState* s);
static void OverviewDecorationsReleaseOwner(InputState* s);
static void GutterDecorationsAdjust(GutterDecorationsState* state,
                                    Selection editedRange, int insertedLen);
static void OverviewDecorationsAdjust(OverviewRulerDecorationsState* state,
                                      Selection editedRange, int insertedLen);
static void GutterDecorationsClear(GutterDecorationsState* state);
static void OverviewDecorationsClear(OverviewRulerDecorationsState* state);

void InputDecorationsFree(InputState* s) {
    if (!s) {
        return;
    }
    if (DecorationCollectionsState* text = s->textDecorations) {
        // As DecorationCollections' destructor: a surviving handle finds no
        // owner and does nothing.
        text->ownerAlive = false;
        text->input = nullptr;
        DecorationsRelease(text);
        s->textDecorations = nullptr;
    }
    if (s->rangeDecorations) {
        RangeDecorationsState* state = s->rangeDecorations;
        state->ownerAlive = false;
        state->input = nullptr;
        // The collections go with the editor; a surviving handle keeps only the
        // shell it checks.
        while (len(state->collections.entries) > 0) {
            state->collections.Remove(state->collections.entries[0]->id);
        }
        VecReset(state->lineProviders);
        RangeDecorationsRelease(state);
        s->rangeDecorations = nullptr;
    }
    GutterDecorationsReleaseOwner(s);
    OverviewDecorationsReleaseOwner(s);
}

void InputDecorationsAdjustForEdit(InputState* s, Selection editedRange,
                                   int insertedLen) {
    if (s) {
        DecorationsAdjust(s->textDecorations, editedRange, insertedLen);
        AdjustFontSpans(&s->wrap.fontSpans, editedRange, insertedLen);
    }
    if (s && s->rangeDecorations) {
        s->rangeDecorations->collections
            .AdjustForEdit(editedRange, insertedLen);
    }
    if (s && s->gutterDecorations) {
        GutterDecorationsAdjust(s->gutterDecorations, editedRange, insertedLen);
    }
    if (s && s->overviewDecorations) {
        OverviewDecorationsAdjust(s->overviewDecorations, editedRange,
                                  insertedLen);
    }
}

void InputDecorationsReset(InputState* s) {
    if (s && s->textDecorations) {
        DecorationsClear(s->textDecorations);
        s->textDecorations->revision++;
    }
    if (s && s->rangeDecorations) {
        s->rangeDecorations->collections.Clear();
    }
    if (s && s->gutterDecorations) {
        GutterDecorationsClear(s->gutterDecorations);
    }
    if (s && s->overviewDecorations) {
        OverviewDecorationsClear(s->overviewDecorations);
    }
}

// ─── gutter and overview ruler (decorations.rs, element.rs) ───────────────

static const float kGutterDecorationGap = 4.f;
static const float kGutterBoundaryMarkHeight = 8.f;
static const float kMinOverviewRulerMarkHeight = 6.f;

static int AdjustPointForEdit(int offset, Selection edit, int insertedLen) {
    if (offset <= edit.start) {
        return offset;
    }
    if (offset >= edit.end) {
        int64_t removed = (int64_t)edit.end - (int64_t)edit.start;
        if (removed < 0) {
            removed = 0;
        }
        int64_t shifted = (int64_t)offset + insertedLen - removed;
        if (shifted < 0) {
            shifted = 0;
        }
        if (shifted > 0x7fffffff) {
            shifted = 0x7fffffff;
        }
        return (int)shifted;
    }
    return edit.start;
}

template <typename T>
struct MarkEntries {
    uint64_t id = 0;
    Vec<T> decorations;
    Vec<int> indices;
    Vec<int> maxEnds;
};

template <typename T>
static int MarkBuild(MarkEntries<T>* entry, int lo, int hi) {
    return IntervalBuild(entry->decorations.els, entry->indices.els,
                         entry->maxEnds.els, lo, hi);
}

template <typename T>
static void MarkReindex(MarkEntries<T>* entry) {
    IntervalRebuild(entry->decorations.els, len(entry->decorations),
                    entry->indices, entry->maxEnds);
}

template <typename T>
static int MarkQuery(const MarkEntries<T>* entry, int lo, int hi,
                     Selection range, Vec<int>* matches) {
    return IntervalQuery(entry->decorations.els, entry->indices.els,
                         entry->maxEnds.els, lo, hi, range, true, matches);
}

template <typename T>
struct MarkCollections {
    uint64_t nextId = 0;
    uint64_t revision = 0;
    Vec<MarkEntries<T>*> entries;

    MarkCollections() = default;
    MarkCollections(const MarkCollections&) = delete;
    MarkCollections& operator=(const MarkCollections&) = delete;
    ~MarkCollections() {
        for (int i = 0; i < len(entries); i++) {
            delete entries[i];
        }
    }

    bool HasAny() const { return len(entries) > 0; }

    MarkEntries<T>* Find(uint64_t id) const {
        for (int i = 0; i < len(entries); i++) {
            if (entries[i]->id == id) {
                return entries[i];
            }
        }
        return nullptr;
    }

    uint64_t Create(const T* decorations, int n) {
        MarkEntries<T>* entry = new MarkEntries<T>();
        entry->id = nextId++;
        for (int i = 0; decorations && i < n; i++) {
            VecAppend(entry->decorations, decorations[i]);
        }
        MarkReindex(entry);
        VecAppend(entries, entry);
        revision++;
        return entry->id;
    }

    bool Set(uint64_t id, const T* decorations, int n) {
        MarkEntries<T>* entry = Find(id);
        if (!entry) {
            return false;
        }
        VecClear(entry->decorations);
        for (int i = 0; decorations && i < n; i++) {
            VecAppend(entry->decorations, decorations[i]);
        }
        MarkReindex(entry);
        revision++;
        return true;
    }

    bool Append(uint64_t id, const T* decorations, int n) {
        MarkEntries<T>* entry = Find(id);
        if (!entry) {
            return false;
        }
        for (int i = 0; decorations && i < n; i++) {
            VecAppend(entry->decorations, decorations[i]);
        }
        MarkReindex(entry);
        revision++;
        return true;
    }

    bool Remove(uint64_t id) {
        if (!RemoveOwnedById(&entries, id)) {
            return false;
        }
        revision++;
        return true;
    }

    void Clear() {
        for (int i = 0; i < len(entries); i++) {
            VecClear(entries[i]->decorations);
            MarkReindex(entries[i]);
        }
        revision++;
    }

    void Adjust(Selection editedRange, int insertedLen) {
        for (int e = 0; e < len(entries); e++) {
            MarkEntries<T>* entry = entries[e];
            int n = len(entry->decorations);
            if (n == 0 || entry->maxEnds[n / 2] <= editedRange.start) {
                continue;
            }
            Vec<int> remap;
            VecResize(remap, n);
            int retained = 0;
            for (int i = 0; i < n; i++) {
                T d = entry->decorations[i];
                if (d.range.IsEmpty()) {
                    int at = AdjustPointForEdit(d.range.start, editedRange,
                                                insertedLen);
                    d.range = {at, at};
                } else {
                    d.range = AdjustDecorationRange(d.range, editedRange,
                                                    insertedLen);
                }
                remap[i] = retained;
                entry->decorations[retained++] = d;
            }
            VecResize(entry->decorations, retained);
            Vec<int>& indices = entry->indices;
            int write = 0;
            for (int i = 0; i < len(indices); i++) {
                int ix = indices[i];
                if (ix >= 0 && ix < n) {
                    indices[write++] = remap[ix];
                }
            }
            VecResize(indices, write);
            bool sorted = true;
            for (int i = 1; i < len(indices); i++) {
                int a = indices[i - 1];
                int b = indices[i];
                int sa = entry->decorations[a].range.start;
                int sb = entry->decorations[b].range.start;
                if (sa > sb || (sa == sb && a > b)) {
                    sorted = false;
                    break;
                }
            }
            if (!sorted) {
                IntervalSortByStart(indices.els, len(indices),
                                    entry->decorations.els);
            }
            VecResize(entry->maxEnds, retained);
            for (int i = 0; i < retained; i++) {
                entry->maxEnds[i] = 0;
            }
            MarkBuild(entry, 0, retained);
        }
    }

    int Intersecting(Selection range, const T** out, int cap) const {
        int count = 0;
        Vec<int> matches;
        for (int e = 0; e < len(entries); e++) {
            const MarkEntries<T>* entry = entries[e];
            VecClear(matches);
            MarkQuery(entry, 0, len(entry->decorations), range, &matches);
            count = IntervalEmitMatches(matches, entry->decorations.els, out,
                                        cap, count);
        }
        return count;
    }
};

template <typename T>
static int MarkNormalize(Str text, const T* in, int n, Vec<T>* out) {
    int added = 0;
    int textLen = len(text);
    for (int i = 0; in && i < n; i++) {
        Selection range = in[i].range;
        // Reversed ranges, and ranges past the end, are dropped. Clipping a
        // past-the-end range would otherwise invent a boundary at the end.
        if (range.start > range.end || range.start > textLen) {
            continue;
        }
        int start = RopeClipOffset(text, range.start, Bias::Left);
        if (range.IsEmpty()) {
            range = {start, start};
        } else {
            int end = RopeClipOffset(text, range.end, Bias::Right);
            range = {start, end};
            if (range.IsEmpty()) {
                continue;
            }
        }
        T d = in[i];
        d.range = range;
        VecAppend(*out, d);
        added++;
    }
    return added;
}

struct GutterDecorationsState {
    int refs = 1;
    bool ownerAlive = true;
    InputState* input = nullptr;
    MarkCollections<GutterDecoration> collections;
};

struct OverviewCachedRow {
    OverviewRulerLane lane = OverviewRulerLane::Center;
    Rgba color = {};
    bool hasColor = false;
    int start = 0;
    int end = 0;
};

struct OverviewRulerDecorationsState {
    int refs = 1;
    bool ownerAlive = true;
    InputState* input = nullptr;
    MarkCollections<OverviewRulerDecoration> collections;
    bool cacheValid = false;
    uint64_t cacheDecorations = 0;
    uint64_t cacheDocument = 0;
    int cacheWrapRows = 0;
    int cacheDisplayRows = 0;
    float cacheWrapWidth = -1.f;
    uint64_t cacheFolds = 0;
    Vec<OverviewCachedRow> cacheRows;
};

static void GutterDecorationsRetain(GutterDecorationsState* state) {
    if (state) {
        state->refs++;
    }
}

static void GutterDecorationsRelease(GutterDecorationsState* state) {
    if (state && --state->refs <= 0) {
        delete state;
    }
}

static void OverviewDecorationsRetain(OverviewRulerDecorationsState* state) {
    if (state) {
        state->refs++;
    }
}

static void OverviewDecorationsRelease(OverviewRulerDecorationsState* state) {
    if (state && --state->refs <= 0) {
        delete state;
    }
}

static MarkCollections<GutterDecoration>* GutterLive(
    GutterDecorationsState* state) {
    return state && state->ownerAlive && state->input ? &state->collections
                                                      : nullptr;
}

static MarkCollections<OverviewRulerDecoration>* OverviewLive(
    OverviewRulerDecorationsState* state) {
    return state && state->ownerAlive && state->input ? &state->collections
                                                      : nullptr;
}

static void GutterDecorationsReleaseOwner(InputState* s) {
    if (!s || !s->gutterDecorations) {
        return;
    }
    GutterDecorationsState* state = s->gutterDecorations;
    state->ownerAlive = false;
    state->input = nullptr;
    while (len(state->collections.entries) > 0) {
        state->collections.Remove(state->collections.entries[0]->id);
    }
    GutterDecorationsRelease(state);
    s->gutterDecorations = nullptr;
}

static void OverviewDecorationsReleaseOwner(InputState* s) {
    if (!s || !s->overviewDecorations) {
        return;
    }
    OverviewRulerDecorationsState* state = s->overviewDecorations;
    state->ownerAlive = false;
    state->input = nullptr;
    while (len(state->collections.entries) > 0) {
        state->collections.Remove(state->collections.entries[0]->id);
    }
    OverviewDecorationsRelease(state);
    s->overviewDecorations = nullptr;
}

static void GutterDecorationsAdjust(GutterDecorationsState* state,
                                    Selection editedRange, int insertedLen) {
    if (MarkCollections<GutterDecoration>* live = GutterLive(state)) {
        live->Adjust(editedRange, insertedLen);
    }
}

static void OverviewDecorationsAdjust(OverviewRulerDecorationsState* state,
                                      Selection editedRange, int insertedLen) {
    if (MarkCollections<OverviewRulerDecoration>* live = OverviewLive(state)) {
        live->Adjust(editedRange, insertedLen);
    }
}

static void GutterDecorationsClear(GutterDecorationsState* state) {
    if (MarkCollections<GutterDecoration>* live = GutterLive(state)) {
        live->Clear();
    }
}

static void OverviewDecorationsClear(OverviewRulerDecorationsState* state) {
    if (MarkCollections<OverviewRulerDecoration>* live = OverviewLive(state)) {
        live->Clear();
    }
}

GutterDecoration GutterDecoration::New(Selection range) {
    GutterDecoration d;
    d.range = range;
    return d;
}

bool GutterDecoration::Color(Rgba* out) const {
    if (!hasColor || !out) {
        return false;
    }
    *out = color;
    return true;
}

bool GutterDecoration::FoldedColor(Rgba* out) const {
    if (!hasFoldedColor || !out) {
        return false;
    }
    *out = foldedColor;
    return true;
}

GutterDecoration GutterDecoration::WithColor(Rgba value) const {
    GutterDecoration out = *this;
    out.color = value;
    out.hasColor = true;
    return out;
}

GutterDecoration GutterDecoration::WithFoldedColor(Rgba value) const {
    GutterDecoration out = *this;
    out.foldedColor = value;
    out.hasFoldedColor = true;
    return out;
}

OverviewRulerDecoration OverviewRulerDecoration::New(Selection range) {
    OverviewRulerDecoration d;
    d.range = range;
    return d;
}

bool OverviewRulerDecoration::Color(Rgba* out) const {
    if (!hasColor || !out) {
        return false;
    }
    *out = color;
    return true;
}

OverviewRulerDecoration OverviewRulerDecoration::WithLane(
    OverviewRulerLane value) const {
    OverviewRulerDecoration out = *this;
    out.lane = value;
    return out;
}

OverviewRulerDecoration OverviewRulerDecoration::WithColor(Rgba value) const {
    OverviewRulerDecoration out = *this;
    out.color = value;
    out.hasColor = true;
    return out;
}

GutterDecorationCollection::GutterDecorationCollection(
    const GutterDecorationCollection& other)
    : state(other.state), id(other.id) {
    GutterDecorationsRetain(state);
}

GutterDecorationCollection& GutterDecorationCollection::operator=(
    const GutterDecorationCollection& other) {
    if (this == &other) {
        return *this;
    }
    GutterDecorationsRetain(other.state);
    GutterDecorationsRelease(state);
    state = other.state;
    id = other.id;
    return *this;
}

GutterDecorationCollection::~GutterDecorationCollection() {
    GutterDecorationsRelease(state);
}

void GutterDecorationCollection::Set(const GutterDecoration* decorations,
                                     int n) {
    MarkCollections<GutterDecoration>* live = GutterLive(state);
    if (!live) {
        return;
    }
    Vec<GutterDecoration> normalized;
    MarkNormalize(InputValue(state->input), decorations, n, &normalized);
    if (live->Set(id, normalized.els, len(normalized))) {
        NotifyInputDecorations(state->input);
    }
}

void GutterDecorationCollection::Append(const GutterDecoration* decorations,
                                        int n) {
    MarkCollections<GutterDecoration>* live = GutterLive(state);
    if (!live) {
        return;
    }
    Vec<GutterDecoration> normalized;
    MarkNormalize(InputValue(state->input), decorations, n, &normalized);
    if (live->Append(id, normalized.els, len(normalized))) {
        NotifyInputDecorations(state->input);
    }
}

void GutterDecorationCollection::Clear() {
    Set(nullptr, 0);
}

void GutterDecorationCollection::Dispose() {
    if (MarkCollections<GutterDecoration>* live = GutterLive(state)) {
        if (live->Remove(id)) NotifyInputDecorations(state->input);
    }
}

int GutterDecorationCollection::GetRanges(Selection* out, int cap) const {
    MarkCollections<GutterDecoration>* live = GutterLive(state);
    MarkEntries<GutterDecoration>* entry = live ? live->Find(id) : nullptr;
    if (!entry) {
        return 0;
    }
    for (int i = 0; out && i < len(entry->decorations) && i < cap; i++) {
        out[i] = entry->decorations[i].range;
    }
    return len(entry->decorations);
}

OverviewRulerDecorationCollection::OverviewRulerDecorationCollection(
    const OverviewRulerDecorationCollection& other)
    : state(other.state), id(other.id) {
    OverviewDecorationsRetain(state);
}

OverviewRulerDecorationCollection& OverviewRulerDecorationCollection::operator=(
    const OverviewRulerDecorationCollection& other) {
    if (this == &other) {
        return *this;
    }
    OverviewDecorationsRetain(other.state);
    OverviewDecorationsRelease(state);
    state = other.state;
    id = other.id;
    return *this;
}

OverviewRulerDecorationCollection::~OverviewRulerDecorationCollection() {
    OverviewDecorationsRelease(state);
}

void OverviewRulerDecorationCollection::Set(
    const OverviewRulerDecoration* decorations, int n) {
    MarkCollections<OverviewRulerDecoration>* live = OverviewLive(state);
    if (!live) {
        return;
    }
    Vec<OverviewRulerDecoration> normalized;
    MarkNormalize(InputValue(state->input), decorations, n, &normalized);
    if (live->Set(id, normalized.els, len(normalized))) {
        state->cacheValid = false;
        NotifyInputDecorations(state->input);
    }
}

void OverviewRulerDecorationCollection::Append(
    const OverviewRulerDecoration* decorations, int n) {
    MarkCollections<OverviewRulerDecoration>* live = OverviewLive(state);
    if (!live) {
        return;
    }
    Vec<OverviewRulerDecoration> normalized;
    MarkNormalize(InputValue(state->input), decorations, n, &normalized);
    if (live->Append(id, normalized.els, len(normalized))) {
        state->cacheValid = false;
        NotifyInputDecorations(state->input);
    }
}

void OverviewRulerDecorationCollection::Clear() {
    Set(nullptr, 0);
}

void OverviewRulerDecorationCollection::Dispose() {
    if (MarkCollections<OverviewRulerDecoration>* live = OverviewLive(state)) {
        if (live->Remove(id)) {
            state->cacheValid = false;
            NotifyInputDecorations(state->input);
        }
    }
}

int OverviewRulerDecorationCollection::GetRanges(Selection* out,
                                                 int cap) const {
    MarkCollections<OverviewRulerDecoration>* live = OverviewLive(state);
    MarkEntries<OverviewRulerDecoration>* entry =
        live ? live->Find(id) : nullptr;
    if (!entry) {
        return 0;
    }
    for (int i = 0; out && i < len(entry->decorations) && i < cap; i++) {
        out[i] = entry->decorations[i].range;
    }
    return len(entry->decorations);
}

static GutterDecorationsState* GutterEnsure(InputState* s) {
    if (!s) {
        return nullptr;
    }
    if (!s->gutterDecorations) {
        s->gutterDecorations = new GutterDecorationsState();
        s->gutterDecorations->input = s;
    }
    return s->gutterDecorations;
}

static OverviewRulerDecorationsState* OverviewEnsure(InputState* s) {
    if (!s) {
        return nullptr;
    }
    if (!s->overviewDecorations) {
        s->overviewDecorations = new OverviewRulerDecorationsState();
        s->overviewDecorations->input = s;
    }
    return s->overviewDecorations;
}

GutterDecorationCollection InputCreateGutterDecorationsCollection(
    InputState* s, const GutterDecoration* decorations, int n) {
    GutterDecorationCollection result;
    GutterDecorationsState* state = GutterEnsure(s);
    if (!state) {
        return result;
    }
    Vec<GutterDecoration> normalized;
    MarkNormalize(InputValue(s), decorations, n, &normalized);
    result.state = state;
    result.id = state->collections.Create(normalized.els, len(normalized));
    GutterDecorationsRetain(result.state);
    NotifyInputDecorations(s);
    return result;
}

OverviewRulerDecorationCollection InputCreateOverviewRulerDecorationsCollection(
    InputState* s, const OverviewRulerDecoration* decorations, int n) {
    OverviewRulerDecorationCollection result;
    OverviewRulerDecorationsState* state = OverviewEnsure(s);
    if (!state) {
        return result;
    }
    Vec<OverviewRulerDecoration> normalized;
    MarkNormalize(InputValue(s), decorations, n, &normalized);
    result.state = state;
    result.id = state->collections.Create(normalized.els, len(normalized));
    state->cacheValid = false;
    OverviewDecorationsRetain(result.state);
    NotifyInputDecorations(s);
    return result;
}

void InputSetGutterDecorationsWidth(InputState* s, float width) {
    if (!s || s->gutterDecorationsWidth == width) {
        return;
    }
    s->gutterDecorationsWidth = width;
}

float InputGutterStripWidth(const InputState* s) {
    if (!s || !s->gutterDecorations || !s->gutterDecorations->ownerAlive ||
        !s->gutterDecorations->collections.HasAny()) {
        return 0.f;
    }
    float w = s->gutterDecorationsWidth;
    if (w < 0.f) {
        w = 0.f;
    }
    return w + kGutterDecorationGap;
}

int InputGutterDecorations(const InputState* s, Selection range,
                           const GutterDecoration** out, int cap) {
    if (!s || !s->gutterDecorations || !s->gutterDecorations->ownerAlive) {
        return 0;
    }
    return s->gutterDecorations->collections.Intersecting(range, out, cap);
}

uint64_t InputOverviewRulerRevision(const InputState* s) {
    if (!s || !s->overviewDecorations || !s->overviewDecorations->ownerAlive) {
        return 0;
    }
    return s->overviewDecorations->collections.revision;
}

static int WrapRowsOf(const InputState* s, int line) {
    if (!s || !s->wrap.valid || line < 0 || line >= s->wrap.tree.LineCount()) {
        return 1;
    }
    const InputWrapLine* item = s->wrap.tree.Line(line);
    if (!item || item->nRows < 1) {
        return 1;
    }
    return item->nRows;
}

static int RowsBeforeLine(const InputState* s, int line) {
    if (!s || line <= 0) {
        return 0;
    }
    FoldMapRebuild((FoldMap*)&s->folds, InputLinesLen(s));
    bool wrapped = s->softWrap && s->wrap.valid && s->wrap.width > 0;
    bool folded = len(s->folds.folded) > 0;
    if (!wrapped && !folded) {
        return line;
    }
    if (!folded && wrapped && line <= s->wrap.tree.LineCount()) {
        if (line < s->wrap.tree.LineCount()) {
            return s->wrap.tree.RowsAbove(line);
        }
        return s->wrap.totalRows;
    }
    int n = 0;
    int lines = InputLinesLen(s);
    if (line > lines) {
        line = lines;
    }
    for (int i = 0; i < line; i++) {
        if (FoldMapLineHidden(&s->folds, i)) {
            continue;
        }
        int rows = wrapped ? WrapRowsOf(s, i) : 1;
        if (rows < 1) {
            rows = 1;
        }
        n += rows;
    }
    return n;
}

static int RowsOnLine(const InputState* s, int line) {
    if (!s) {
        return 1;
    }
    FoldMapRebuild((FoldMap*)&s->folds, InputLinesLen(s));
    if (FoldMapLineHidden(&s->folds, line)) {
        return 0;
    }
    if (!(s->softWrap && s->wrap.valid && s->wrap.width > 0)) {
        return 1;
    }
    int rows = WrapRowsOf(s, line);
    return rows < 1 ? 1 : rows;
}

static Selection DisplayRangeOfLine(const InputState* s, int line) {
    if (s && s->spacers) {
        Selection display = {};
        if (InputBufferLineDisplayRows(InputDisplayMap(s), line, &display)) {
            return display;
        }
    }
    if (RowsOnLine(s, line) <= 0) {
        return {-1, -1};
    }
    int start = RowsBeforeLine(s, line);
    return {start, start + RowsOnLine(s, line)};
}

static int DisplayRowOfLine(const InputState* s, int line) {
    Selection rows = DisplayRangeOfLine(s, line);
    if (rows.start >= 0) {
        return rows.start;
    }
    int visible = FoldMapNearestVisibleLine(&s->folds, line);
    Selection header = DisplayRangeOfLine(s, visible);
    return header.start < 0 ? 0 : header.start;
}

static int DisplayRowCountOf(const InputState* s) {
    if (!s) return 0;
    int displayed = s->spacers ? InputDisplayRowCount(InputDisplayMap(s)) : 0;
    return displayed > 0 ? displayed : RowsBeforeLine(s, InputLinesLen(s));
}

static int BufferLineAtDisplay(const InputState* s, int displayRow) {
    if (!s) {
        return 0;
    }
    if (s->spacers) {
        InputDisplayMapRef map = InputDisplayMap(s);
        int rows = InputDisplayRowCount(map);
        if (rows > 0) {
            return InputDisplayRowBufferLine(
                map, std::max(0, std::min(displayRow, rows - 1)));
        }
    }
    int lines = InputLinesLen(s);
    bool wrapped = s->softWrap && s->wrap.valid && s->wrap.width > 0;
    bool folded = len(s->folds.folded) > 0;
    if (!wrapped && !folded) {
        if (displayRow < 0) {
            return 0;
        }
        return displayRow < lines ? displayRow : (lines > 0 ? lines - 1 : 0);
    }
    if (!folded && wrapped) {
        int line = s->wrap.tree.LineAtRow(displayRow);
        if (line < 0) {
            line = 0;
        }
        return line;
    }
    int at = 0;
    for (int i = 0; i < lines; i++) {
        if (FoldMapLineHidden(&s->folds, i)) {
            continue;
        }
        int rows = wrapped ? WrapRowsOf(s, i) : 1;
        if (rows < 1) {
            rows = 1;
        }
        if (displayRow < at + rows) {
            return i;
        }
        at += rows;
    }
    return lines > 0 ? lines - 1 : 0;
}

DecorationRows InputDecorationRows(const InputState* s, Selection range) {
    DecorationRows out;
    if (!s) {
        return out;
    }
    Str text = InputValue(s);
    FoldMapRebuild((FoldMap*)&s->folds, InputLinesLen(s));
    int startLine = RopeOffsetToPoint(text, range.start).row;
    bool foldedStart = FoldMapLineHidden(&s->folds, startLine);
    int start = DisplayRowOfLine(s, startLine);
    if (range.IsEmpty() && !foldedStart) {
        Selection rows = DisplayRangeOfLine(s, startLine);
        int boundary = RopeLineStartOffset(text, startLine) == range.start
                           ? rows.start
                           : rows.end;
        if (rows.start < 0) {
            boundary = start;
        }
        out.boundary = true;
        out.start = boundary;
        out.end = boundary;
        return out;
    }
    int endLine = RopeOffsetToPoint(text, range.end).row;
    if (endLine > startLine && RopeLineStartOffset(text, endLine) == range
                                                                         .end) {
        endLine -= 1;
    }
    Selection endRows = DisplayRangeOfLine(s, endLine);
    int end =
        endRows.start >= 0 ? endRows.end : DisplayRowOfLine(s, endLine) + 1;
    if (end < start + 1) {
        end = start + 1;
    }
    out.foldedStart = foldedStart;
    out.start = start;
    out.end = end;
    return out;
}

Selection InputVisibleDecorationSpan(const InputState* s,
                                     Selection visibleLines) {
    if (!s || visibleLines.end <= visibleLines.start) {
        return {};
    }
    Str text = InputValue(s);
    FoldMapRebuild((FoldMap*)&s->folds, InputLinesLen(s));
    int last = visibleLines.end - 1;
    int lastRow = DisplayRowOfLine(s, last);
    int end = len(text);
    if (lastRow + 1 < DisplayRowCountOf(s)) {
        int line = BufferLineAtDisplay(s, lastRow + 1);
        end = RopeLineStartOffset(text, line);
    }
    int startLine = visibleLines.start;
    if (startLine < 0) {
        startLine = 0;
    }
    return {RopeLineStartOffset(text, startLine), end};
}

static Rgba MarkColor(const InputState* s, bool has, Rgba color) {
    return has ? color : (s ? s->editorForeground : Rgba{});
}

int InputLayoutGutterMarks(const InputState* s, float originX, double originY,
                           float lineH, double viewTop, double viewBottom,
                           GutterMark* out, int cap) {
    if (!s || !s->gutterDecorations || !s->gutterDecorations->ownerAlive ||
        !s->gutterDecorations->collections.HasAny() || lineH <= 0) {
        return 0;
    }
    float width = s->gutterDecorationsWidth;
    if (width < 0.f) {
        width = 0.f;
    }
    Str text = InputValue(s);
    Selection span = {0, len(text)};
    bool clip = viewBottom >= viewTop;
    const InlineCompletion& preview = s->inlineCompletion;
    if (clip) {
        int rows = DisplayRowCountOf(s);
        auto documentRow = [&](double y) {
            double row = (y - originY) / lineH;
            row -= std::max(0., std::min(row - preview.layoutBoundary,
                                         (double)preview.layoutRows));
            return (int)std::min(row, (double)rows);
        };
        int first = documentRow(viewTop);
        int last = documentRow(viewBottom) + 1;
        if (s->spacers || preview.layoutRows > 0) {
            first = BufferLineAtDisplay(s, first);
            last = BufferLineAtDisplay(s, last) + 1;
        }
        if (first < 0) {
            first = 0;
        }
        int lines = InputLinesLen(s);
        if (last < first) {
            last = first;
        }
        if (last > lines) {
            last = lines;
        }
        if (last <= first) {
            last = first + 1;
        }
        span = InputVisibleDecorationSpan(s, {first, last});
    }
    Selection query = {span.start, span.end + 1};
    int n = s->gutterDecorations->collections.Intersecting(query, nullptr, 0);
    Vec<const GutterDecoration*> found;
    if (n > 0) {
        VecResize(found, n);
        s->gutterDecorations->collections.Intersecting(query, found.els, n);
    }
    int count = 0;
    auto push = [&](double y, double h, Rgba color, bool pill) {
        if (clip && (y + h < viewTop || y > viewBottom)) {
            return;
        }
        if (out && count < cap) {
            out[count] = {originX, (float)y, width, (float)h, color, pill};
        }
        count++;
    };
    for (int i = 0; i < n; i++) {
        const GutterDecoration* d = found[i];
        Rgba color = MarkColor(s, d->hasColor, d->color);
        DecorationRows rows = InputDecorationRows(s, d->range);
        auto top = [&](int row) {
            double painted = row;
            if (row >= preview.layoutBoundary) painted += preview.layoutRows;
            return originY + lineH * painted;
        };
        if (rows.boundary) {
            push(top(rows.start) - kGutterBoundaryMarkHeight * 0.5f,
                 kGutterBoundaryMarkHeight, color, true);
            continue;
        }
        auto bar = [&](int from, int to, Rgba c) {
            int last = to - 1;
            if (last < from) {
                last = from;
            }
            double y = top(from);
            double bottom = top(last) + lineH;
            push(y, bottom - y, c, false);
        };
        if (!rows.foldedStart) {
            bar(rows.start, rows.end, color);
            continue;
        }
        Rgba folded = d->hasFoldedColor ? d->foldedColor : color;
        bar(rows.start, rows.start + 1, folded);
        if (rows.end > rows.start + 1) {
            bar(rows.start + 1, rows.end, color);
        }
    }
    return count;
}

static uint64_t FoldSignature(const InputState* s) {
    uint64_t hash = 14695981039346656037ull;
    if (!s) {
        return hash;
    }
    for (int i = 0; i < len(s->folds.folded); i++) {
        hash ^= (uint64_t)(uint32_t)s->folds.folded[i].startLine;
        hash *= 1099511628211ull;
        hash ^= (uint64_t)(uint32_t)s->folds.folded[i].endLine;
        hash *= 1099511628211ull;
    }
    return hash;
}

static int LaneIndex(OverviewRulerLane lane) {
    return (int)lane;
}

int InputLayoutOverviewRuler(InputState* s, float trackX, float trackY,
                             float trackW, float trackH, double contentHeight,
                             float paddingTop, float lineH,
                             OverviewRulerMark* out, int cap) {
    if (!s || !s->overviewDecorations || !s->overviewDecorations->ownerAlive ||
        contentHeight <= 0.f || trackH <= 0.f || lineH <= 0.f) {
        return 0;
    }
    OverviewRulerDecorationsState* store = s->overviewDecorations;
    int wrapRows = s->softWrap && s->wrap.valid ? s->wrap.totalRows : 0;
    int displayRows = DisplayRowCountOf(s);
    float wrapWidth = s->wrap.measuredWidth;
    uint64_t folds = FoldSignature(s);
    bool same = store->cacheValid &&
                store->cacheDecorations == store->collections.revision &&
                store->cacheDocument == s->docVersion &&
                store->cacheWrapRows == wrapRows &&
                store->cacheDisplayRows == displayRows &&
                store->cacheWrapWidth == wrapWidth &&
                store->cacheFolds == folds;
    if (!same) {
        Vec<OverviewCachedRow> rows;
        MarkCollections<OverviewRulerDecoration>& cols = store->collections;
        for (int e = 0; e < len(cols.entries); e++) {
            const MarkEntries<OverviewRulerDecoration>* entry = cols.entries[e];
            for (int i = 0; i < len(entry->decorations); i++) {
                const OverviewRulerDecoration& d = entry->decorations[i];
                DecorationRows placed = InputDecorationRows(s, d.range);
                OverviewCachedRow row;
                row.lane = d.lane;
                row.hasColor = d.hasColor;
                row.color = d.color;
                if (placed.boundary) {
                    row.start = placed.start;
                    row.end = placed.start;
                } else {
                    row.start = placed.start;
                    row.end = placed.end;
                }
                VecAppend(rows, row);
            }
        }
        std::sort(rows.els, rows.els + len(rows),
                  [](const OverviewCachedRow& a, const OverviewCachedRow& b) {
                      int la = LaneIndex(a.lane);
                      int lb = LaneIndex(b.lane);
                      return la < lb || (la == lb && a.start < b.start);
                  });
        store->cacheRows = rows;
        store->cacheValid = true;
        store->cacheDecorations = cols.revision;
        store->cacheDocument = s->docVersion;
        store->cacheWrapRows = wrapRows;
        store->cacheDisplayRows = displayRows;
        store->cacheWrapWidth = wrapWidth;
        store->cacheFolds = folds;
    }
    if (len(store->cacheRows) == 0) {
        return 0;
    }
    double scale = trackH / contentHeight;
    struct Merged {
        OverviewRulerLane lane;
        Rgba color;
        float top;
        float bottom;
    };
    Vec<Merged> merged;
    for (int i = 0; i < len(store->cacheRows); i++) {
        const OverviewCachedRow& row = store->cacheRows[i];
        float y0 =
            trackY + (float)((paddingTop + lineH * (double)row.start) * scale);
        float y1 =
            trackY + (float)((paddingTop + lineH * (double)row.end) * scale);
        float height = y1 - y0;
        if (height < kMinOverviewRulerMarkHeight) {
            height = kMinOverviewRulerMarkHeight;
        }
        float top = y0 + (y1 - y0 - height) * 0.5f;
        float limit = trackY + trackH - height;
        if (limit < trackY) {
            limit = trackY;
        }
        if (top < trackY) {
            top = trackY;
        }
        if (top > limit) {
            top = limit;
        }
        Rgba color = MarkColor(s, row.hasColor, row.color);
        if (len(merged) > 0) {
            Merged& last = merged[len(merged) - 1];
            if (last.lane == row.lane && RgbaEq(last.color, color) &&
                top <= last.bottom + 1.f) {
                float bottom = top + height;
                if (bottom > last.bottom) {
                    last.bottom = bottom;
                }
                continue;
            }
        }
        VecAppend(merged, Merged{row.lane, color, top, top + height});
    }
    float third = trackW / 3.f;
    int count = len(merged);
    for (int i = 0; i < count; i++) {
        float x = trackX;
        float w = third;
        switch (merged[i].lane) {
            case OverviewRulerLane::Left:
                x = trackX;
                w = third;
                break;
            case OverviewRulerLane::Center:
                x = trackX + third;
                w = third;
                break;
            case OverviewRulerLane::Right:
                x = trackX + third * 2.f;
                w = third;
                break;
            case OverviewRulerLane::Full:
                x = trackX;
                w = trackW;
                break;
        }
        if (out && i < cap) {
            out[i] = {merged[i].lane,
                      merged[i].color,
                      x,
                      merged[i].top,
                      w,
                      merged[i].bottom - merged[i].top};
        }
    }
    return count;
}

// ─── frame geometry (element.rs) ───────────────────────────────────────────

int FrameOutlinePoints(const RangeCorners* corners, int n, Vec<Point>* out) {
    if (!corners || n <= 0 || !out) {
        return 0;
    }
    int base = len(out);
    // Each row is read as (top_left, bottom_right).
    Point firstTl = corners[0].topLeft, firstBr = corners[0].bottomRight;
    Point lastTl = corners[n - 1].topLeft, lastBr = corners[n - 1].bottomRight;
    VecAppend(*out, firstTl);
    VecAppend(*out, Point{firstBr.x, firstTl.y});
    for (int i = 0; i + 1 < n; i++) {
        Point curBr = corners[i].bottomRight;
        Point nextBr = corners[i + 1].bottomRight;
        VecAppend(*out, curBr);
        VecAppend(*out, Point{nextBr.x, curBr.y});
        VecAppend(*out, Point{nextBr.x, nextBr.y});
    }
    if ((*out)[len(out) - 1] != lastBr) {
        VecAppend(*out, lastBr);
    }
    VecAppend(*out, Point{lastTl.x, lastBr.y});
    for (int i = n - 2; i >= 0; i--) {
        Point curTl = corners[i + 1].topLeft;
        Point nextTl = corners[i].topLeft;
        VecAppend(*out, Point{curTl.x, curTl.y});
        VecAppend(*out, Point{nextTl.x, curTl.y});
        VecAppend(*out, Point{nextTl.x, nextTl.y});
    }
    if ((*out)[len(out) - 1] != (*out)[base]) {
        Point first = (*out)[base];
        VecAppend(*out, first);
    }
    return len(out) - base;
}

void PadFrameCorners(RangeCorners* corners, int n, float horizontalPadding) {
    for (int i = 0; corners && i < n; i++) {
        corners[i].topLeft.x -= horizontalPadding;
        corners[i].topRight.x += horizontalPadding;
        corners[i].bottomLeft.x -= horizontalPadding;
        corners[i].bottomRight.x += horizontalPadding;
    }
}

float SnapFrameOutline(Point* points, int n, float strokeWidth,
                       float scaleFactor) {
    float physical = ceilf(fabsf(strokeWidth * scaleFactor) - 0.5f);
    if (physical < 1.f) {
        physical = 1.f;
    }
    float width = physical / scaleFactor;
    float center = fmodf(physical, 2.f) == 0.f ? 0.f : 0.5f;
    for (int i = 0; points && i < n; i++) {
        points[i].x =
            (roundf(points[i].x * scaleFactor - center) + center) / scaleFactor;
        points[i].y =
            (roundf(points[i].y * scaleFactor - center) + center) / scaleFactor;
    }
    return width;
}

bool ClampFrameToContentMask(Point* points, int n, float strokeWidth,
                             Bounds contentMask) {
    bool allLeft = true;
    bool allRight = true;
    for (int i = 0; points && i < n; i++) {
        allLeft = allLeft && points[i].x <= contentMask.x;
        allRight = allRight && points[i].x >= contentMask.Right();
    }
    if (allLeft || allRight) return false;
    float half = strokeWidth / 2.f;
    float minX = contentMask.x + half;
    float maxX = std::max(contentMask.x + contentMask.w - half, minX);
    for (int i = 0; points && i < n; i++) {
        points[i].x = std::min(std::max(points[i].x, minX), maxX);
    }
    return true;
}

static DiagnosticRelatedInformation* CloneRelated(
    Arena* a, const DiagnosticRelatedInformation* src, int n) {
    if (!src || n <= 0) {
        return nullptr;
    }
    auto* dst = (DiagnosticRelatedInformation*)Alloc(
        a, (int)(sizeof(DiagnosticRelatedInformation) * (size_t)n));
    for (int i = 0; i < n; i++) {
        dst[i] = src[i];
        dst[i].uri = StrDup(a, src[i].uri);
        dst[i].message = StrDup(a, src[i].message);
    }
    return dst;
}

static Diagnostic CloneDiagnostic(Arena* a, const Diagnostic& src) {
    Diagnostic result = src;
    result.message = StrDup(a, src.message);
    result.source = StrDup(a, src.source);
    result.code = StrDup(a, src.code);
    result.codeDescriptionUri = StrDup(a, src.codeDescriptionUri);
    result.data = StrDup(a, src.data);
    result.relatedInformation =
        CloneRelated(a, src.relatedInformation, src.nRelatedInformation);
    if (src.tags && src.nTags > 0) {
        auto* tags = (DiagnosticTag*)Alloc(
            a, (int)(sizeof(DiagnosticTag) * (size_t)src.nTags));
        memcpy(tags, src.tags, sizeof(DiagnosticTag) * (size_t)src.nTags);
        result.tags = tags;
    }
    return result;
}

DiagnosticSet::DiagnosticSet(Str value) {
    Reset(value);
}

DiagnosticSet::~DiagnosticSet() {
    ArenaDelete(arena);
}

void DiagnosticSet::Reset(Str value) {
    VecClear(diagnostics);
    ArenaDelete(arena);
    arena = ArenaNew();
    text = StrDup(arena, value);
}

void DiagnosticSet::Push(const Diagnostic& diagnostic) {
    DiagnosticEntry entry;
    entry.range
        .start = RopeClipOffset(text, diagnostic.range.start, Bias::Left);
    entry.range.end = RopeClipOffset(text, diagnostic.range.end, Bias::Right);
    if (entry.range.end < entry.range.start) {
        entry.range.end = entry.range.start;
    }
    entry.diagnostic = CloneDiagnostic(arena, diagnostic);
    entry.diagnostic.range = entry.range;
    int at = 0;
    while (at < len(diagnostics) && diagnostics[at].range.start <= entry.range
                                                                       .start) {
        at++;
    }
    VecInsertAt(diagnostics, at, entry);
}

void DiagnosticSet::Extend(const Diagnostic* values, int n) {
    for (int i = 0; values && i < n; i++) {
        Push(values[i]);
    }
}

void DiagnosticSet::Clear() {
    // Keep the arena because callers may still hold entries returned by the
    // last range query until their operation ends. Reset releases it when the
    // document itself changes.
    VecClear(diagnostics);
}

DiagnosticSummary DiagnosticSet::Summary() const {
    DiagnosticSummary result;
    result.count = len(diagnostics);
    if (len(diagnostics) > 0) {
        result.start = diagnostics[0].range.start;
        // An entry may end before an earlier one that it lies inside.
        for (const DiagnosticEntry& entry : diagnostics) {
            result.end = std::max(result.end, entry.range.end);
        }
    }
    return result;
}

int DiagnosticSet::Range(Selection range, const DiagnosticEntry** out,
                         int cap) const {
    int total = 0;
    for (int i = 0; i < len(diagnostics); i++) {
        const DiagnosticEntry& entry = diagnostics[i];
        if (entry.range.start >= range.end) {
            break;
        }
        // Entries inside an earlier one may end before the range.
        if (entry.range.end >= range.start) {
            if (out && total < cap) {
                out[total] = &entry;
            }
            total++;
        }
    }
    return total;
}

const DiagnosticEntry* DiagnosticSet::ForOffset(int offset) const {
    const DiagnosticEntry* result = nullptr;
    return Range({offset, offset + 1}, &result, 1) > 0 ? result : nullptr;
}

const DiagnosticEntry* DiagnosticSet::At(int index) const {
    return index >= 0 && index < len(diagnostics) ? &diagnostics[index]
                                                  : nullptr;
}

DisplayMap::DisplayMap(int columns) : wrapColumns(std::max(0, columns)) {
    SetText({});
}

DisplayMap::~DisplayMap() {
    StrFree(text);
}

void DisplayMap::SetText(Str value) {
    Str copy = StrDup(value);
    StrFree(text);
    text = copy;
    Rebuild();
}

void DisplayMap::OnTextChanged(Str value) {
    SetText(value);
}

void DisplayMap::SetWrapColumns(int columns) {
    columns = std::max(0, columns);
    if (wrapColumns != columns) {
        wrapColumns = columns;
        Rebuild();
    }
}

void DisplayMap::SetWrappingIndent(WrappingIndent indent) {
    if (wrappingIndent != indent) {
        wrappingIndent = indent;
        Rebuild();
    }
}

void DisplayMap::SetTabSize(TabSize value) {
    value.tabSize = std::max(1, value.tabSize);
    if (tab.tabSize != value.tabSize || tab.hardTabs != value.hardTabs) {
        tab = value;
        Rebuild();
    }
}

BufferPoint DisplayMap::ClipBufferPoint(BufferPoint point) const {
    int lines = BufferLineCount();
    point.line = std::max(0, std::min(point.line, lines - 1));
    Str line = RopeSliceLine(text, point.line);
    point.col = RopeClipOffset(line, point.col, Bias::Left);
    return point;
}

DisplayPoint DisplayMap::BufferPosToDisplayPos(BufferPoint point) const {
    point = ClipBufferPoint(point);
    int firstForLine = -1;
    for (int i = 0; i < len(rows); i++) {
        const DisplayMapRow& row = rows[i];
        if (row.bufferLine != point.line) {
            continue;
        }
        if (firstForLine < 0) {
            firstForLine = i;
        }
        if (point.col < row.endCol ||
            (point.col == row.endCol &&
             (i + 1 == len(rows) || rows[i + 1].bufferLine != point.line))) {
            return {i, point.col - row.startCol};
        }
    }
    if (firstForLine >= 0) {
        return {firstForLine, 0};
    }
    int nearestLine = FoldMapNearestVisibleLine(&foldMap, point.line);
    for (int i = 0; i < len(rows); i++) {
        if (rows[i].bufferLine == nearestLine) {
            return {i, 0};
        }
    }
    return {};
}

BufferPoint DisplayMap::DisplayPosToBufferPos(DisplayPoint point) const {
    if (len(rows) == 0) {
        return {};
    }
    int rowIx = std::max(0, std::min(point.row, len(rows) - 1));
    const DisplayMapRow& row = rows[rowIx];
    int width = std::max(0, row.endCol - row.startCol);
    return {row.bufferLine,
            row.startCol + std::max(0, std::min(point.col, width))};
}

static int DisplayColumnAt(Str text, int end, int tabSize) {
    int column = 0;
    int tab = std::max(1, tabSize);
    for (int at = 0; at < len(text) && at < end;) {
        uint32_t rune = 0;
        int n = Utf8At(text, at, &rune);
        if (n <= 0) {
            break;
        }
        if (rune == '\t') {
            column += tab - column % tab;
        } else {
            column++;
        }
        at += n;
    }
    return column;
}

static int DisplayAdvanceColumns(Str text, int start, int columns,
                                 int tabSize) {
    int at = start;
    int used = 0;
    int tab = std::max(1, tabSize);
    while (at < len(text)) {
        uint32_t rune = 0;
        int n = Utf8At(text, at, &rune);
        if (n <= 0) {
            break;
        }
        int width = rune == '\t' ? tab - used % tab : 1;
        if (used > 0 && used + width > columns) {
            break;
        }
        used += width;
        at += n;
        if (used >= columns) {
            break;
        }
    }
    // A wrap narrower than one glyph still has to make progress.
    if (at == start && at < len(text)) {
        uint32_t rune = 0;
        int n = Utf8At(text, at, &rune);
        at += std::max(1, n);
    }
    return std::min(at, len(text));
}

static int DisplayWrappedLineCount(Str value, int wrapColumns,
                                   WrappingIndent indent, int tabSize) {
    if (wrapColumns <= 0 || len(value) == 0) {
        return 1;
    }
    int leadingEnd = 0;
    while (leadingEnd < len(value) &&
           (value.s[leadingEnd] == ' ' || value.s[leadingEnd] == '\t')) {
        leadingEnd++;
    }
    int leading = indent == WrappingIndent::Same
                      ? DisplayColumnAt(value, leadingEnd, tabSize)
                      : 0;
    int continuation = std::max(1, wrapColumns - leading);
    int count = 0;
    int start = 0;
    while (start < len(value)) {
        int columns = count == 0 ? wrapColumns : continuation;
        start = DisplayAdvanceColumns(value, start, columns, tabSize);
        count++;
    }
    return std::max(1, count);
}

int DisplayMap::WrapRowCount() const {
    int count = 0;
    int lines = BufferLineCount();
    for (int line = 0; line < lines; line++) {
        count += DisplayWrappedLineCount(RopeSliceLine(text, line), wrapColumns,
                                         wrappingIndent, tab.tabSize);
    }
    return count;
}

int DisplayMap::BufferLineCount() const {
    return RopeLinesLen(text);
}

int DisplayMap::DisplayRowToBufferLine(int row) const {
    return row >= 0 && row < len(rows) ? rows[row].bufferLine : 0;
}

Selection DisplayMap::BufferLineToDisplayRowRange(int line) const {
    int start = -1;
    int end = -1;
    for (int i = 0; i < len(rows); i++) {
        if (rows[i].bufferLine == line) {
            if (start < 0) {
                start = i;
            }
            end = i + 1;
        }
    }
    return start < 0 ? Selection{-1, -1} : Selection{start, end};
}

bool DisplayMap::IsBufferLineHidden(int line) const {
    return BufferLineToDisplayRowRange(line).start < 0;
}

int DisplayMap::BufferLineToDisplayRow(int line) const {
    Selection range = BufferLineToDisplayRowRange(line);
    if (range.start >= 0) {
        return range.start;
    }
    return BufferPosToDisplayPos({line, 0}).row;
}

void DisplayMap::SetFoldCandidates(const FoldRange* ranges, int n) {
    FoldMapSetCandidates(&foldMap, ranges, n);
    Rebuild();
}

void DisplayMap::SetFoldedLines(const int* starts, int count) {
    FoldMapSetFoldedLines(&foldMap, starts, count);
    Rebuild();
}

void DisplayMap::SetFolded(int startLine, bool folded) {
    FoldMapSetFolded(&foldMap, startLine, folded);
    Rebuild();
}

void DisplayMap::ToggleFold(int startLine) {
    FoldMapToggle(&foldMap, startLine);
    Rebuild();
}

bool DisplayMap::IsFoldedAt(int startLine) const {
    return FoldMapIsFolded(&foldMap, startLine);
}

bool DisplayMap::IsFoldCandidate(int startLine) const {
    return FoldMapIsCandidate(&foldMap, startLine);
}

void DisplayMap::ClearFolds() {
    FoldMapClearFolds(&foldMap);
    Rebuild();
}

void DisplayMap::AdjustFoldsForEdit(Str oldText, Selection editedRange,
                                    Str inserted) {
    RopePoint start = RopeOffsetToPoint(oldText, editedRange.start);
    RopePoint end = RopeOffsetToPoint(oldText, editedRange.end);
    int newLines = 0;
    for (int i = 0; i < len(inserted); i++) {
        newLines += inserted.s[i] == '\n';
    }
    FoldMapAdjustForEdit(&foldMap, start.row, end.row,
                         newLines - (end.row - start.row));
}

void DisplayMap::Rebuild() {
    VecClear(rows);
    int lineCount = BufferLineCount();
    FoldMapRebuild(&foldMap, lineCount);
    for (int line = 0; line < lineCount; line++) {
        if (FoldMapLineHidden(&foldMap, line)) {
            continue;
        }
        Str value = RopeSliceLine(text, line);
        if (wrapColumns <= 0 || len(value) == 0) {
            VecAppend(rows, {line, 0, len(value)});
            continue;
        }
        int leadingEnd = 0;
        while (leadingEnd < len(value) &&
               (value.s[leadingEnd] == ' ' || value.s[leadingEnd] == '\t')) {
            leadingEnd++;
        }
        int leading = wrappingIndent == WrappingIndent::Same
                          ? DisplayColumnAt(value, leadingEnd, tab.tabSize)
                          : 0;
        int continuation = std::max(1, wrapColumns - leading);
        int start = 0;
        int row = 0;
        while (start < len(value)) {
            int columns = row == 0 ? wrapColumns : continuation;
            int end = DisplayAdvanceColumns(value, start, columns, tab.tabSize);
            VecAppend(rows, {line, start, end});
            start = end;
            row++;
        }
    }
}

bool HighlightStyleResolver::Style(Str name, TextSpan* out) const {
    return style && style(data, name, out);
}

Str InputHighlighter::Language() const {
    return language ? language(data) : Str{};
}

void InputHighlighter::Update(const InputEdit* edit, Str text,
                              bool folding) const {
    if (update) {
        update(data, edit, text, folding);
    }
}

void InputHighlighter::UpdateBatch(const InputEditWithText* edits, int n,
                                   bool folding) const {
    if (updateBatch) {
        updateBatch(data, edits, n, folding);
        return;
    }
    // The default: each edit to `update` in turn, with the text after it.
    for (int i = 0; i < n; i++) {
        Update(&edits[i].edit, edits[i].text, folding);
    }
}

int InputHighlighter::Styles(Selection range,
                             const HighlightStyleResolver* resolver, Arena* a,
                             TextSpan** out) const {
    return styles ? styles(data, range, resolver, a, out) : 0;
}

int InputHighlighter::FoldRanges(Str text, Selection changedRange, Arena* a,
                                 FoldRange** out) const {
    return foldRanges ? foldRanges(data, text, changedRange, a, out) : 0;
}

int InputHighlighter::SyntaxContexts(Selection range, Arena* a,
                                     SyntaxContextRange** out) const {
    return syntaxContexts ? syntaxContexts(data, range, a, out) : -1;
}

bool InputHighlighterFactory::Create(Str language,
                                     InputHighlighter* out) const {
    return create && create(data, language, out);
}

El* FoldIconRenderer::Render(Ctx* cx, int line, bool folded) const {
    return render ? render(data, cx, line, folded) : nullptr;
}

// ─── line_wrapper.rs / text_wrapper.rs ────────────────────────────────────

bool LineWrapperIsWordChar(uint32_t c) {
    // ASCII alphanumeric characters, for English, numbers: `Hello123`.
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9')) {
        return true;
    }
    // Latin-1 Supplement, Latin Extended-A and -B, Cyrillic, Vietnamese
    // (Latin Extended Additional and the combining diacritics) and Bengali.
    if ((c >= 0x00C0 && c <= 0x00FF) || (c >= 0x0100 && c <= 0x017F) ||
        (c >= 0x0180 && c <= 0x024F) || (c >= 0x0400 && c <= 0x04FF) ||
        (c >= 0x1E00 && c <= 0x1EFF) || (c >= 0x0300 && c <= 0x036F) ||
        (c >= 0x0980 && c <= 0x09FF)) {
        return true;
    }
    switch (c) {
        // `a-b`, `var_name`, `I'm`/`won’t`, `@mention`, `#hashtag`, `100%`,
        // `3.1415`, `2^3`, `a~b`, `a=1`, `Self::new`; trailing `,` `.` `:`
        // `;` stay attached to the word before them.
        case '-':
        case '_':
        case '.':
        case '\'':
        case 0x2019: // ’
        case 0x2018: // ‘
        case '$':
        case '%':
        case '@':
        case '#':
        case '^':
        case '~':
        case ',':
        case '=':
        case ':':
        case ';':
        // Closing punctuation never starts a line (UAX #14 LB13).
        case '!':
        case ')':
        case ']':
        case '}':
        case '"':
        case 0x201D: // ”
        case 0x00BB: // »
        case 0x2026: // …
        // `⋯`, which Zed keeps at the end of the line.
        case 0x22EF:
        // Non-breaking glue.
        case 0x202F:
        case 0x00A0:
        case 0x2011:
            return true;
        default:
            return false;
    }
}

void LineWrapperWrapLine(const LineFragment* fragments, int n, float wrapWidth,
                         WrapCharWidth widthFor, void* user,
                         Vec<WrapBoundary>* out) {
    float width = 0;
    int firstNonWhitespace = -1;
    int indent = -1;
    int lastCandidateIx = 0;
    float lastCandidateWidth = 0;
    int lastWrapIx = 0;
    uint32_t prevC = 0;
    int index = 0;
    for (int f = 0; f < n; f++) {
        const LineFragment& frag = fragments[f];
        bool element = frag.elementLen > 0 && !frag.text.s;
        int at = 0;
        while (element ? at == 0 : at < len(frag.text)) {
            int ix = index;
            uint32_t c = 0;
            int bytes = 0;
            if (element) {
                bytes = frag.elementLen;
            } else {
                bytes = Utf8At(frag.text, at, &c);
                if (bytes <= 0) {
                    bytes = 1;
                }
            }
            at += element ? 1 : bytes;
            index += bytes;
            uint32_t newPrevC = prevC;
            float itemWidth = 0;
            if (element) {
                if (prevC == ' ' && firstNonWhitespace >= 0) {
                    lastCandidateIx = ix;
                    lastCandidateWidth = width;
                }
                if (firstNonWhitespace < 0) {
                    firstNonWhitespace = ix;
                }
                itemWidth = frag.elementWidth;
            } else {
                if (c == '\n') {
                    continue;
                }
                if (LineWrapperIsWordChar(c)) {
                    if (prevC == ' ' && c != ' ' && firstNonWhitespace >= 0) {
                        lastCandidateIx = ix;
                        lastCandidateWidth = width;
                    }
                } else if (c != ' ' && firstNonWhitespace >= 0) {
                    // CJK may not be space separated: `Hello world你好世界`.
                    lastCandidateIx = ix;
                    lastCandidateWidth = width;
                }
                if (c != ' ' && firstNonWhitespace < 0) {
                    firstNonWhitespace = ix;
                }
                newPrevC = c;
                itemWidth = widthFor(user, c);
            }
            width += itemWidth;
            if (width > wrapWidth && ix > lastWrapIx) {
                if (indent < 0 && firstNonWhitespace >= 0) {
                    indent = std::min(kLineWrapperMaxIndent,
                                      firstNonWhitespace - lastWrapIx);
                }
                if (lastCandidateIx > 0) {
                    lastWrapIx = lastCandidateIx;
                    width -= lastCandidateWidth;
                    lastCandidateIx = 0;
                } else {
                    lastWrapIx = ix;
                    width = itemWidth;
                }
                if (indent >= 0) {
                    width += widthFor(user, ' ') * (float)indent;
                }
                VecAppend(*out,
                          WrapBoundary{lastWrapIx, indent >= 0 ? indent : 0});
            }
            prevC = newPrevC;
        }
    }
}

void LineBreakOpportunities(Str text, Vec<int>* out) {
    auto breaks = unicode_linebreak::LineBreaks(text);
    unicode_linebreak::LineBreak next;
    while (breaks.Next(&next)) {
        VecAppend(*out, next.offset);
    }
}

bool WidthRange::Fits(float measured, float available, float indent) {
    bool fits = measured <= available;
    float boundary = measured + indent;
    if (fits) {
        float up = nextafterf(boundary, HUGE_VALF);
        if (up == up && up > minimum) {
            minimum = up;
        }
    } else {
        float down = nextafterf(boundary, -HUGE_VALF);
        if (down == down && down < maximum) {
            maximum = down;
        }
    }
    return fits;
}

// How many leading `candidates` fit. -1 means a candidate ran past `limit`
// and the caller must fall back to the grapheme search. Every comparison
// that does run narrows `valid`.
static int FittingCount(const int* candidates, int nCandidates, Str text,
                        int start, float available, float indent, int limit,
                        bool hasLimit, WidthRange* valid, WrapMeasureFn measure,
                        void* user) {
    auto fits = [&](int end) -> int {
        if (hasLimit && end > limit) {
            return -1;
        }
        float measured = measure(user, Str(text.s + start, end - start));
        return valid->Fits(measured, available, indent) ? 1 : 0;
    };
    int low = 0;
    int high = 1;
    while (high <= nCandidates) {
        int answer = fits(candidates[high - 1]);
        if (answer < 0) {
            return -1;
        }
        if (answer == 0) {
            break;
        }
        low = high;
        if (high == nCandidates) {
            break;
        }
        high = high > nCandidates / 2 ? nCandidates : high * 2;
    }
    while (low + 1 < high) {
        int mid = (low + high) / 2;
        int answer = fits(candidates[mid - 1]);
        if (answer < 0) {
            return -1;
        }
        if (answer) {
            low = mid;
        } else {
            high = mid;
        }
    }
    return low;
}

// What both measured wrappers start from: the indent a continuation row
// keeps (WrappingIndent::Same, capped at kLineWrapperMaxIndent), the end of
// every grapheme, and the line-break opportunities that fall on a grapheme
// boundary.
static int WrapLineScan(Str text, WrappingIndent indentMode, Vec<int>* ends,
                        Vec<int>* opportunities, bool scalarBoundaries) {
    VecClear(*ends);
    VecClear(*opportunities);
    int n = len(text);
    int indent = 0;
    if (indentMode == WrappingIndent::Same) {
        while (indent < n && text.s[indent] == ' ' &&
               indent < kLineWrapperMaxIndent) {
            indent++;
        }
    }
    for (int at = 0; at < n;) {
        if (scalarBoundaries) {
            uint32_t c = 0;
            at += Utf8At(text, at, &c);
        } else {
            // Start from a known cluster boundary so a run of flag emoji
            // does not rescan its entire regional-indicator prefix.
            at += TextNextGraphemeBoundary(Str(text.s + at, n - at), 0);
        }
        if (scalarBoundaries || Utf8IsCharBoundary(text, at)) {
            VecAppend(*ends, at);
        }
    }
    if (len(ends) == 0 || (*ends)[len(ends) - 1] != n) {
        VecAppend(*ends, n);
    }
    LineBreakOpportunities(text, opportunities);
    if (!scalarBoundaries) {
        int count = 0;
        int cluster = 0;
        for (int offset : *opportunities) {
            while (cluster < len(*ends) && (*ends)[cluster] < offset) {
                cluster++;
            }
            if (cluster < len(*ends) && (*ends)[cluster] == offset) {
                (*opportunities)[count++] = offset;
            }
        }
        VecResize(*opportunities, count);
    }
    return indent;
}

void MeasuredWrap(Str text, float width, WrappingIndent indentMode,
                  WrapMeasureFn measure, void* user, Vec<WrapBoundary>* out,
                  WidthRange* valid, MeasuredWrapScratch* scratch,
                  bool scalarBoundaries) {
    WidthRange local = WidthRange::All();
    if (!valid) {
        valid = &local;
    } else {
        *valid = WidthRange::All();
    }
    int n = len(text);
    if (n <= 0 || !measure) {
        return;
    }
    MeasuredWrapScratch localScratch;
    if (!scratch) scratch = &localScratch;
    Vec<int>& ends = scratch->ends;
    Vec<int>& opportunities = scratch->opportunities;
    int indent =
        WrapLineScan(text, indentMode, &ends, &opportunities, scalarBoundaries);
    float indentWidth = measure(user, Str(text.s, indent));
    // A single word can span the rest of the line. Past this window the
    // original grapheme search decides, and that probe is not a word break.
    const int kMaxWordProbeGraphemes = 256;
    int first = 0;
    int firstWord = 0;
    int start = 0;
    while (first < len(ends)) {
        float available = start == 0 ? width : width - indentWidth;
        float rowIndent = start == 0 ? 0.f : indentWidth;
        int wordProbeEnd = n;
        if (len(ends) - first >= kMaxWordProbeGraphemes) {
            wordProbeEnd = ends[first + kMaxWordProbeGraphemes - 1];
        }
        while (firstWord < len(opportunities)) {
            int ix = opportunities[firstWord];
            bool skip = ix <= start || (start == 0 && ix <= indent);
            if (!skip) {
                break;
            }
            firstWord++;
        }
        const int* words = opportunities.els + firstWord;
        int nWords = len(opportunities) - firstWord;
        int wordCount =
            FittingCount(words, nWords, text, start, available, rowIndent,
                         wordProbeEnd, true, valid, measure, user);
        int end = 0;
        if (wordCount > 0) {
            end = words[wordCount - 1];
        } else {
            int count = FittingCount(ends.els + first, len(ends) - first, text,
                                     start, available, rowIndent, 0, false,
                                     valid, measure, user);
            int fittingEnd = ends[first + std::max(count, 1) - 1];
            if (fittingEnd == n) {
                break;
            }
            int wc = 0;
            while (wc < nWords && words[wc] <= fittingEnd) {
                wc++;
            }
            end = wc >= 1 ? words[wc - 1] : fittingEnd;
        }
        if (end == n) {
            break;
        }
        VecAppend(*out, WrapBoundary{end, indent});
        while (first < len(ends) && ends[first] <= end) {
            first++;
        }
        start = end;
    }
}

void MeasuredWrapBoundaries(Str text, float width, WrappingIndent indentMode,
                            WrapMeasureFn measure, void* user,
                            Vec<WrapBoundary>* out, WrapCharWidth hint,
                            void* hintUser) {
    int n = len(text);
    if (n <= 0) {
        return;
    }
    Vec<int> ends;
    Vec<int> opportunities;
    int indent = WrapLineScan(text, indentMode, &ends, &opportunities, false);
    float indentWidth = measure(user, Str(text.s, indent));
    auto widthOf = [&](int start, int end) {
        return measure(user, Str(text.s + start, end - start));
    };
    int first = 0;
    int start = 0;
    while (first < len(ends)) {
        float available = start == 0 ? width : width - indentWidth;
        // Find the fitting prefix locally. Exponential probing avoids shaping
        // the entire remaining logical line for every visual row of a long
        // paste.
        int remaining = len(ends) - first;
        auto fits = [&](int count) {
            return widthOf(start, ends[first + count - 1]) <= available;
        };
        // Where the search starts: one grapheme, as Rust's does, or as many
        // as the hint's widths say fit.
        int guess = 1;
        if (hint) {
            float sum = 0;
            int from = start;
            int count = 0;
            while (count < remaining) {
                uint32_t c = 0;
                Utf8At(text, from, &c);
                sum += hint(hintUser, c);
                if (sum > available && count > 0) {
                    break;
                }
                from = ends[first + count];
                count++;
            }
            guess = std::max(count, 1);
        }
        // `low` graphemes fit (or none do); `high` do not, or is past the
        // end.
        int low = 0;
        int high = remaining + 1;
        if (fits(guess)) {
            low = guess;
            int step = 1;
            while (low < remaining) {
                int probe = std::min(low + step, remaining);
                if (!fits(probe)) {
                    high = probe;
                    break;
                }
                low = probe;
                step *= 2;
            }
        } else {
            high = guess;
            int step = 1;
            while (high - step > 0) {
                int probe = high - step;
                if (fits(probe)) {
                    low = probe;
                    break;
                }
                high = probe;
                step *= 2;
            }
        }
        while (low + 1 < high) {
            int mid = (low + high) / 2;
            if (fits(mid)) {
                low = mid;
            } else {
                high = mid;
            }
        }
        // An indivisible grapheme wider than the viewport still consumes a
        // row.
        int fittingEnd = ends[first + std::max(low, 1) - 1];
        if (fittingEnd == n) {
            break;
        }
        // The last opportunity at or before the fitting end.
        int end = fittingEnd;
        for (int i = len(opportunities) - 1; i >= 0; i--) {
            if (opportunities[i] <= fittingEnd) {
                int ix = opportunities[i];
                if (ix > start && (start != 0 || ix > indent)) {
                    end = ix;
                }
                break;
            }
        }
        VecAppend(*out, WrapBoundary{end, indent});
        while (first < len(ends) && ends[first] <= end) {
            first++;
        }
        start = end;
    }
}

void TextWrapperWrapItem(Str line, bool wrap, WrappingIndent indent,
                         WrapLineFn wrapLine, void* user, Vec<int>* rows,
                         int* indentChars, Vec<WrapBoundary>* scratch) {
    VecClear(*rows);
    int prev = 0;
    int indentOut = 0;
    if (wrap) {
        Vec<WrapBoundary> local;
        Vec<WrapBoundary>& boundaries = scratch ? *scratch : local;
        VecClear(boundaries);
        wrapLine(user, line, 0, &boundaries);
        if (indent == WrappingIndent::Same) {
            // Only a line that wraps has boundaries at all.
            for (int i = 0; i < len(boundaries); i++) {
                VecAppend(*rows, prev);
                prev = boundaries[i].ix;
                indentOut = boundaries[i].nextIndent;
            }
        } else if (len(boundaries) > 0) {
            // The first visual row keeps the line's leading indentation, so
            // it is wrapped as is; the rest wrap again at the full width.
            int first = boundaries[0].ix;
            VecAppend(*rows, prev);
            prev = first;
            VecClear(boundaries);
            wrapLine(user, Str(line.s + first, len(line) - first), first,
                     &boundaries);
            for (const WrapBoundary& boundary : boundaries) {
                VecAppend(*rows, prev);
                prev = first + boundary.ix;
            }
        }
    }
    // The rest of the line.
    if (prev < len(line) || prev == 0) {
        VecAppend(*rows, prev);
    }
    if (indentChars) {
        *indentChars = indentOut;
    }
}

} // namespace gpui
