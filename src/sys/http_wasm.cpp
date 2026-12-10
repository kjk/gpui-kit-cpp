/* Browser HTTP.

   The synchronous surface stays unavailable: blocking the browser thread for
   network I/O freezes the tab, and synchronous XMLHttpRequest is disappearing
   from engines. HttpWasmSendAsync is the real client. It copies a request into
   JavaScript, starts fetch(), and hands the response back to sys/http.cpp on
   the same browser thread.

   An image request lets fetch follow redirects, matching the hosted image
   clients. A shell request sets noRedirect so its capability policy can
   approve every Location before another request starts. Browsers expose some
   manual redirects only as `opaqueredirect`, with neither status nor target;
   those are refused. Following them automatically would contact an
   unauthorized origin before the policy could see it.

   CORS is the browser's security boundary and still applies. The request
   sends no ambient credentials or referrer, matching this tree's clients,
   which have no cookie jar. */

#include "sys/http.h"

#include <emscripten/emscripten.h>

namespace gpui {

struct WasmHttpTransfer {
    Func1<HttpAsyncResult> done;
    HttpRsp response;
    int maxBody = 0;
};

// JS owns these temporary buffers until completion. Explicit exports keep
// both allocator entry points available in optimized Emscripten links.
extern "C" EMSCRIPTEN_KEEPALIVE void* gpui_wasm_http_alloc(int bytes) {
    return Alloc(nullptr, bytes);
}

extern "C" EMSCRIPTEN_KEEPALIVE void gpui_wasm_http_free(void* data) {
    Free(nullptr, data);
}

// clang-format off
EM_JS(int, GpJsHttpBegin,
      (int token, const char* url, int urlLen, const char* method,
       int methodLen, int noRedirect), {
    let G = globalThis.__gpuiHttp;
    if (!G) {
        G = {
            pending: new Map(),
            decoder: new TextDecoder("utf-8"),
            encoder: new TextEncoder()
        };
        G.str = function(ptr, len) {
            return ptr && len > 0
                ? G.decoder.decode(HEAPU8.subarray(ptr, ptr + len))
                : "";
        };
        G.encoded = function(text) {
            if (!text) {
                return { ptr: 0, len: 0 };
            }
            const bytes = G.encoder.encode(text);
            const ptr = _gpui_wasm_http_alloc(bytes.length);
            if (!ptr) {
                return { ptr: 0, len: 0 };
            }
            HEAPU8.set(bytes, ptr);
            return { ptr: ptr, len: bytes.length };
        };
        G.finish = function(tokenValue, ok, status, bytes, contentType,
                            redirectUrl, headerLines) {
            let body = 0;
            let bodyLen = 0;
            const type = G.encoded(contentType);
            const redirect = G.encoded(redirectUrl);
            const headers = G.encoded(headerLines);
            if (bytes && bytes.length > 0) {
                bodyLen = bytes.length;
                body = _gpui_wasm_http_alloc(bodyLen);
                if (body) {
                    HEAPU8.set(bytes, body);
                } else {
                    bodyLen = 0;
                    ok = false;
                }
            }
            _gpui_wasm_http_done(tokenValue, ok ? 1 : 0, status, body,
                                 bodyLen, type.ptr, type.len, redirect.ptr,
                                 redirect.len, headers.ptr, headers.len);
            if (headers.ptr) {
                _gpui_wasm_http_free(headers.ptr);
            }
            if (type.ptr) {
                _gpui_wasm_http_free(type.ptr);
            }
            if (redirect.ptr) {
                _gpui_wasm_http_free(redirect.ptr);
            }
        };
        globalThis.__gpuiHttp = G;
    }
    if (!token || G.pending.has(token)) {
        return 0;
    }
    G.pending.set(token, {
        url: G.str(url, urlLen),
        method: G.str(method, methodLen) || "GET",
        headers: [],
        body: null,
        noRedirect: noRedirect !== 0
    });
    return 1;
});

EM_JS(void, GpJsHttpHeader,
      (int token, const char* name, int nameLen, const char* value,
       int valueLen), {
    const G = globalThis.__gpuiHttp;
    const request = G ? G.pending.get(token) : null;
    if (request) {
        request.headers.push([G.str(name, nameLen), G.str(value, valueLen)]);
    }
});

EM_JS(void, GpJsHttpStart,
      (int token, const uint8_t* body, int bodyLen, int timeoutMs,
       int maxBody, int maxErrorBody), {
    const G = globalThis.__gpuiHttp;
    const request = G ? G.pending.get(token) : null;
    if (!request) {
        return;
    }
    G.pending.delete(token);
    if (body && bodyLen > 0) {
        request.body = new Uint8Array(HEAPU8.subarray(body, body + bodyLen));
    }
    Promise.resolve().then(async function() {
        const controller = new AbortController();
        const timeout = setTimeout(function() {
            controller.abort();
        }, timeoutMs);
        let result = null;
        try {
            const headers = new Headers();
            for (const pair of request.headers) {
                headers.append(pair[0], pair[1]);
            }
            const options = {
                method: request.method,
                headers: headers,
                redirect: request.noRedirect ? "manual" : "follow",
                credentials: "omit",
                referrerPolicy: "no-referrer",
                cache: "no-store",
                signal: controller.signal
            };
            if (request.body) {
                options.body = request.body;
            }
            const response = await fetch(request.url, options);
            if (request.noRedirect &&
                (response.type === "opaqueredirect" || response.status === 0)) {
                throw new Error("the browser hid a manual redirect");
            }
            const length = Number(response.headers.get("content-length"));
            const truncate = !response.ok && maxErrorBody > 0;
            const limit = truncate ? maxErrorBody : maxBody;
            if (!truncate && Number.isFinite(length) && length > limit) {
                throw new Error("the response body is too large");
            }
            const chunks = [];
            let total = 0;
            if (response.body && response.body.getReader) {
                const reader = response.body.getReader();
                for (;;) {
                    const part = await reader.read();
                    if (part.done) {
                        break;
                    }
                    const count = part.value.byteLength;
                    if (truncate && count >= limit - total) {
                        chunks.push(part.value.subarray(0, limit - total));
                        total = limit;
                        await reader.cancel();
                        break;
                    }
                    total += count;
                    if (total > limit) {
                        await reader.cancel();
                        throw new Error("the response body is too large");
                    }
                    chunks.push(part.value);
                }
            } else {
                const whole = new Uint8Array(await response.arrayBuffer());
                total = truncate ? Math.min(whole.byteLength, limit)
                                 : whole.byteLength;
                if (total > limit) {
                    throw new Error("the response body is too large");
                }
                chunks.push(whole.subarray(0, total));
            }
            const bytes = new Uint8Array(total);
            let at = 0;
            for (const chunk of chunks) {
                bytes.set(chunk, at);
                at += chunk.byteLength;
            }
            let redirectUrl = "";
            if (request.noRedirect && response.status >= 300 &&
                response.status < 400) {
                const location = response.headers.get("location");
                if (location) {
                    redirectUrl = new URL(location, response.url).href;
                }
            }
            let headerLines = "";
            response.headers.forEach(function(value, name) {
                headerLines += name + ": " + value + String.fromCharCode(10);
            });
            result = [response.status, bytes,
                      response.headers.get("content-type") || "", redirectUrl,
                      headerLines];
        } catch (error) {
            // Report the fetch failure after releasing the timeout.
        } finally {
            clearTimeout(timeout);
        }
        if (result) {
            G.finish(token, true, ...result);
        } else {
            G.finish(token, false, 0, null, "", "", "");
        }
    });
});
// clang-format on

extern "C" EMSCRIPTEN_KEEPALIVE void gpui_wasm_http_done(
    int token, int ok, int status, uint8_t* body, int bodyLen,
    const char* contentType, int contentTypeLen, const char* redirectUrl,
    int redirectUrlLen, const char* headers, int headersLen) {
    WasmHttpTransfer* transfer = (WasmHttpTransfer*)(intptr_t)token;
    if (!transfer) {
        Free(nullptr, body);
        return;
    }
    if (bodyLen < 0 || bodyLen > transfer->maxBody) {
        Free(nullptr, body);
        body = nullptr;
        bodyLen = 0;
        ok = 0;
    }
    transfer->response.status = status;
    transfer->response.body.els = body;
    transfer->response.body.len = bodyLen;
    transfer->response.body.cap = bodyLen;
    if (contentType && contentTypeLen > 0) {
        transfer->response
            .contentType = StrDup(Str(contentType, contentTypeLen));
    }
    if (redirectUrl && redirectUrlLen > 0) {
        transfer->response
            .redirectUrl = StrDup(Str(redirectUrl, redirectUrlLen));
    }
    if (headers && headersLen > 0) {
        transfer->response.headers = StrDup(Str(headers, headersLen));
    }
    HttpAsyncResult result = {ok != 0, &transfer->response};
    transfer->done.Call(result);
    HttpRspFree(&transfer->response);
    delete transfer;
}

bool HttpWasmSendAsync(const HttpReq& req, Func1<HttpAsyncResult> done);

static void HttpAsyncWasmDone(HttpAsyncJob* job, HttpAsyncResult result) {
    job->done.Call(result);
    HttpAsyncJobFree(job);
}

bool HttpAsyncLaunch(HttpAsyncJob* job) {
    return HttpWasmSendAsync(job->req, MkFunc1(HttpAsyncWasmDone, job));
}

bool HttpWasmSendAsync(const HttpReq& req, Func1<HttpAsyncResult> done) {
    WasmHttpTransfer* transfer = new WasmHttpTransfer();
    transfer->done = done;
    int maxBody = HttpResponseBodyLimit(req, 200);
    transfer->maxBody = std::max(maxBody, req.errorBodyBytes);
    int token = (int)(intptr_t)transfer;
    if (!GpJsHttpBegin(token, req.url.s, len(req.url), req.method.s,
                       len(req.method), req.noRedirect ? 1 : 0)) {
        delete transfer;
        return false;
    }
    for (int i = 0; i < req.nHeaders; i++) {
        GpJsHttpHeader(token, req.headers[i].name.s, len(req.headers[i].name),
                       req.headers[i].value.s, len(req.headers[i].value));
    }
    GpJsHttpStart(token, (const uint8_t*)req.body.s, len(req.body),
                  req.totalTimeoutMs > 0 ? req.totalTimeoutMs : kHttpTimeoutMs,
                  maxBody, req.errorBodyBytes);
    return true;
}

bool HttpSendPlatform(const HttpReq& req, HttpRsp* out) {
    (void)req;
    (void)out;
    return false;
}

} // namespace gpui
