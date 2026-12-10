/* WinHTTP: the GET the fetch table makes off the main thread.

   WinHTTP rather than WinINet because this runs off the UI thread and wants
   no per-user cache and no dial-up prompt, and rather than sockets because
   the TLS is the point — the system's, with the system's root store. */

#include "sys/http.h"

#include <winhttp.h>

extern "C" HRESULT WINAPI UrlCombineW(PCWSTR, PCWSTR, PWSTR, DWORD*, DWORD);

namespace gpui {

// One WinHTTP handle, closed however the function below leaves. There is no
// exception here to unwind; this is only so that the several early returns do
// not each have to remember three closes.
struct WinHttpHandle {
    HINTERNET h = nullptr;
    ~WinHttpHandle() {
        if (h) {
            WinHttpCloseHandle(h);
        }
    }
};

// UTF-8 to UTF-16, into a buffer the caller frees with Free.
static wchar_t* ToWide(Str s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.s, len(s), nullptr, 0);
    wchar_t* w = AllocArray<wchar_t>(n + 1);
    if (!w) {
        return nullptr;
    }
    if (n > 0) {
        MultiByteToWideChar(CP_UTF8, 0, s.s, len(s), w, n);
    }
    w[n] = 0;
    return w;
}

static Str FromWide(const wchar_t* w) {
    if (!w) {
        return {};
    }
    int n =
        WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) {
        return {};
    }
    char* s = AllocArray<char>(n);
    if (!s) {
        return {};
    }
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, nullptr, nullptr);
    return Str(s, n - 1);
}

// Everything after the handles are open. Split out so the closes above it
// happen once rather than at each of the ways this can stop.
static void ReadRedirect(HINTERNET req, const wchar_t* base, HttpRsp* out) {
    DWORD size = 0;
    WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION,
                        WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &size,
                        WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size < sizeof(wchar_t))
        return;
    wchar_t* location = (wchar_t*)Alloc(nullptr, (int)size);
    if (!location) return;
    if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION,
                             WINHTTP_HEADER_NAME_BY_INDEX, location, &size,
                             WINHTTP_NO_HEADER_INDEX)) {
        Free(nullptr, location);
        return;
    }
    DWORD combinedLen = 32768;
    wchar_t* combined = AllocArray<wchar_t>((int)combinedLen);
    if (combined &&
        SUCCEEDED(UrlCombineW(base, location, combined, &combinedLen, 0))) {
        out->redirectUrl = FromWide(combined);
    }
    Free(nullptr, combined);
    Free(nullptr, location);
}

// Every header of the answer, which WinHTTP hands over as one block.
static void ReadHeaders(HINTERNET req, HttpRsp* out) {
    DWORD size = 0;
    WinHttpQueryHeaders(req, WINHTTP_QUERY_RAW_HEADERS_CRLF,
                        WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &size,
                        WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size < sizeof(wchar_t))
        return;
    wchar_t* block = (wchar_t*)Alloc(nullptr, (int)size + (int)sizeof(wchar_t));
    if (!block) return;
    if (WinHttpQueryHeaders(req, WINHTTP_QUERY_RAW_HEADERS_CRLF,
                            WINHTTP_HEADER_NAME_BY_INDEX, block, &size,
                            WINHTTP_NO_HEADER_INDEX)) {
        block[size / sizeof(wchar_t)] = 0;
        Str raw = FromWide(block);
        out->headers = HttpHeadersFromRaw(raw);
        StrFree(raw);
    }
    Free(nullptr, block);
}

constexpr int kStreamBuf = 64 * 1024;

// The streamed request body, written after the headers went out.
static bool WriteBody(HINTERNET req, const HttpReq& request) {
    uint8_t* buf = AllocArray<uint8_t>(kStreamBuf);
    if (!buf) {
        return false;
    }
    bool ok = true;
    for (int64_t left = request.bodyLen; ok && left > 0;) {
        int cap = left < kStreamBuf ? (int)left : kStreamBuf;
        int n = request.readBody(request.readBodyCtx, buf, cap);
        ok = n > 0 && n <= cap;
        for (int at = 0; ok && at < n;) {
            DWORD wrote = 0;
            ok = WinHttpWriteData(req, buf + at, (DWORD)(n - at), &wrote) &&
                 wrote > 0;
            at += (int)wrote;
        }
        left -= n;
    }
    Free(nullptr, buf);
    return ok;
}

