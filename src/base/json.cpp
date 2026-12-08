#include "base/json.h"

#include <stdlib.h>

namespace gpui {

// Where the parse has got to. Everything it builds goes in `a`.
struct JsonParser {
    Arena* a = nullptr;
    const char* p = nullptr;
    const char* end = nullptr;
    bool bad = false;
};

static void SkipSpace(JsonParser* jp) {
    while (jp->p < jp->end) {
        char c = *jp->p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            jp->p++;
            continue;
        }
        break;
    }
}

static bool Eat(JsonParser* jp, char c) {
    SkipSpace(jp);
    if (jp->p < jp->end && *jp->p == c) {
        jp->p++;
        return true;
    }
    return false;
}

static bool Literal(JsonParser* jp, const char* word) {
    SkipSpace(jp);
    int n = (int)strlen(word);
    if (jp->end - jp->p < n || !StrEq(Str(jp->p, n), Str(word, n))) {
        return false;
    }
    jp->p += n;
    return true;
}

// A string, with its escapes undone. \u is taken as UTF-8, which is what the
// rest of the port is written in.
static bool ParseString(JsonParser* jp, Str* out) {
    if (!Eat(jp, '"')) {
        return false;
    }
    // The unescaped text is never longer than what it came from.
    int cap = (int)(jp->end - jp->p) + 1;
    char* buf = (char*)Alloc(jp->a, cap + 1);
    if (!buf) {
        return false;
    }
    int n = 0;
    while (jp->p < jp->end) {
        char c = *jp->p++;
        if (c == '"') {
            buf[n] = 0;
            *out = Str(buf, n);
            return true;
        }
        if (c != '\\') {
            buf[n++] = c;
            continue;
        }
        if (jp->p >= jp->end) {
            break;
        }
        char e = *jp->p++;
        switch (e) {
            case 'n':
                buf[n++] = '\n';
                break;
            case 't':
                buf[n++] = '\t';
                break;
            case 'r':
                buf[n++] = '\r';
                break;
            case 'b':
                buf[n++] = '\b';
                break;
            case 'f':
                buf[n++] = '\f';
                break;
            case 'u': {
                if (jp->end - jp->p < 4) {
                    return false;
                }
                unsigned cp = 0;
                for (int i = 0; i < 4; i++) {
                    int v = HexDigitValue(*jp->p++);
                    if (v < 0) {
                        return false;
                    }
                    cp = cp * 16 + (unsigned)v;
                }
                // Four hex digits: at most U+FFFF, three bytes.
                n += Utf8Encode(buf + n, cp);
                break;
            }
            default:
                // \" \\ \/ and anything else stand for themselves.
                buf[n++] = e;
                break;
        }
    }
    return false;
}

static JsonValue* ParseValue(JsonParser* jp);

static JsonValue* NewValue(JsonParser* jp, JsonKind kind) {
    auto* v = ArenaNew<JsonValue>(jp->a);
    if (v) {
        v->kind = kind;
    }
    return v;
}

static JsonValue* ParseObject(JsonParser* jp) {
    JsonValue* obj = NewValue(jp, JsonKind::Object);
    if (!obj) {
        return nullptr;
    }
    SkipSpace(jp);
    if (Eat(jp, '}')) {
        return obj;
    }
    JsonValue* last = nullptr;
    for (;;) {
        Str key = {};
        if (!ParseString(jp, &key)) {
            jp->bad = true;
            return nullptr;
        }
        if (!Eat(jp, ':')) {
            jp->bad = true;
            return nullptr;
        }
        JsonValue* child = ParseValue(jp);
        if (!child) {
            jp->bad = true;
            return nullptr;
        }
        child->key = key;
        if (last) {
            last->next = child;
        } else {
            obj->first = child;
        }
        last = child;
        if (Eat(jp, ',')) {
            continue;
        }
        if (Eat(jp, '}')) {
            return obj;
        }
        jp->bad = true;
        return nullptr;
    }
}

