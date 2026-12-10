#ifndef GPUI_SYS_HTTP_H_
#define GPUI_SYS_HTTP_H_
/* One request, and the OS's own library to make it with.

   This is the whole of the network in this tree: send one http(s) request and
   read its answer. A method, request headers and a request body are carried,
   because `crates/shell`'s `fetch` carries them and an OAuth form exchange or
   an authenticated read is the ordinary shape of what a script does. The
   answer carries its headers, because for some requests they are the answer:
   a HEAD has nothing else, and an object store keeps an object's metadata
   there. What is
   still not here: cookies, a session, a connection kept alive, a socket, a
   TLS stack of ours. The image path follows redirects through the platform
   client; the shell path exposes each redirect so its capability policy can
   approve the target first.

   Each platform brings its own, so there is no library to vendor and no TLS
   stack to carry: WinHTTP on Windows, NSURLSession on macOS, libcurl on
   Linux, which is the same place X11, cairo and Pango come from.

   `HttpSend` and `HttpGet` block, so nothing on the UI thread may call them.
   `HttpSendAsync` adapts those clients through the executor and is the native
   shape of browser fetch(). `HttpFetch` uses the browser seam on wasm and the
   established worker path on hosted targets, so a paint asks every frame and
   never waits. */

#include "base.h"

namespace gpui {

// ─── the blocking client ──────────────────────────────────────────────────

struct HttpRsp {
    // The status line's code, or 0 when the request never got one — no DNS,
    // no route, no TLS.
    int status = 0;
    Vec<uint8_t> body;
    // What the server called it, lowercased and without its parameters
    // ("image/png"). Owned; empty when the server said nothing.
    Str contentType;
    // With HttpGetNoRedirect, the absolute target named by a 3xx Location
    // header. Owned and empty for every other response.
    Str redirectUrl;
    // The headers of the answer, one "Name: value\n" line each. When
    // redirects were followed these are the last answer's. Names keep the
    // spelling the client reports, which on macOS and in the browser is not
    // always the server's, so look one up with HttpRspHeader rather than by
    // comparing text. A header sent twice is two lines where the client says
    // so (WinHTTP, libcurl) and one joined with ", " where it does not. The
    // browser shows only what CORS lets a page read. Owned; empty when the
    // client reported none.
    Str headers;
    // Why there is no answer, as the client words it (WinHTTP's message for
    // its error, libcurl's, NSError's): no DNS, refused, timed out, a
    // certificate refused, the proxy not answering. Owned; empty when there
    // was an answer or the client said nothing.
    Str error;
};

void HttpRspFree(HttpRsp* r);

// The value of the first header called `name`, compared without case: a view
// into `r.headers`, empty when there is no such header.
Str HttpRspHeader(const HttpRsp& r, Str name);

// What `HttpRsp::headers` holds, made from the header block a client hands
// over: lines ended by CRLF or LF, possibly several answers when redirects
// were followed, each starting with its status line. Only the last answer's
// headers are kept. Owned by the caller. The platform files use it; it is
// here so a test can.
Str HttpHeadersFromRaw(Str raw);

// One request header. Both halves are borrowed for the length of the call:
// the request is sent before `HttpSend` returns, so nothing here is copied.
struct HttpHeader {
    Str name;
    Str value;
};

// The next piece of a streamed request body, written into `buf`: how many
// bytes, or a negative number to give the request up. It is asked until it
// has handed over `HttpReq::bodyLen` bytes and must not come up short.
using HttpReadBodyFn = int (*)(void* ctx, uint8_t* buf, int cap);
// One piece of a streamed response body, in the order it arrived. False gives
// the request up.
using HttpOnBodyFn = bool (*)(void* ctx, const uint8_t* data, int n);

// What to send. `method` empty means GET. `body` is sent as the request
// entity for any method that has one; an empty body sends none, so a GET
// carries no Content-Length it did not ask for. A HEAD is answered with
// headers and no body, and the transfer ends there.
//
// The caller has already decided that these headers may be sent — the
// platform layer sets no header of its own beyond what the client needs to
// make the connection, and rejects none.
struct HttpReq {
    Str url;
    Str method;
    const HttpHeader* headers = nullptr;
    int nHeaders = 0;
    Str body;
    // Answer a 3xx rather than following it, filling `redirectUrl` with the
    // absolute target. Shell uses this so its capability policy can approve a
    // Location before anything contacts it.
    bool noRedirect = false;