// A 2xx body handed to the caller as it arrives instead of being collected.
static bool StreamBody(HINTERNET req, const HttpReq& request) {
    uint8_t* buf = AllocArray<uint8_t>(kStreamBuf);
    if (!buf) {
        return false;
    }
    bool ok = true;
    for (;;) {
        // only what has arrived: a read of the whole buffer would wait for it
        // to fill, and a stream of small events would reach onBody when it ends
        DWORD avail = 0;
        ok = WinHttpQueryDataAvailable(req, &avail);
        if (!ok || avail == 0) {
            break;
        }
        DWORD got = 0;
        ok = WinHttpReadData(
            req, buf, avail < (DWORD)kStreamBuf ? avail : (DWORD)kStreamBuf,
            &got);
        if (!ok || got == 0) {
            break;
        }
        ok = request.onBody(request.onBodyCtx, buf, (int)got);
        if (!ok) {
            break;
        }
    }
    Free(nullptr, buf);
    return ok;
}

// Buffered requests with a deadline use WinHTTP callbacks so a blocked read
// can be cancelled. The worker waits for the final close notification before
// releasing the callback state or any request and response buffers.
struct WinHttpWait {
    HANDLE ready = nullptr;
    HANDLE closed = nullptr;
    ULONGLONG deadline = 0;
    DWORD error = 0;
    DWORD bytes = 0;

    ~WinHttpWait() {
        if (ready) CloseHandle(ready);
        if (closed) CloseHandle(closed);
    }

    static void CALLBACK Status(HINTERNET, DWORD_PTR context, DWORD status,
                                void* info, DWORD size) {
        WinHttpWait* self = (WinHttpWait*)context;
        if (!self) return;
        switch (status) {
            case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
                SetEvent(self->closed);
                return;
            case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
                self->error = ((const WINHTTP_ASYNC_RESULT*)info)->dwError;
                break;
            case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE:
                self->bytes = *(const DWORD*)info;
                break;
            case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
                self->bytes = size;
                break;
            case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
            case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
                break;
            default:
                return;
        }
        SetEvent(self->ready);
    }

    bool Attach(HINTERNET request, ULONGLONG until) {
        deadline = until;
        ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        closed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD_PTR context = (DWORD_PTR)this;
        return ready && closed &&
               WinHttpSetOption(request, WINHTTP_OPTION_CONTEXT_VALUE, &context,
                                sizeof(context)) &&
               WinHttpSetStatusCallback(request, Status,
                                        WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS |
                                            WINHTTP_CALLBACK_FLAG_HANDLES,
                                        0) != WINHTTP_INVALID_STATUS_CALLBACK;
    }

    bool Receive(BOOL started) const {
        if (!started) return false;
        ULONGLONG now = GetTickCount64();
        if (now >= deadline ||
            WaitForSingleObject(ready, (DWORD)(deadline - now)) !=
                WAIT_OBJECT_0 ||
            GetTickCount64() >= deadline) {
            SetLastError(ERROR_WINHTTP_TIMEOUT);
            return false;
        }
        if (error) SetLastError(error);
        return error == 0;
    }

    void Close(WinHttpHandle* request) const {
        WinHttpCloseHandle(request->h);
        request->h = nullptr;
        WaitForSingleObject(closed, INFINITE);
    }
};

