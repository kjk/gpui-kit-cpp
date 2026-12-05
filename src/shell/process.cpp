#include "shell/process.h"

#include "shell/error.h"

namespace gpui::shell {

void ProcessCancellation::Cancel() {
    mutex.Lock();
    cancelled = true;
    mutex.Unlock();
}

bool ProcessCancellation::IsCancelled() {
    mutex.Lock();
    bool result = cancelled;
    mutex.Unlock();
    return result;
}

void ProcessOutput::Free() {
    StrFree(out);
    StrFree(err);
    *this = {};
}

void ProcessStreamEvent::Free() {
    StrFree(text);
    StrFree(signal);
    text = {};
    signal = {};
    hasCode = false;
    hasError = false;
    code = 0;
    kind = Kind::Out;
}

void Utf8CarryInit(Utf8Carry* carry) {
    if (carry) carry->pendingLen = 0;
}

static Str DecodeBytes(Utf8Carry* carry, const uint8_t* bytes, int count,
                       bool finish) {
    int incoming = count > 0 ? count : 0;
    int total = carry->pendingLen + incoming;
    if (total <= 0) {
        carry->pendingLen = 0;
        return {};
    }
    uint8_t* buf = AllocArray<uint8_t>(total);
    if (!buf) return {};
    for (int i = 0; i < carry->pendingLen; i++) buf[i] = carry->pending[i];
    if (incoming > 0) memcpy(buf + carry->pendingLen, bytes, (size_t)incoming);
    StrBuilder out;
    int i = 0;
    while (i < total) {
        int width = Utf8StrictAt(buf + i, total - i, nullptr);
        if (width < 0) {
            if (finish) {
                out.Append(StrL("\xEF\xBF\xBD"));
                i = total;
            }
            break;
        }
        if (width == 0) {
            out.Append(StrL("\xEF\xBF\xBD"));
            i++;
            continue;
        }
        out.Append(Str((const char*)buf + i, width));
        i += width;
    }
    carry->pendingLen = 0;
    if (!finish && i < total) {
        int tail = total - i;
        if (tail > 4) tail = 4;
        for (int n = 0; n < tail; n++) carry->pending[n] = buf[i + n];
        carry->pendingLen = tail;
    }
    Free(nullptr, buf);
    return out.TakeStr();
}

Str Utf8CarryDecode(Utf8Carry* carry, const uint8_t* bytes, int count) {
    if (!carry) return {};
    return DecodeBytes(carry, bytes, count, false);
}

Str Utf8CarryFinish(Utf8Carry* carry) {
    if (!carry) return {};
    return DecodeBytes(carry, nullptr, 0, true);
}

void LineCarryInit(LineCarry* carry, int maxBytes, bool skipLong) {
    if (!carry) return;
    carry->maxBytes = maxBytes > 0 ? maxBytes : kProcessMaxLineBytes;
    carry->skipLong = skipLong;
    carry->skipping = false;
}

void LineCarryFree(LineCarry* carry) {
    if (carry) VecReset(carry->partial);
}

int LineCarryPush(LineCarry* carry, Str text, Vec<Str>* lines) {
    if (!carry) return 0;
    int maxBytes = carry->maxBytes > 0 ? carry->maxBytes : kProcessMaxLineBytes;
    int skipped = 0;
    int at = 0;
    while (at < len(text)) {
        int newline = at;
        while (newline < len(text) && text.s[newline] != '\n') newline++;
        if (newline >= len(text)) break;
        int n = newline - at;
        if (n > 0 && text.s[newline - 1] == '\r') {
            n--;
        } else if (n == 0 && len(carry->partial) > 0 &&
                   carry->partial.els[len(carry->partial) - 1] == '\r') {
            carry->partial.len--;
        }
        if (carry->skipping) {
            carry->skipping = false;
        } else if (len(carry->partial) + n > maxBytes) {
            if (!carry->skipLong) return -1;
            VecReset(carry->partial);
            skipped++;
        } else {
            carry->partial.Append(Str(text.s + at, n));
            Str line = carry->partial.TakeStr();
            if (lines) {
                if (!VecAppend(*lines, line)) StrFree(line);
            } else {
                StrFree(line);
            }
        }
        at = newline + 1;
    }
    if (at < len(text) && !carry->skipping) {
        int rest = len(text) - at;
        // One extra byte leaves room for a '\r' before the newline.
        if (len(carry->partial) + rest > maxBytes + 1) {
            if (!carry->skipLong) return -1;
            VecReset(carry->partial);
            carry->skipping = true;
            skipped++;
        } else {
            carry->partial.Append(Str(text.s + at, rest));
        }
    }
    return skipped;
}

Str LineCarryFinish(LineCarry* carry) {
    if (!carry) return {};
    carry->skipping = false;
    if (len(carry->partial) <= 0) return {};
    return carry->partial.TakeStr();
}

void ProcessEventBoxInit(ProcessEventBox* box, bool stdinPipe) {
    if (!box) return;
    box->stdinPiped = stdinPipe;
}

void ProcessEventBoxFree(ProcessEventBox* box) {
    if (!box) return;
    for (int i = 0; i < len(box->pending); i++) box->pending[i].Free();
    VecReset(box->pending);
    StrFree(box->reason);
    box->reason = {};
    VecReset(box->stdinBytes);
}

void ProcessEventPush(ProcessEventBox* box, ProcessStreamEvent event) {
    if (!box) {
        event.Free();
        return;
    }
    box->mutex.Lock();
    if (!VecAppend(box->pending, event)) event.Free();
    box->mutex.Unlock();
}

void ProcessEventTake(ProcessEventBox* box, Vec<ProcessStreamEvent>* out) {
    if (!box || !out) return;
    box->mutex.Lock();
    for (int i = 0; i < len(box->pending); i++)
        VecAppend(*out, box->pending[i]);
    box->pending.len = 0;
    box->mutex.Unlock();
}

void ProcessEventSetReason(ProcessEventBox* box, Str reason) {
    if (!box) {
        StrFree(reason);
        return;
    }
    box->mutex.Lock();
    if (box->reason) {
        StrFree(reason);
    } else {
        box->reason = reason;
    }
    box->mutex.Unlock();
}

Str ProcessEventTakeReason(ProcessEventBox* box) {
    if (!box) return {};
    box->mutex.Lock();
    Str reason = box->reason;
    box->reason = {};
    box->mutex.Unlock();
    return reason;
}

bool ProcessEventKilled(ProcessEventBox* box) {
    if (!box) return false;
    box->mutex.Lock();
    bool killed = box->killed;
    box->mutex.Unlock();
    return killed;
}

void ProcessEventMarkKilled(ProcessEventBox* box) {
    if (!box) return;
    box->mutex.Lock();
    box->killed = true;
    box->mutex.Unlock();
}

bool ProcessEventReaped(ProcessEventBox* box) {
    if (!box) return false;
    box->mutex.Lock();
    bool reaped = box->reaped;
    box->mutex.Unlock();
    return reaped;
}

void ProcessEventMarkReaped(ProcessEventBox* box) {
    if (!box) return;
    box->mutex.Lock();
    box->reaped = true;
    box->mutex.Unlock();
}

bool ProcessStdinEnqueue(ProcessEventBox* box, Str text, Str* error) {
    if (!box) return false;
    box->stdinMutex.Lock();
    if (!box->stdinPiped) {
        box->stdinMutex.Unlock();
        if (error)
            *error = StrDup(StrL(
                "ChildProcess.write(text) needs a child spawned with { stdin: "
                "\"pipe\" }"));
        return false;
    }
    if (box->stdinEnded) {
        box->stdinMutex.Unlock();
        if (error) *error = StrDup(StrL("stdin has already been closed"));
        return false;
    }
    if (box->stdinFailed || box->stdinStop) {
        box->stdinMutex.Unlock();
        if (error)
            *error = StrDup(
                StrL("stdin is closed: the process is no longer reading it"));
        return false;
    }
    for (int i = 0; i < len(text); i++) VecAppend(box->stdinBytes, text.s[i]);
    box->stdinCv.WakeOne();
    box->stdinMutex.Unlock();
    return true;
}

void ProcessStdinEnd(ProcessEventBox* box) {
    if (!box) return;
    box->stdinMutex.Lock();
    box->stdinEnded = true;
    box->stdinCv.WakeOne();
    box->stdinMutex.Unlock();
}

void ProcessStdinStop(ProcessEventBox* box) {
    if (!box) return;
    box->stdinMutex.Lock();
    box->stdinStop = true;
    box->stdinCv.WakeOne();
    box->stdinMutex.Unlock();
}

void ProcessStdinFail(ProcessEventBox* box) {
    if (!box) return;
    box->stdinMutex.Lock();
    box->stdinFailed = true;
    box->stdinCv.WakeOne();
    box->stdinMutex.Unlock();
}

bool ProcessStdinTake(ProcessEventBox* box, Vec<char>* out, bool* ended) {
    if (ended) *ended = false;
    if (!box || !out) return false;
    box->stdinMutex.Lock();
    while (len(box->stdinBytes) == 0 && !box->stdinEnded && !box->stdinStop &&
           !box->stdinFailed) {
        box->stdinCv.Wait(&box->stdinMutex, 200);
    }
    bool stop = box->stdinStop || box->stdinFailed;
    bool done = box->stdinEnded;
    if (len(box->stdinBytes) > 0 && !stop) {
        for (int i = 0; i < len(box->stdinBytes); i++)
            VecAppend(*out, box->stdinBytes[i]);
        box->stdinBytes.len = 0;
        if (ended) *ended = done;
        box->stdinMutex.Unlock();
        return true;
    }
    box->stdinMutex.Unlock();
    if (ended) *ended = done;
    return false;
}

void ProcessDecodeInit(ProcessDecodeState* state, bool lines, int maxLineBytes,
                       bool skipLongLines) {
    if (!state) return;
    Utf8CarryInit(&state->utf8);
    LineCarryInit(&state->lines, maxLineBytes, skipLongLines);
    state->lineMode = lines;
}

void ProcessDecodeFree(ProcessDecodeState* state) {
    if (state) LineCarryFree(&state->lines);
}

static void PushText(ProcessEventBox* box, ProcessStreamEvent::Kind kind,
                     Str text) {
    if (!text) return;
    ProcessStreamEvent event;
    event.kind = kind;
    event.text = text;
    ProcessEventPush(box, event);
}

static Str LineLimitText(const LineCarry* carry) {
    int maxBytes = carry->maxBytes;
    if (maxBytes % (1 << 20) == 0) return fmt("%d MiB", maxBytes >> 20);
    return fmt("%d bytes", maxBytes);
}

static void PushSkippedLines(ProcessDecodeState* state, ProcessEventBox* box,
                             int skipped) {
    if (skipped <= 0) return;
    Str text = StrDup(fmt("dropped %d line(s) of output longer than %s",
                          skipped, LineLimitText(&state->lines)));
    PushText(box, ProcessStreamEvent::Kind::Err, text);
}

bool ProcessDecodeFeed(ProcessDecodeState* state, ProcessEventBox* box,
                       ProcessStreamEvent::Kind kind, const uint8_t* bytes,
                       int count, Str* error) {
    if (!state || !box) return false;
    Str text = Utf8CarryDecode(&state->utf8, bytes, count);
    if (!state->lineMode) {
        PushText(box, kind, text);
        return true;
    }
    Vec<Str> lines;
    int skipped = LineCarryPush(&state->lines, text, &lines);
    StrFree(text);
    for (int i = 0; i < len(lines); i++) {
        if (skipped >= 0)
            PushText(box, kind, lines[i]);
        else
            StrFree(lines[i]);
    }
    VecReset(lines);
    if (skipped < 0) {
        if (error) {
            StrFree(*error);
            *error =
                StrDup(fmt("a line of output exceeded %s without a newline",
                           LineLimitText(&state->lines)));
        }
        return false;
    }
    PushSkippedLines(state, box, skipped);
    return true;
}

void ProcessDecodeFinish(ProcessDecodeState* state, ProcessEventBox* box,
                         ProcessStreamEvent::Kind kind) {
    if (!state || !box) return;
    Str rest = Utf8CarryFinish(&state->utf8);
    if (!state->lineMode) {
        PushText(box, kind, rest);
        return;
    }
    Vec<Str> lines;
    int skipped = LineCarryPush(&state->lines, rest, &lines);
    StrFree(rest);
    for (int i = 0; i < len(lines); i++) PushText(box, kind, lines[i]);
    VecReset(lines);
    PushSkippedLines(state, box, skipped);
    Str tail = LineCarryFinish(&state->lines);
    PushText(box, kind, tail);
}

void ProcessStreamCoreInit(ProcessStreamCore* stream, Str command,
                           const ProcessSpawnOptions* options) {
    ProcessEventBoxInit(&stream->box, options && options->stdinPipe);
    stream->command = StrDup(command);
    stream->timeoutSeconds = options ? options->timeoutSeconds : 0;
    if (options && options->cwd) stream->cwd = StrDup(options->cwd);
    bool lines = options && options->lines;
    int maxLineBytes = options ? options->maxLineBytes : 0;
    bool skipLong = options && options->skipLongLines;
    ProcessDecodeInit(&stream->outDecode, lines, maxLineBytes, skipLong);
    ProcessDecodeInit(&stream->errDecode, lines, maxLineBytes, skipLong);
}

void ProcessStreamCoreFree(ProcessStreamCore* stream) {
    ProcessDecodeFree(&stream->outDecode);
    ProcessDecodeFree(&stream->errDecode);
    ProcessEventBoxFree(&stream->box);
    StrFree(stream->command);
    StrFree(stream->cwd);
}

void ProcessStreamCoreTimedOut(ProcessStreamCore* stream) {
    ProcessEventSetReason(
        &stream->box,
        StrDup(fmt("`%s` timed out after %d ms", stream->command,
                   ProcessTimeoutMilliseconds(stream->timeoutSeconds))));
}

bool ProcessStreamStarted(ProcessStream* stream, bool ok, ProcessStream** out) {
    if (!ok) {
        ProcessStreamFree(stream);
        return false;
    }
    if (out) *out = stream;
    return true;
}

void ProcessStreamThreadsFailed(Str command, Str* error) {
    ErrorOutSet(error, fmt("running `%s` failed: a stream thread could not be "
                           "started",
                           command));
}

uint32_t ProcessStreamPid(const ProcessStream* stream) {
    ProcessStreamCore* core = ProcessStreamCoreOf((ProcessStream*)stream);
    return core ? core->pid : 0;
}

void ProcessStreamPoll(ProcessStream* stream, Vec<ProcessStreamEvent>* out) {
    if (ProcessStreamCore* core = ProcessStreamCoreOf(stream)) {
        ProcessEventTake(&core->box, out);
    }
}

bool ProcessStreamWrite(ProcessStream* stream, Str text, Str* error) {
    ProcessStreamCore* core = ProcessStreamCoreOf(stream);
    if (!core) return false;
    return ProcessStdinEnqueue(&core->box, text, error);
}

void ProcessStreamEnd(ProcessStream* stream) {
    if (ProcessStreamCore* core = ProcessStreamCoreOf(stream)) {
        ProcessStdinEnd(&core->box);
    }
}

void ProcessStdinPump(ProcessEventBox* box,
                      int (*writeSome)(void* ctx, const char* bytes, int count),
                      void* ctx) {
    for (;;) {
        Vec<char> bytes;
        bool ended = false;
        if (!ProcessStdinTake(box, &bytes, &ended)) break;
        int offset = 0;
        bool ok = true;
        while (offset < len(bytes)) {
            int wrote = writeSome(ctx, bytes.els + offset, len(bytes) - offset);
            if (wrote <= 0) {
                ok = false;
                break;
            }
            offset += wrote;
        }
        VecReset(bytes);
        if (!ok) {
            ProcessStdinFail(box);
            break;
        }
        if (ended) break;
    }
}

void ProcessEventPushExit(ProcessEventBox* box, ProcessStreamEvent event) {
    event.kind = ProcessStreamEvent::Kind::Exit;
    Str reason = ProcessEventTakeReason(box);
    if (reason) {
        event.hasError = true;
        event.text = reason;
    }
    ProcessEventPush(box, event);
}

bool ProcessCaptureAppend(StrBuilder* out, const char* bytes, int count,
                          Str* error, const char* name,
                          const ProcessOptions* options) {
    constexpr int kProcessStreamLimit = 8 * 1024 * 1024;
    int limit = kProcessStreamLimit;
    if (options && options->maxOutputBytes > 0) {
        limit = std::min(options->maxOutputBytes, INT32_MAX - 1);
    }
    if (count > limit - len(out)) {
        ErrorOutSet(error,
                    limit == kProcessStreamLimit
                        ? fmt("child %s exceeded 8 MiB", Str(name))
                        : fmt("child %s exceeded %d bytes", Str(name), limit));
        return false;
    }
    if (!out->Append(Str(bytes, count))) {
        ErrorOutSet(error,
                    fmt("could not allocate child %s capture", Str(name)));
        return false;
    }
    return true;
}

int ProcessTimeoutMilliseconds(double seconds) {
    return (int)(seconds * 1000.0 + 0.5);
}

double ProcessBoundedTimeoutSeconds(const ProcessOptions* options) {
    return (options && options->timeoutSeconds != 0) ? options->timeoutSeconds
                                                     : 30.0;
}

void ProcessBoundedStopError(Str command, bool cancelled, double timeoutSeconds,
                             Str* error) {
    if (cancelled) {
        ErrorOutSet(error, fmt("`%s` was cancelled", command));
    } else {
        ErrorOutSet(error, fmt("`%s` timed out after %d ms", command,
                               ProcessTimeoutMilliseconds(timeoutSeconds)));
    }
}

} // namespace gpui::shell
