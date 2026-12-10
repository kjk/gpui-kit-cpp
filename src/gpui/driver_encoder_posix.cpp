#include "gpui/driver_encoder.h"

#if GPUI_DRIVER_ENCODER_SUPPORTED

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C" char** environ;

namespace gpui {

struct DriverEncoder {
    pid_t pid = -1;
    int input = -1;
    int frameBytes = 0;
    int writeError = 0;
};

static void DriverEncoderError(StrBuilder* error, Str operation, int code) {
    if (error) error->Append(fmt("%s: %s", operation, Str(strerror(code))));
}

static TempStr DriverEncoderPathTemp(Str path) {
    // Use FFmpeg's literal file protocol even for names with scheme syntax.
    if (len(path) > 0 && path.s[0] == '/') return fmt("file:%s", path);
    char cwd[kMaxPath];
    PlatGetCwd(cwd, dimof(cwd));
    return cwd[0] ? fmt("file:%s/%s", Str(cwd), path) : TempStr{};
}

static int DriverEncoderPipe(int* fds) {
    if (pipe(fds) != 0) return errno;
    for (int i = 0; i < 2; i++) {
        if (fds[i] <= STDERR_FILENO) {
            // File actions must not close the standard fd they just set.
            int high = fcntl(fds[i], F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
            if (high < 0) break;
            close(fds[i]);
            fds[i] = high;
        } else if (fcntl(fds[i], F_SETFD, FD_CLOEXEC) != 0) {
            break;
        }
        if (i == 1) return 0;
    }
    int error = errno;
    close(fds[0]);
    close(fds[1]);
    return error;
}

static int DriverSpawnEncoder(pid_t* pid, int* fds, char** argv) {
    posix_spawn_file_actions_t actions;
    int error = posix_spawn_file_actions_init(&actions);
    if (error) return error;
    error = posix_spawn_file_actions_adddup2(&actions, fds[0], STDIN_FILENO);
    if (!error) error = posix_spawn_file_actions_addclose(&actions, fds[0]);
    if (!error) error = posix_spawn_file_actions_addclose(&actions, fds[1]);
    if (!error) {
        error = posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO,
                                                 "/dev/null", O_WRONLY, 0);
    }
    if (!error)
        error = posix_spawnp(pid, "ffmpeg", &actions, nullptr, argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    return error;
}

DriverEncoder* DriverEncoderOpen(Str path, int width, int height, int fps,
                                 StrBuilder* error) {
    bool gif = StrEndsWithI(path, ".gif");
    if ((!gif && !StrEndsWithI(path, ".mp4")) || memchr(path.s, 0, len(path))) {
        if (error)
            error->Append(
                StrL("recording output must be an MP4 or GIF file path"));
        return nullptr;
    }
    if (width <= 0 || height <= 0 || fps <= 0 ||
        (int64_t)width * height > INT_MAX / 4) {
        if (error)
            error->Append(StrL("invalid recording frame size or frame rate"));
        return nullptr;
    }
    TempStr output = DriverEncoderPathTemp(path);
    if (!output) {
        if (error)
            error->Append(StrL("cannot resolve the recording file path"));
        return nullptr;
    }
    TempStr dimensions = fmt("%dx%d", width, height);
    TempStr rate = fmt("%d", fps);
    const char* common[] = {
        "ffmpeg",     "-y",         "-loglevel", "error", "-nostdin",
        "-f",         "rawvideo",   "-pix_fmt",  "bgra",  "-s",
        dimensions.s, "-framerate", rate.s,      "-i",    "pipe:0",
    };
    const char* mp4[] = {
        "-vf",       "pad=ceil(iw/2)*2:ceil(ih/2)*2",
        "-c:v",      "libx264",
        "-pix_fmt",  "yuv420p",
        "-movflags", "+faststart",
        "-f",        "mp4",
    };
    const char* animated[] = {
        "-filter_complex",
        "[0:v]split[a][b];[a]palettegen[p];[b][p]paletteuse",
        "-f",
        "gif",
    };
    char* argv[dimof(common) + dimof(mp4) + 2] = {};
    int argc = 0;
    for (const char* arg : common) argv[argc++] = (char*)arg;
    if (gif) {
        for (const char* arg : animated) argv[argc++] = (char*)arg;
    } else {
        for (const char* arg : mp4) argv[argc++] = (char*)arg;
    }
    argv[argc++] = output.s;

    int fds[2];
    int code = DriverEncoderPipe(fds);
    if (code) {
        DriverEncoderError(error, StrL("creating ffmpeg input pipe"), code);
        return nullptr;
    }
    pid_t pid;
    code = DriverSpawnEncoder(&pid, fds, argv);
    close(fds[0]);
    if (code) {
        close(fds[1]);
        DriverEncoderError(error, StrL("starting ffmpeg"), code);
        return nullptr;
    }
    return new DriverEncoder{pid, fds[1], width * height * 4, 0};
}

bool DriverEncoderWrite(DriverEncoder* encoder, const uint8_t* bgra,
                        int byteCount) {
    if (!encoder || !bgra || byteCount != encoder->frameBytes ||
        encoder->writeError)
        return false;

    // FFmpeg can reject its output before reading a frame. Block SIGPIPE
    // only on this writer and consume the signal raised by its failed write.
    sigset_t pipeSignal, previous, pending;
    sigemptyset(&pipeSignal);
    sigaddset(&pipeSignal, SIGPIPE);
    int code = pthread_sigmask(SIG_BLOCK, &pipeSignal, &previous);
    if (code) {
        encoder->writeError = code;
        return false;
    }
    bool hadPending =
        sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE) == 1;
    int written = 0;
    while (written < byteCount) {
        ssize_t n = write(encoder->input, bgra + written, byteCount - written);
        if (n > 0) {
            written += (int)n;
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        encoder->writeError = n == 0 ? EIO : errno;
        break;
    }
    if (encoder->writeError == EPIPE && !hadPending &&
        sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE) == 1) {
        int caught;
        sigwait(&pipeSignal, &caught);
    }
    pthread_sigmask(SIG_SETMASK, &previous, nullptr);
    return written == byteCount;
}

static int DriverWaitEncoder(pid_t pid, int* status) {
    while (waitpid(pid, status, 0) < 0) {
        if (errno != EINTR) return errno;
    }
    return 0;
}

bool DriverEncoderFinish(DriverEncoder* encoder, StrBuilder* error) {
    if (!encoder) return false;
    close(encoder->input);
    int status = 0;
    int code = DriverWaitEncoder(encoder->pid, &status);
    int writeError = encoder->writeError;
    delete encoder;
    if (code) {
        DriverEncoderError(error, StrL("waiting for ffmpeg"), code);
        return false;
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
        if (!writeError) return true;
        DriverEncoderError(error, StrL("writing a frame to ffmpeg"),
                           writeError);
        return false;
    }
    if (error) {
        if (WIFEXITED(status))
            error->Append(
                fmt("ffmpeg exited with status %d", WEXITSTATUS(status)));
        else if (WIFSIGNALED(status))
            error->Append(
                fmt("ffmpeg was killed by signal %d", WTERMSIG(status)));
        else
            error->Append(StrL("ffmpeg did not finish"));
    }
    return false;
}

void DriverEncoderCancel(DriverEncoder* encoder) {
    if (!encoder) return;
    close(encoder->input);
    kill(encoder->pid, SIGKILL);
    int status;
    DriverWaitEncoder(encoder->pid, &status);
    delete encoder;
}

} // namespace gpui

#endif // GPUI_DRIVER_ENCODER_SUPPORTED