static bool ReadResponse(HINTERNET req, const wchar_t* base,
                         const HttpReq& request, const WinHttpWait* wait,
                         HttpRsp* out) {
    bool noRedirect = request.noRedirect;
    DWORD status = 0;
    DWORD size = sizeof(status);
    if (!WinHttpQueryHeaders(
            req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
            WINHTTP_NO_HEADER_INDEX)) {
        return false;
    }
    out->status = (int)status;
    ReadHeaders(req, out);
    if (HttpDeclaredBodyTooLarge(request, out->status,
                                 HttpRspHeader(*out, StrL("Content-Length")))) {
        return false;
    }
    if (noRedirect && status >= 300 && status < 400) {
        ReadRedirect(req, base, out);
    }

    wchar_t ctype[128] = {};
    size = sizeof(ctype);
    if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_TYPE,
                            WINHTTP_HEADER_NAME_BY_INDEX, ctype, &size,
                            WINHTTP_NO_HEADER_INDEX)) {
        Str ct = FromWide(ctype);
        HttpTrimMediaType(&ct);
        out->contentType = ct;
    }

    if (request.onBody && status >= 200 && status < 300) {
        return StreamBody(req, request);
    }

    int cap = HttpResponseBodyLimit(request, out->status);
    bool truncate = HttpTruncatesErrorBody(request, out->status);
    for (;;) {
        int at = len(out->body);
        if (truncate && at == cap) return true;
        DWORD avail = 0;
        BOOL available =
            WinHttpQueryDataAvailable(req, wait ? nullptr : &avail);
        if (wait) {
            if (!wait->Receive(available)) return false;
            avail = wait->bytes;
        } else if (!available)
            return false;
        if (avail == 0) {
            return true;
        }
        if (avail > (DWORD)(cap - at)) {
            if (!truncate) return false;
            avail = (DWORD)(cap - at);
        }
        uint8_t* dst = VecAppendBlanks(out->body, (int)avail);
        if (!dst) {
            return false;
        }
        DWORD got = 0;
        BOOL read = WinHttpReadData(req, dst, avail, wait ? nullptr : &got);
        if (wait) {
            if (!wait->Receive(read)) return false;
            got = wait->bytes;
        } else if (!read)
            return false;
        out->body.len = at + (int)got;
    }
}

// WinHTTP's own words for one of its errors, else the system's
static Str WinHttpErrorDup(DWORD code) {
    wchar_t* text = nullptr;
    HMODULE winhttp = GetModuleHandleW(L"winhttp.dll");
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER |
                                 FORMAT_MESSAGE_FROM_SYSTEM |
                                 FORMAT_MESSAGE_IGNORE_INSERTS |
                                 (winhttp ? FORMAT_MESSAGE_FROM_HMODULE : 0),
                             winhttp, code, 0, (wchar_t*)&text, 0, nullptr);
    while (n > 0 && (text[n - 1] == L'\r' || text[n - 1] == L'\n' ||
                     text[n - 1] == L' ' || text[n - 1] == L'.')) {
        n--;
    }
    StrBuilder b;
    if (n > 0) {
        int bytes = WideCharToMultiByte(CP_UTF8, 0, text, (int)n, nullptr, 0,
                                        nullptr, nullptr);
        TempStr utf8 = bytes > 0 ? AllocStrTemp(bytes) : TempStr{};
        if (utf8.s) {
            WideCharToMultiByte(CP_UTF8, 0, text, (int)n, utf8.s, bytes,
                                nullptr, nullptr);
            b.Append(utf8);
            b.Append(StrL(" "));
        }
    }
    if (text) {
        LocalFree(text);
    }
    b.Append(fmt("(error %d)", (int)code));
    return b.TakeStr();
}