static JsonValue* ParseArray(JsonParser* jp) {
    JsonValue* arr = NewValue(jp, JsonKind::Array);
    if (!arr) {
        return nullptr;
    }
    SkipSpace(jp);
    if (Eat(jp, ']')) {
        return arr;
    }
    JsonValue* last = nullptr;
    for (;;) {
        JsonValue* child = ParseValue(jp);
        if (!child) {
            jp->bad = true;
            return nullptr;
        }
        if (last) {
            last->next = child;
        } else {
            arr->first = child;
        }
        last = child;
        if (Eat(jp, ',')) {
            continue;
        }
        if (Eat(jp, ']')) {
            return arr;
        }
        jp->bad = true;
        return nullptr;
    }
}

static JsonValue* ParseValue(JsonParser* jp) {
    SkipSpace(jp);
    if (jp->p >= jp->end) {
        jp->bad = true;
        return nullptr;
    }
    char c = *jp->p;
    if (c == '{') {
        jp->p++;
        return ParseObject(jp);
    }
    if (c == '[') {
        jp->p++;
        return ParseArray(jp);
    }
    if (c == '"') {
        Str s = {};
        if (!ParseString(jp, &s)) {
            jp->bad = true;
            return nullptr;
        }
        JsonValue* v = NewValue(jp, JsonKind::String);
        if (v) {
            v->str = s;
        }
        return v;
    }
    if (Literal(jp, "true")) {
        JsonValue* v = NewValue(jp, JsonKind::Bool);
        if (v) {
            v->b = true;
        }
        return v;
    }
    if (Literal(jp, "false")) {
        return NewValue(jp, JsonKind::Bool);
    }
    if (Literal(jp, "null")) {
        return NewValue(jp, JsonKind::Null);
    }
    // A number. strtod takes whatever JSON allows, but it reads to a NUL, so
    // it is given a copy of what could still be part of one.
    char buf[64];
    StrCopyCapped(buf, (int)sizeof(buf), Str(jp->p, (int)(jp->end - jp->p)));
    char* stop = nullptr;
    double d = strtod(buf, &stop);
    if (!stop || stop == buf) {
        jp->bad = true;
        return nullptr;
    }
    jp->p += stop - buf;
    JsonValue* v = NewValue(jp, JsonKind::Number);
    if (v) {
        v->num = d;
    }
    return v;
}

JsonValue* JsonParse(Arena* a, Str text, bool requireComplete) {
    if (!a || !text.s || len(text) <= 0) {
        return nullptr;
    }
    JsonParser jp;
    jp.a = a;
    jp.p = text.s;
    jp.end = text.s + len(text);
    JsonValue* v = ParseValue(&jp);
    if (requireComplete) SkipSpace(&jp);
    if (jp.bad || (requireComplete && jp.p != jp.end)) {
        return nullptr;
    }
    return v;
}

const JsonValue* JsonGet(const JsonValue* v, const char* key) {
    if (!v || v->kind != JsonKind::Object || !key) {
        return nullptr;
    }
    for (const JsonValue* c = v->first; c; c = c->next) {
        if (c->key.s && base::StrEqI(c->key, key)) {
            return c;
        }
    }
    return nullptr;
}

const JsonValue* JsonAt(const JsonValue* v, int index) {
    if (!v || index < 0) {
        return nullptr;
    }
    int i = 0;
    for (const JsonValue* c = v->first; c; c = c->next) {
        if (i == index) {
            return c;
        }
        i++;
    }
    return nullptr;
}

int JsonLen(const JsonValue* v) {
    int n = 0;
    if (!v) {
        return 0;
    }
    for (const JsonValue* c = v->first; c; c = c->next) {
        n++;
    }
    return n;
}

double JsonNumber(const JsonValue* v, double fallback) {
    return v && v->kind == JsonKind::Number ? v->num : fallback;
}

bool JsonBool(const JsonValue* v, bool fallback) {
    return v && v->kind == JsonKind::Bool ? v->b : fallback;
}

Str JsonString(const JsonValue* v, Str fallback) {
    return v && v->kind == JsonKind::String ? v->str : fallback;
}

// ─── the writer ──────────────────────────────────────────────────────────

