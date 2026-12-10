/* The portable half of the network: what a URL is, and the table that lets a
   paint ask for one without waiting for it.

   Hosted platforms adapt their blocking client through the executor. The
   browser starts fetch() directly and reports through the same callback. */

#include "sys/http.h"
#include "sys/executor.h"

namespace gpui {

bool HttpSend(const HttpReq& req, HttpRsp* out) {
    return HttpSendPlatform(req, out);
}

bool HttpGet(Str url, HttpRsp* out) {
    HttpReq req;
    req.url = url;
    return HttpSend(req, out);
}

bool HttpGetNoRedirect(Str url, HttpRsp* out) {
    HttpReq req;
    req.url = url;
    req.noRedirect = true;
    return HttpSend(req, out);
}

void HttpTrimMediaType(Str* s) {
    for (int i = 0; i < len(s); i++) {
        char c = s->s[i];
        if (c == ';' || c == ' ') {
            s->len = i;
            break;
        }
        if (c >= 'A' && c <= 'Z') {
            s->s[i] = (char)(c - 'A' + 'a');
        }
    }
}

void HttpRspFree(HttpRsp* r) {
    if (!r) {
        return;
    }
    VecReset(r->body);
    if (r->contentType.s) {
        StrFree(r->contentType);
        r->contentType = {};
    }
    StrFree(r->redirectUrl);
    r->redirectUrl = {};
    StrFree(r->headers);
    r->headers = {};
    StrFree(r->error);
    r->error = {};
    r->status = 0;
}

Str HttpRspHeader(const HttpRsp& r, Str name) {
    Str all = r.headers;
    for (int at = 0; at < len(all);) {
        int end = at;
        while (end < len(all) && all.s[end] != '\n') {
            end++;
        }
        int colon = at;
        while (colon < end && all.s[colon] != ':') {
            colon++;
        }
        if (colon < end && base::StrEqI(Str(all.s + at, colon - at), name)) {
            return StrTrimAscii(Str(all.s + colon + 1, end - colon - 1));
        }
        at = end + 1;
    }
    return {};
}

Str HttpHeadersFromRaw(Str raw) {
    StrBuilder out;
    for (int at = 0; at < len(raw);) {
        int end = at;
        while (end < len(raw) && raw.s[end] != '\n') {
            end++;
        }
        Str line = StrTrimAscii(Str(raw.s + at, end - at));
        at = end + 1;
        // A status line opens the next answer of a followed redirect.
        if (base::StrStartsWithI(line, "HTTP/")) {
            out.Reset();
            continue;
        }
        int colon = 0;
        while (colon < len(line) && line.s[colon] != ':') {
            colon++;
        }
        if (colon <= 0 || colon >= len(line)) {
            continue;
        }
        out.Append(StrTrimAscii(Str(line.s, colon)));
        out.Append(StrL(": "));
        out.Append(
            StrTrimAscii(Str(line.s + colon + 1, len(line) - colon - 1)));
        out.AppendChar('\n');
    }
    return out.TakeStr();
}

int HttpWaitMs(const HttpReq& req) {
    return req.waitMs < 0 ? 0 : req.waitMs > 0 ? req.waitMs : kHttpTimeoutMs;
}

bool HttpTruncatesErrorBody(const HttpReq& req, int status) {
    return req.errorBodyBytes > 0 && (status < 200 || status >= 300);
}

int HttpResponseBodyLimit(const HttpReq& req, int status) {
    if (HttpTruncatesErrorBody(req, status)) return req.errorBodyBytes;
    return req.maxBodyBytes > 0 ? req.maxBodyBytes : kHttpMaxBody;
}

bool HttpDeclaredBodyTooLarge(const HttpReq& req, int status, Str value) {
    if (req.maxBodyBytes <= 0 || status < 200 || status >= 300) return false;
    value = StrTrimAscii(value);
    uint64_t count = 0;
    for (int i = 0; i < len(value); i++) {
        unsigned digit = (unsigned)(value.s[i] - '0');
        if (digit > 9) return false;
        // Saturate without overflowing, while still validating every digit.
        if (count <= (uint64_t)req.maxBodyBytes) count = count * 10 + digit;
    }
    return count > (uint64_t)req.maxBodyBytes;
}

HttpBodyProgress HttpAppendBufferedBody(const HttpReq& req, int status,
                                        Vec<uint8_t>* body, const void* bytes,
                                        int count) {
    int room = HttpResponseBodyLimit(req, status) - len(*body);
    bool truncate = HttpTruncatesErrorBody(req, status);
    if (count > room && !truncate) return HttpBodyProgress::Refused;
    int take = std::min(count, room);
    if (take > 0) {
        uint8_t* dst = VecAppendBlanks(*body, take);
        if (!dst) return HttpBodyProgress::Refused;
        memcpy(dst, bytes, (size_t)take);
    }
    return truncate && count >= room ? HttpBodyProgress::Complete
                                     : HttpBodyProgress::More;
}

bool HttpUrlIsRemote(Str url) {
    if (!url.s || len(url) <= 0) {
        return false;
    }
    return base::StrStartsWithI(url, "http://") ||
           base::StrStartsWithI(url, "https://");
}

// ─── one request without waiting ─────────────────────────────────────────

void HttpAsyncJobFree(HttpAsyncJob* job) {
    if (!job) {
        return;
    }
    StrFree(job->url);
    StrFree(job->method);
    StrFree(job->body);
    for (int i = 0; i < len(job->headers); i++) {
        StrFree(job->headers[i].name);
        StrFree(job->headers[i].value);
    }
    VecReset(job->headers);
    HttpRspFree(&job->response);
    delete job;
}

static HttpAsyncJob* HttpAsyncJobNew(const HttpReq& req,
                                     Func1<HttpAsyncResult> done) {
    HttpAsyncJob* job = new HttpAsyncJob();
    job->url = StrDup(req.url);
    job->method = StrDup(req.method);
    job->body = StrDup(req.body);
    bool ok = (job->url.s || len(req.url) == 0) &&
              (job->method.s || len(req.method) == 0) &&
              (job->body.s || len(req.body) == 0);
    for (int i = 0; i < req.nHeaders && ok; i++) {
        HttpHeader header;
        header.name = StrDup(req.headers[i].name);
        header.value = StrDup(req.headers[i].value);
        if ((!header.name.s && len(req.headers[i].name) != 0) ||
            (!header.value.s && len(req.headers[i].value) != 0) ||
            !VecAppend(job->headers, header)) {
            StrFree(header.name);
            StrFree(header.value);
            ok = false;
        }
    }
    if (!ok) {
        HttpAsyncJobFree(job);
        return nullptr;
    }
    job->req = req;
    job->req.url = job->url;
    job->req.method = job->method;
    job->req.headers = len(job->headers) ? job->headers.els : nullptr;
    job->req.nHeaders = len(job->headers);
    job->req.body = job->body;
    job->done = done;
    return job;
}

static void HttpAsyncWork(HttpAsyncJob* job) {
    job->ok = HttpSend(job->req, &job->response);
}

static void HttpAsyncDone(HttpAsyncJob* job) {
    HttpAsyncResult result = {job->ok, &job->response};
    job->done.Call(result);
    HttpAsyncJobFree(job);
}

bool HttpAsyncLaunchHosted(HttpAsyncJob* job) {
    return ExecSpawn(MkFunc0(HttpAsyncWork, job), MkFunc0(HttpAsyncDone, job));
}

bool HttpSendAsync(const HttpReq& req, Func1<HttpAsyncResult> done) {
    if (!done.IsValid()) {
        return false;
    }
    if (req.readBody || req.onBody) {
        return false;
    }
    HttpAsyncJob* job = HttpAsyncJobNew(req, done);
    if (!job) {
        return false;
    }
    if (!HttpAsyncLaunch(job)) {
        HttpAsyncJobFree(job);
        return false;
    }
    return true;
}

// ─── the table ────────────────────────────────────────────────────────────
//
// A document holds a handful of pictures, so this is a handful of slots and
// no more. A slot the worker still owns is never reused; everything else is
// fair game, oldest first, and evicting one drops the bytes it held.

struct FetchJob {
    int slot = 0;
    Func0 done = {};
    Str url = {};
};

struct FetchSlot {
    Str url = {}; // owned; stable for as long as the slot is Pending
    FetchState state = FetchState::None;
    uint8_t* body = nullptr; // owned
    int len = 0;
    FetchJob* job = nullptr;
    TaskId task = 0;
    bool discard = false;
    // Moves on every SlotDrop, so a fetch that started on this slot can tell
    // whether the slot it comes back to is still its own rather than a
    // successor's that happens to hold a job at the same address.
    uint32_t gen = 0;
};

constexpr int kFetchSlots = 24;
// Enough that a page of pictures arrives together, few enough that a document
// pointing at a hundred URLs does not open a hundred connections.
constexpr int kMaxConcurrent = 4;

static FetchSlot gFetch[kFetchSlots];
static Mutex gProxyLock;
static Str gProxy;
static Str gProxyDirect;

void HttpSetProxy(Str proxy, Str direct) {
    gProxyLock.Lock();
    StrFree(gProxy);
    gProxy = StrDup(StrTrim(proxy));
    StrFree(gProxyDirect);
    gProxyDirect = StrDup(StrTrim(direct));
    gProxyLock.Unlock();
}

Str HttpProxyDirectDup() {
    gProxyLock.Lock();
    Str copy = StrDup(gProxyDirect);
    gProxyLock.Unlock();
    return copy;
}

Str HttpProxyDup() {
    gProxyLock.Lock();
    Str copy = StrDup(gProxy);
    gProxyLock.Unlock();
    return copy;
}

static Mutex gFetchLock;
static int gFetchPending = 0;
static int gFetchNext = 0;
static bool gHttpEnabled = true;
// Read on the main thread when a fetch is started and run on the main thread
// when it lands, so it needs no lock of its own.
static Func0 gOnFetchDone;

void HttpSetOnFetchDone(Func0 f) {
    gOnFetchDone = f;
}

void HttpSetEnabled(bool on) {
    gFetchLock.Lock();
    gHttpEnabled = on;
    gFetchLock.Unlock();
}

bool HttpEnabled() {
    gFetchLock.Lock();
    bool on = gHttpEnabled;
    gFetchLock.Unlock();
    return on;
}

int HttpFetchPending() {
    gFetchLock.Lock();
    int n = gFetchPending;
    gFetchLock.Unlock();
    return n;
}

static void SlotDrop(FetchSlot* s) {
    if (s->body) {
        Free(nullptr, s->body);
        s->body = nullptr;
    }
    s->len = 0;
    if (s->url.s) {
        StrFree(s->url);
        s->url = {};
    }
    s->job = nullptr;
    s->task = 0;
    s->discard = false;
    s->state = FetchState::None;
    s->gen++;
}

// A fetch has its answer: a 2xx body moves into the job's slot, anything else
// marks it Failed, and a slot discarded meanwhile is dropped. The slot index
// is still ours: eviction skips Pending. Answers whether it was discarded.
static bool FetchLand(FetchJob* job, bool ok, HttpRsp* response) {
    bool got = ok && response && response->status >= 200 &&
               response->status < 300 && len(response->body) > 0;

    gFetchLock.Lock();
    FetchSlot* s = &gFetch[job->slot];
    bool discard = s->discard;
    if (discard) {
        SlotDrop(s);
    } else if (got) {
        // The body moves rather than copies: Vec's assignment is a deep copy
        // and this is the one place that would rather not pay for it.
        s->body = response->body.els;
        s->len = len(response->body);
        response->body.els = nullptr;
        response->body.len = 0;
        response->body.cap = 0;
        s->state = FetchState::Done;
    } else {
        s->state = FetchState::Failed;
    }
    s->job = nullptr;
    s->task = 0;
    gFetchPending--;
    gFetchLock.Unlock();
    return discard;
}

// Runs on the browser thread after fetch() has landed.
static void FetchDone(FetchJob* job, HttpAsyncResult result) {
    bool discard = FetchLand(job, result.ok, result.response);
    Func0 done = job->done;
    StrFree(job->url);
    Free(nullptr, job);
    if (!discard) {
        done.Call();
    }
}

// Hosted clients block, so their established image path owns and updates the
// slot on a pool thread. In particular, it does not leave a main-thread
// callback holding heap state when ExecShutdown deliberately drops late
// completions.
static HttpReq ImageFetchRequest(Str url) {
    // Official GPUI 0.3.0's ImageAssetLoader bounds downloaded image bytes.
    HttpReq req;
    req.url = url;
    req.totalTimeoutMs = 60000;
    req.maxBodyBytes = 32 * 1024 * 1024;
    req.errorBodyBytes = 1024;
    return req;
}

static void FetchWorker(FetchJob* job) {
    HttpRsp response;
    bool ok = HttpSend(ImageFetchRequest(job->url), &response);
    bool discard = FetchLand(job, ok, &response);
    Func0 done = job->done;
    HttpRspFree(&response);
    StrFree(job->url);
    Free(nullptr, job);
    if (!discard) {
        ExecPost(done);
    }
}

// The lock is held. Null when every slot is either Pending or the table is
// full of them.
static FetchSlot* SlotFree() {
    for (int i = 0; i < kFetchSlots; i++) {
        int ix = (gFetchNext + i) % kFetchSlots;
        FetchSlot* s = &gFetch[ix];
        if (s->state == FetchState::Pending) {
            continue;
        }
        gFetchNext = (ix + 1) % kFetchSlots;
        SlotDrop(s);
        return s;
    }
    return nullptr;
}

FetchState HttpFetch(Str url, const uint8_t** bytes, int* len) {
    if (bytes) {
        *bytes = nullptr;
    }
    if (len) {
        *len = 0;
    }
    if (!HttpUrlIsRemote(url)) {
        return FetchState::Failed;
    }

    gFetchLock.Lock();
    for (int i = 0; i < kFetchSlots; i++) {
        FetchSlot* s = &gFetch[i];
        if (s->state == FetchState::None || !base::StrEq(s->url, url)) {
            continue;
        }
        if (s->discard) {
            // Still Pending, but HttpFetchClear has disowned it: its answer
            // will be dropped and nobody told of it. To the caller the URL is
            // unknown, so a fresh fetch starts in another slot.
            continue;
        }
        FetchState st = s->state;
        if (st == FetchState::Done) {
            if (bytes) {
                *bytes = s->body;
            }
            if (len) {
                *len = s->len;
            }
        }
        gFetchLock.Unlock();
        return st;
    }
    // Nothing knows this URL. Start it, unless we are already busy or the
    // application has said not to — either way the caller asks again.
    if (!gHttpEnabled || gFetchPending >= kMaxConcurrent) {
        gFetchLock.Unlock();
        return FetchState::None;
    }
    FetchSlot* s = SlotFree();
    if (!s) {
        gFetchLock.Unlock();
        return FetchState::None;
    }
    FetchJob* job = AllocArray<FetchJob>(1);
    if (!job) {
        gFetchLock.Unlock();
        return FetchState::None;
    }
    s->url = StrDup(url);
    s->state = FetchState::Pending;
    s->job = job;
    uint32_t gen = s->gen;
    job->slot = (int)(s - gFetch);
    job->done = gOnFetchDone;
    job->url = StrDup(url);
    gFetchPending++;
    gFetchLock.Unlock();

    bool started = false;
    TaskId task = 0;
    if (base::PlatAsyncIo()) {
        started =
            HttpSendAsync(ImageFetchRequest(url), MkFunc1(FetchDone, job));
    } else {
        task = job->url.s ? ExecSpawn(MkFunc0(FetchWorker, job)) : 0;
        started = task != 0;
    }
    if (!started) {
        gFetchLock.Lock();
        gFetchPending--;
        SlotDrop(s);
        gFetchLock.Unlock();
        StrFree(job->url);
        Free(nullptr, job);
        return FetchState::None;
    }
    if (!base::PlatAsyncIo()) {
        gFetchLock.Lock();
        // A very small response may have completed before ExecSpawn
        // returned, and the slot may already be someone else's: the
        // generation says whether it is still this fetch's.
        if (s->gen == gen && s->state == FetchState::Pending) {
            s->task = task;
        }
        gFetchLock.Unlock();
    }
    return FetchState::Pending;
}

void HttpFetchClear() {
    FetchJob* cancelled[kFetchSlots] = {};
    int cancelledN = 0;
    gFetchLock.Lock();
    for (int i = 0; i < kFetchSlots; i++) {
        FetchSlot* s = &gFetch[i];
        if (s->state != FetchState::Pending) {
            SlotDrop(s);
            continue;
        }
        s->discard = true;
        if (!base::PlatAsyncIo() && s->task && ExecCancel(s->task)) {
            cancelled[cancelledN++] = s->job;
            gFetchPending--;
            SlotDrop(s);
        }
    }
    gFetchNext = 0;
    gFetchLock.Unlock();
    for (int i = 0; i < cancelledN; i++) {
        FetchJob* job = cancelled[i];
        StrFree(job->url);
        Free(nullptr, job);
    }
}

void HttpFetchDrop(Str url) {
    gFetchLock.Lock();
    for (int i = 0; i < kFetchSlots; i++) {
        FetchSlot* s = &gFetch[i];
        if (s->state != FetchState::None && s->state != FetchState::Pending &&
            base::StrEq(s->url, url)) {
            SlotDrop(s);
            break;
        }
    }
    gFetchLock.Unlock();
}

} // namespace gpui