bool HttpSendPlatform(const HttpReq& req, HttpRsp* out) {
    Str url = req.url;
    bool noRedirect = req.noRedirect;
    if (!out || !HttpUrlIsRemote(url)) {
        return false;
    }
    ULONGLONG deadline = req.totalTimeoutMs > 0
                             ? GetTickCount64() + (DWORD)req.totalTimeoutMs
                             : 0;
    bool timed = deadline && !req.readBody && !req.onBody;
    wchar_t* wurl = ToWide(url);
    if (!wurl) {
        return false;
    }

    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = (DWORD)-1;
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    wchar_t host[256] = {};
    bool cracked =
        WinHttpCrackUrl(wurl, 0, 0, &uc) && uc.dwHostNameLength > 0 &&
        uc.dwHostNameLength < (DWORD)(sizeof(host) / sizeof(host[0]));
    if (cracked) {
        memcpy(host, uc.lpszHostName,
               (size_t)uc.dwHostNameLength * sizeof(wchar_t));
    }
    // The path and the query sit next to each other in the same string, so
    // one run covers both; a URL with neither is "/".
    DWORD pathLen = uc.dwUrlPathLength + uc.dwExtraInfoLength;
    wchar_t* path = cracked ? AllocArray<wchar_t>((int)pathLen + 2) : nullptr;
    if (cracked && path && pathLen > 0) {
        memcpy(path, uc.lpszUrlPath, (size_t)pathLen * sizeof(wchar_t));
    }
    if (!cracked || !path) {
        Free(nullptr, path);
        Free(nullptr, wurl);
        return false;
    }

    bool ok = false;
    DWORD failure = 0;
    {
        WinHttpHandle session;
        // WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY wants Windows 8.1; the default
        // one is the constant that works everywhere this tree runs, so it
        // stays what an app that set no proxy gets.
        Str proxy = HttpProxyDup();
        DWORD access = WINHTTP_ACCESS_TYPE_DEFAULT_PROXY;
        wchar_t* named = nullptr;
        if (StrEqI(proxy, StrL("system"))) {
            access = WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
        } else if (StrEqI(proxy, StrL("direct"))) {
            access = WINHTTP_ACCESS_TYPE_NO_PROXY;
        } else if (len(proxy) > 0) {
            // WinHTTP takes "host:port", without a scheme
            Str proxyHost = proxy;
            int scheme = StrFind(proxyHost, StrL("://"));
            if (scheme >= 0) {
                proxyHost =
                    Str(proxyHost.s + scheme + 3, len(proxyHost) - scheme - 3);
            }
            while (len(proxyHost) > 0 &&
                   proxyHost.s[len(proxyHost) - 1] == '/') {
                proxyHost = Str(proxyHost.s, len(proxyHost) - 1);
            }
            int n = MultiByteToWideChar(CP_UTF8, 0, proxyHost.s, len(proxyHost),
                                        nullptr, 0);
            named = (wchar_t*)Alloc(nullptr, (n + 1) * (int)sizeof(wchar_t));
            if (named) {
                MultiByteToWideChar(CP_UTF8, 0, proxyHost.s, len(proxyHost),
                                    named, n);
                named[n] = 0;
                access = WINHTTP_ACCESS_TYPE_NAMED_PROXY;
            }
        }
        // a server on this machine is never reached through a named proxy,
        // and neither are the hosts the app names
        wchar_t* bypass = nullptr;
        if (named) {
            Str direct = HttpProxyDirectDup();
            StrBuilder list;
            list.Append(StrL("<local>;localhost;127.0.0.1"));
            int start = 0;
            for (int i = 0; i <= len(direct); i++) {
                char c = i < len(direct) ? direct.s[i] : ';';
                if (c != ',' && c != ';' && c != ' ') {
                    continue;
                }
                if (i > start) {
                    list.AppendChar(';');
                    list.Append(Str(direct.s + start, i - start));
                }
                start = i + 1;
            }
            int n = MultiByteToWideChar(CP_UTF8, 0, list.els, len(list),
                                        nullptr, 0);
            bypass = (wchar_t*)Alloc(nullptr, (n + 1) * (int)sizeof(wchar_t));
            if (bypass) {
                MultiByteToWideChar(CP_UTF8, 0, list.els, len(list), bypass, n);
                bypass[n] = 0;
            }
            StrFree(direct);
        }
        session.h = WinHttpOpen(L"gpui/1.0", access,
                                named ? named : WINHTTP_NO_PROXY_NAME,
                                bypass ? bypass : WINHTTP_NO_PROXY_BYPASS,
                                timed ? WINHTTP_FLAG_ASYNC : 0);
        if (named) {
            Free(nullptr, named);
        }
        if (bypass) {
            Free(nullptr, bypass);
        }
        StrFree(proxy);
        if (!session.h) {
            failure = GetLastError();
        }
        if (session.h) {
            // 0 for sending and receiving is no limit
            int idle =
                timed && req.waitMs == 0 ? req.totalTimeoutMs : HttpWaitMs(req);
            WinHttpSetTimeouts(session.h, kHttpTimeoutMs, kHttpTimeoutMs, idle,
                               idle);
            WinHttpHandle conn;
            conn.h = WinHttpConnect(session.h, host, uc.nPort, 0);
            if (!conn.h) {
                failure = GetLastError();
            }
            if (conn.h) {
                DWORD flags = uc.nScheme == INTERNET_SCHEME_HTTPS
                                  ? WINHTTP_FLAG_SECURE
                                  : 0;
                wchar_t* verb =
                    ToWide(len(req.method) > 0 ? req.method : StrL("GET"));
                // Every request header in one CRLF-separated block, which is
                // the shape WinHttpSendRequest takes. The caller has already
                // decided these may be sent.
                wchar_t* headers = nullptr;
                bool headersReady = true;
                // WinHTTP takes the length of a body as a DWORD. A longer one
                // names its own Content-Length and tells WinHTTP not to.
                bool streamed = req.readBody != nullptr;
                bool hugeBody = streamed && req.bodyLen > 0xffffffffLL;
                if (req.nHeaders > 0 || hugeBody) {
                    StrBuilder block;
                    for (int i = 0; i < req.nHeaders; i++) {
                        block.Append(req.headers[i].name);
                        block.Append(StrL(": "));
                        block.Append(req.headers[i].value);
                        block.Append(StrL("\r\n"));
                    }
                    if (hugeBody) {
                        block.Append(fmt("Content-Length: %v\r\n",
                                         (long long)req.bodyLen));
                    }
                    Str text = block.TakeStr();
                    headers = text.s ? ToWide(text) : nullptr;
                    headersReady = headers != nullptr;
                    StrFree(text);
                }
                WinHttpHandle request;
                request.h = verb ? WinHttpOpenRequest(
                                       conn.h, verb, pathLen > 0 ? path : L"/",
                                       nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, flags)
                                 : nullptr;
                DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
                bool redirectReady =
                    !noRedirect ||
                    (request.h &&
                     WinHttpSetOption(request.h, WINHTTP_OPTION_REDIRECT_POLICY,
                                      &redirectPolicy, sizeof(redirectPolicy)));
                bool hasBody = !streamed && len(req.body) > 0;
                DWORD total = hugeBody   ? WINHTTP_IGNORE_REQUEST_TOTAL_LENGTH
                              : streamed ? (DWORD)req.bodyLen
                                         : (DWORD)len(req.body);
                WinHttpWait wait;
                bool attached =
                    timed && request.h && wait.Attach(request.h, deadline);
                WinHttpWait* pending = attached ? &wait : nullptr;
                if (request.h && redirectReady && headersReady &&
                    (!timed || attached) && (!streamed || req.bodyLen >= 0)) {
                    BOOL sent = WinHttpSendRequest(
                        request.h,
                        headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS,
                        headers ? (DWORD)-1 : 0,
                        hasBody ? (void*)req.body.s : WINHTTP_NO_REQUEST_DATA,
                        hasBody ? (DWORD)len(req.body) : 0, total,
                        (DWORD_PTR)pending);
                    if ((pending ? pending->Receive(sent) : sent != FALSE) &&
                        (!streamed || WriteBody(request.h, req))) {
                        BOOL received =
                            WinHttpReceiveResponse(request.h, nullptr);
                        if (pending ? pending->Receive(received)
                                    : received != FALSE)
                            ok = ReadResponse(request.h, wurl, req, pending,
                                              out);
                    }
                }
                if (!ok) failure = GetLastError();
                if (attached) wait.Close(&request);
                Free(nullptr, headers);
                Free(nullptr, verb);
            }
        }
    }
    Free(nullptr, path);
    Free(nullptr, wurl);
    if (!ok) {
        VecReset(out->body);
        if (out->status == 0 && failure != 0 && len(out->error) == 0) {
            out->error = WinHttpErrorDup(failure);
        }
    }
    return ok;
}

bool HttpAsyncLaunch(HttpAsyncJob* job) {
    return HttpAsyncLaunchHosted(job);
}

} // namespace gpui