static int64_t WriteJsonString(StrBuilder* out, Str value) {
    static constexpr char hex[] = "0123456789abcdef";
    int64_t bytes = (int64_t)len(value) + 2;
    int start = 0;
    if (out) out->AppendChar('"');
    for (int i = 0; i < len(value); i++) {
        uint8_t c = (uint8_t)value.s[i];
        if (c >= 0x20 && c != '"' && c != '\\') continue;
        char escape[] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15]};
        int count = 2;
        switch (c) {
            case '"':
                escape[1] = '"';
                break;
            case '\\':
                escape[1] = '\\';
                break;
            case '\b':
                escape[1] = 'b';
                break;
            case '\f':
                escape[1] = 'f';
                break;
            case '\n':
                escape[1] = 'n';
                break;
            case '\r':
                escape[1] = 'r';
                break;
            case '\t':
                escape[1] = 't';
                break;
            default:
                count = 6;
                break;
        }
        bytes += count - 1;
        if (out) {
            out->Append(Str(value.s + start, i - start));
            out->Append(Str(escape, count));
        }
        start = i + 1;
    }
    if (out) {
        if (start < len(value)) {
            out->Append(Str(value.s + start, len(value) - start));
        }
        out->AppendChar('"');
    }
    return bytes;
}

int64_t JsonStringEncodedSize(Str value) {
    return WriteJsonString(nullptr, value);
}

// The comma before anything but the first thing at this depth, and the key
// when there is one.
static void Prefix(JsonWriter* w, Str key) {
    if (!w->out) {
        return;
    }
    if (w->depth >= 0 && w->depth < 32 && w->wrote[w->depth]) {
        w->out->AppendChar(',');
    }
    if (w->depth >= 0 && w->depth < 32) {
        w->wrote[w->depth] = true;
    }
    if (!key.s) {
        return;
    }
    WriteJsonString(w->out, key);
    w->out->AppendChar(':');
}

static void Prefix(JsonWriter* w, const char* key) {
    Prefix(w, Str(key));
}

static void Push(JsonWriter* w) {
    w->depth++;
    if (w->depth < 32) {
        w->wrote[w->depth] = false;
    }
}

static void Pop(JsonWriter* w) {
    if (w->depth > 0) {
        w->depth--;
    }
}

void JsonWriter::BeginObject(const char* key) {
    Prefix(this, key);
    if (out) {
        out->AppendChar('{');
    }
    Push(this);
}
void JsonWriter::EndObject() {
    Pop(this);
    if (out) {
        out->AppendChar('}');
    }
}
void JsonWriter::BeginArray(const char* key) {
    Prefix(this, key);
    if (out) {
        out->AppendChar('[');
    }
    Push(this);
}
void JsonWriter::EndArray() {
    Pop(this);
    if (out) {
        out->AppendChar(']');
    }
}
void JsonWriter::Number(const char* key, double v) {
    Prefix(this, key);
    if (!out) {
        return;
    }
    // A whole number is written without a fractional part, the way serde
    // writes an integer; anything else keeps enough digits to come back.
    if (v == (double)(long long)v) {
        out->Append(fmt("%lld", (long long)v));
    } else {
        out->Append(fmt("%.6g", v));
    }
}
void JsonWriter::Bool(const char* key, bool v) {
    Prefix(this, key);
    if (out) {
        out->Append(v ? StrL("true") : StrL("false"));
    }
}
void JsonWriter::String(const char* key, Str v) {
    String(Str(key), v);
}

void JsonWriter::String(Str key, Str v) {
    Prefix(this, key);
    if (out) WriteJsonString(out, v);
}
void JsonWriter::Null(const char* key) {
    Prefix(this, key);
    if (out) {
        out->Append(StrL("null"));
    }
}

void JsonWriter::Raw(const char* key, Str json) {
    Prefix(this, key);
    if (out) out->Append(json);
}

void JsonWriter::Value(const char* key, const JsonValue* value) {
    if (!value) {
        Null(key);
        return;
    }
    switch (value->kind) {
        case JsonKind::Null:
            Null(key);
            break;
        case JsonKind::Bool:
            Bool(key, value->b);
            break;
        case JsonKind::Number:
            Number(key, value->num);
            break;
        case JsonKind::String:
            String(key, value->str);
            break;
        case JsonKind::Array:
            BeginArray(key);
            for (const JsonValue* child = value->first; child;
                 child = child->next)
                Value(nullptr, child);
            EndArray();
            break;
        case JsonKind::Object:
            BeginObject(key);
            for (const JsonValue* child = value->first; child;
                 child = child->next) {
                Value(child->key ? child->key.s : nullptr, child);
            }
            EndObject();
            break;
    }
}

} // namespace gpui