    // A request body too big to hold: `readBody` supplies `bodyLen` bytes a
    // piece at a time and `body` is ignored. The body cannot be replayed, so
    // a redirect of such a request fails rather than being followed.
    HttpReadBodyFn readBody = nullptr;
    void* readBodyCtx = nullptr;
    int64_t bodyLen = 0;
    // A response body too big to hold: the body of a 2xx answer goes to
    // `onBody` as it arrives, `HttpRsp::body` stays empty and `kHttpMaxBody`
    // does not apply. Any other status is collected into `HttpRsp::body` as
    // usual, so an error can still be read.
    HttpOnBodyFn onBody = nullptr;
    void* onBodyCtx = nullptr;
    // How long the answer may take once connected: 0 is `kHttpTimeoutMs`, a
    // negative number no limit, for a server that takes its time (a language
    // model, a voice). Connecting still gives up after `kHttpTimeoutMs`. The
    // browser keeps its own.
    int waitMs = 0;
    // Optional whole-transfer deadline and buffered response size overrides.
    // Zero retains the platform defaults. errorBodyBytes keeps only a prefix
    // of a non-success response and finishes without waiting for its tail.
    int totalTimeoutMs = 0;
    int maxBodyBytes = 0;
    int errorBodyBytes = 0;
};

// The limit `waitMs` asks for in milliseconds; 0 when there is none.
int HttpWaitMs(const HttpReq& req);

int HttpResponseBodyLimit(const HttpReq& req, int status);
bool HttpTruncatesErrorBody(const HttpReq& req, int status);
bool HttpDeclaredBodyTooLarge(const HttpReq& req, int status, Str value);

enum class HttpBodyProgress : uint8_t {
    More,
    Complete,
    Refused
};
HttpBodyProgress HttpAppendBufferedBody(const HttpReq& req, int status,
                                        Vec<uint8_t>* body, const void* bytes,
                                        int count);

// Answers true when the transfer finished, whatever the status: `status` and
// `body` are then the server's. False means it never got that far.
//
// A response body over `kHttpMaxBody` is refused rather than truncated, and
// the whole thing gives up after `kHttpTimeoutMs`. With `readBody` or
// `onBody` set that is a limit on how long the transfer may stall, not on how
// long it may take. Both run on the calling thread, except on macOS, where
// `onBody` runs on the session's queue while the caller waits. The browser
// has no blocking client, so there is no streaming there either.
bool HttpSend(const HttpReq& req, HttpRsp* out);

// The blocking client HttpSend calls: http_win.cpp (WinHTTP), http_mac.cpp
// (NSURLSession), http_linux.cpp (libcurl) and http_wasm.cpp. iOS and
// Android have none in this library; the host adapter defines it, as it
// supplies drawing and windows, or linking the app fails here.
bool HttpSendPlatform(const HttpReq& req, HttpRsp* out);

// The proxy every later HttpSend goes through. Empty: the platform's default,
// as before (on Windows the machine's WinHTTP proxy). "system": the user's
// own proxy settings (on Windows the ones of Internet Options, which is what
// a proxy tool sets). "direct": none. Anything else is the proxy itself,
// "host:port" or "http://host:port". Windows and Linux; elsewhere the system
// decides. Any thread.
//
// `direct` names hosts that are reached without a proxy that was given by
// name, separated by commas, semicolons or spaces ("example.com *.cn"); this
// machine is always among them.
void HttpSetProxy(Str proxy, Str direct = {});
// What HttpSetProxy last set, copied; the caller frees them.
Str HttpProxyDup();
Str HttpProxyDirectDup();

// The two GETs the image path is written against, in terms of the above.
bool HttpGet(Str url, HttpRsp* out);
bool HttpGetNoRedirect(Str url, HttpRsp* out);

// A Content-Type header cut down to its media type, for each platform's
// client: "image/png; charset=..." -> "image/png", lowercased where it
// stands.
void HttpTrimMediaType(Str* s);

// Big enough for any picture a document sensibly holds, small enough that a
// URL pointing at a disk image cannot take the process down with it.
constexpr int kHttpMaxBody = 16 * 1024 * 1024;
constexpr int kHttpTimeoutMs = 15000;

// Whether `url` is one this can even try: http:// or https://, and nothing
// else. Every other scheme — data:, file:, ftp: — belongs to someone else.
bool HttpUrlIsRemote(Str url);

// ─── one request without waiting ─────────────────────────────────────────

struct HttpAsyncResult {
    bool ok = false;
    // Borrowed for the callback. A receiver that needs the fields afterwards
    // moves or copies them before returning.
    HttpRsp* response = nullptr;
};

// Copies `req` before returning and calls `done` on the main thread after the
// response lands. Hosted targets run HttpSend on the executor; wasm uses the
// browser's asynchronous fetch(). False means the request could not be copied
// or started and no callback will arrive. A request with `readBody` or
// `onBody` is refused: those are for a caller that waits.
bool HttpSendAsync(const HttpReq& req, Func1<HttpAsyncResult> done);

// Owns the request fields until the callback. Hosted targets and wasm both
// copy them; the platform file is what starts the transfer.
struct HttpAsyncJob {
    HttpReq req;
    Str url;
    Str method;
    Str body;
    Vec<HttpHeader> headers;
    HttpRsp response;
    Func1<HttpAsyncResult> done;
    bool ok = false;
};

void HttpAsyncJobFree(HttpAsyncJob* job);
// Executor path. http_{win,mem_posix}.cpp call it; wasm does not.
bool HttpAsyncLaunchHosted(HttpAsyncJob* job);
// The platform start. wasm is the only caller of the browser fetch.
bool HttpAsyncLaunch(HttpAsyncJob* job);

// ─── fetching without waiting ─────────────────────────────────────────────

enum class FetchState : uint8_t {
    // Nothing has been asked for this URL, or the table has forgotten it.
    None = 0,
    // An asynchronous transfer has it.
    Pending,
    // The bytes are here.
    Done,
    // It will not arrive: the transfer failed, or the status was not 2xx.
    Failed
};

// What the table holds for `url`, starting the fetch if it holds nothing.
// Pending on the first call and for as long as the transfer runs; Done with
// `*bytes` / `*len` pointing at the body, which belongs to the table and
// lives until the entry is evicted or the table is cleared.
//
// This is meant to be called from a paint: it never blocks, and the answer
// changing from Pending to Done is what a repaint is for.
FetchState HttpFetch(Str url, const uint8_t** bytes, int* len);

// How many fetches are running.
int HttpFetchPending();

// What to call on the main thread once a fetch has landed, whether it
// arrived or failed. The window installs a repaint here: a picture that was
// not ready when the frame was drawn is a reason to draw another one, and
// this is what says when. Without it a fetch still completes and the table
// still answers Done — nothing would think to look.
void HttpSetOnFetchDone(Func0 f);

// Forget every fetched body. Queued requests are canceled; a request already
// inside the OS client discards and frees its result when it returns. AppFree
// calls this before stopping the executor.
void HttpFetchClear();

// Release the downloaded body for a specific URL once it has been decoded.
void HttpFetchDrop(Str url);

// Whether fetching is allowed at all. On by default; the tests turn it off so
// a suite never touches the network.
void HttpSetEnabled(bool on);
bool HttpEnabled();

} // namespace gpui
#endif // GPUI_SYS_HTTP_H_
