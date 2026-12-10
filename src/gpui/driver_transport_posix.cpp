#include "gpui/driver_transport.h"

#if GPUI_DRIVER_UNIX_TRANSPORT

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace gpui {

struct DriverTransport {
    bool stdio = false;
    bool peerEof = false;
    int listener = -1;
    int peer = -1;
    Str path = {};
    struct stat bound = {};
    DriverTransportInput in = {};
    DriverTransportStop stop = {};
};

static void DriverSocketError(StrBuilder* error, const char* message, Str path,
                              int code) {
    if (!error) return;
    error->Append(Str(message));
    error->Append(path);
    if (code) {
        error->Append(StrL(": "));
        error->Append(Str(strerror(code)));
    }
}

static bool DriverSocketAddress(Str path, sockaddr_un* address,
                                socklen_t* bytes) {
    if (len(path) <= 0 || len(path) >= dimofi(address->sun_path) ||
        memchr(path.s, '\0', (size_t)len(path))) {
        return false;
    }
    *address = {};
    address->sun_family = AF_UNIX;
    memcpy(address->sun_path, path.s, (size_t)len(path));
    *bytes = (socklen_t)(offsetof(sockaddr_un, sun_path) + len(path) + 1);
    return true;
}

static bool DriverConfigureSocket(int fd) {
    return fcntl(fd, F_SETFD, FD_CLOEXEC) == 0 &&
           fcntl(fd, F_SETFL, O_NONBLOCK) == 0;
}

static int DriverNewSocket() {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd >= 0 && !DriverConfigureSocket(fd)) {
        int error = errno;
        close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

static bool DriverSameSocket(const struct stat& a, const struct stat& b) {
    return S_ISSOCK(a.st_mode) && S_ISSOCK(b.st_mode) && a.st_dev == b.st_dev &&
           a.st_ino == b.st_ino;
}

static bool DriverSocketPathAvailable(sockaddr_un* target, socklen_t bytes,
                                      StrBuilder* error) {
    Str path(target->sun_path);
    struct stat existing;
    if (lstat(path.s, &existing) != 0) {
        if (errno == ENOENT) return true;
        DriverSocketError(error, "cannot inspect ", path, errno);
        return false;
    }
    if (!S_ISSOCK(existing.st_mode)) {
        if (error) {
            error->Append(path);
            error->Append(StrL(" exists and is not a socket"));
        }
        return false;
    }
    int probe = DriverNewSocket();
    if (probe < 0) {
        DriverSocketError(error, "cannot probe ", path, errno);
        return false;
    }
    int connected = connect(probe, (sockaddr*)target, bytes);
    int result = errno;
    close(probe);
    // A nonblocking connect can also report that the listener's queue is
    // full. Only a refused connection establishes that the socket is stale.
    if (connected == 0 || result == EINPROGRESS || result == EAGAIN ||
        result == EWOULDBLOCK) {
        if (error) {
            error->Append(path);
            error->Append(StrL(" is in use by another driver"));
        }
        return false;
    }
    if (result == ENOENT) return true;
    if (result != ECONNREFUSED) {
        DriverSocketError(error, "cannot probe ", path, result);
        return false;
    }
    // Recheck the directory entry after the probe in case another driver
    // replaced it before we decided the first socket was stale.
    struct stat current;
    if (lstat(path.s, &current) != 0) {
        if (errno == ENOENT) return true;
        DriverSocketError(error, "cannot inspect ", path, errno);
        return false;
    }
    if (!DriverSameSocket(existing, current)) {
        DriverSocketError(error, "socket path changed while inspecting ", path,
                          0);
        return false;
    }
    if (PlatFileRemove(path)) return true;
    DriverSocketError(error, "cannot replace ", path, errno);
    return false;
}

static bool DriverBindPrivate(DriverTransport* transport, const char* path) {
    // Restrict the socket while it still lives inside a private directory.
    // Publish it without replacing an entry created concurrently.
    const char* slash = strrchr(path, '/');
    Str parent = slash ? Str(path, (int)(slash - path + 1)) : StrL("./");
    char directory[sizeof(sockaddr_un::sun_path)];
    char staged[sizeof(sockaddr_un::sun_path)];
    int n = snprintf(directory, sizeof(directory), "%.*s.gpui-driver-XXXXXX",
                     len(parent), parent.s);
    if (n < 0 || n + 2 >= dimofi(directory)) {
        errno = ENAMETOOLONG;
        return false;
    }
    if (!mkdtemp(directory)) return false;
    memcpy(staged, directory, (size_t)n);
    memcpy(staged + n, "/s", 3);
    sockaddr_un address;
    socklen_t bytes;
    bool bound = DriverSocketAddress(Str(staged), &address, &bytes) &&
                 bind(transport->listener, (sockaddr*)&address, bytes) == 0;
    bool published = bound && chmod(staged, 0600) == 0 &&
                     lstat(staged, &transport->bound) == 0 &&
                     listen(transport->listener, SOMAXCONN) == 0 &&
                     DriverTransportPublishSocket(Str(staged), Str(path));
    int error = errno;
    if (bound) PlatFileRemove(Str(staged));
    rmdir(directory);
    errno = error;
    return published;
}

DriverTransport* DriverTransportOpen(Str mode, StrBuilder* error) {
    if (StrEq(mode, "stdin")) {
        auto* transport = new DriverTransport();
        transport->stdio = true;
        return transport;
    }
    const Str prefix = StrL("socket:");
    if (!StrStartsWith(mode, prefix)) {
        if (error)
            error->Append(StrL("the driver needs stdin or socket:<path>"));
        return nullptr;
    }
    Str path(mode.s + len(prefix), len(mode) - len(prefix));
    sockaddr_un target;
    socklen_t bytes;
    if (!DriverSocketAddress(path, &target, &bytes)) {
        DriverSocketError(error, "invalid socket path ", path, 0);
        return nullptr;
    }
    if (!DriverSocketPathAvailable(&target, bytes, error)) return nullptr;
    Str ownedPath = StrDup(path);
    if (!ownedPath.s) {
        DriverSocketError(error, "cannot listen on ", path, ENOMEM);
        return nullptr;
    }
    auto* transport = new DriverTransport();
    transport->listener = DriverNewSocket();
    if (transport->listener < 0 ||
        !DriverBindPrivate(transport, target.sun_path)) {
        DriverSocketError(error, "cannot listen on ", path, errno);
        StrFree(ownedPath);
        DriverTransportClose(transport);
        return nullptr;
    }
    transport->path = ownedPath;
    return transport;
}

static bool DriverTransportWait(DriverTransport* transport, int fd,
                                short events) {
    pollfd desc = {fd, events, 0};
    while (!transport->stop.Requested()) {
        int ready = poll(&desc, 1, 40);
        if (ready > 0)
            return (desc.revents & (events | POLLHUP | POLLERR)) != 0;
        if (ready < 0 && errno != EINTR) return false;
    }
    return false;
}

static void DriverTransportDropPeer(DriverTransport* transport) {
    if (transport->peer >= 0) close(transport->peer);
    transport->peer = -1;
    transport->peerEof = false;
    transport->in.start = transport->in.end = 0;
}

static bool DriverTransportAccept(DriverTransport* transport) {
    while (DriverTransportWait(transport, transport->listener, POLLIN)) {
        int peer = accept(transport->listener, nullptr, nullptr);
        if (peer < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
                continue;
            return false;
        }
        if (DriverConfigureSocket(peer) && DriverTransportPeerIsOwner(peer)) {
            transport->peer = peer;
            return true;
        }
        close(peer);
    }
    return false;
}

bool DriverTransportReadLine(DriverTransport* transport, StrBuilder* line,
                             DriverTransportStopping stopping, void* data) {
    transport->stop = {stopping, data};
    line->Reset();
    while (!transport->stop.Requested()) {
        if (!transport->stdio) {
            if (transport->peerEof) DriverTransportDropPeer(transport);
            if (transport->peer < 0 && !DriverTransportAccept(transport)) {
                return false;
            }
        }
        auto& input = transport->in;
        if (input.start < input.end) {
            bool complete = false;
            if (!input.Drain(line, &complete)) return false;
            if (complete) return true;
        }
        int fd = transport->stdio ? STDIN_FILENO : transport->peer;
        if (!DriverTransportWait(transport, fd, POLLIN)) return false;
        ssize_t got = read(fd, input.bytes, sizeof(input.bytes));
        if (got < 0 &&
            (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
            continue;
        }
        if (got <= 0) {
            transport->peerEof = true;
            if (len(*line) > 0 || transport->stdio) return len(*line) > 0;
            continue;
        }
        input.start = 0;
        input.end = (int)got;
    }
    return false;
}

// Keep a closed reader from raising SIGPIPE in the application. Block it on
// the driver thread for this write and consume only the signal it generated.
static ssize_t DriverWriteWithoutSigpipe(int fd, const char* data, int bytes) {
    sigset_t pipeSignal;
    sigset_t previous;
    sigset_t pending;
    sigemptyset(&pipeSignal);
    sigaddset(&pipeSignal, SIGPIPE);
    int masked = pthread_sigmask(SIG_BLOCK, &pipeSignal, &previous);
    if (masked != 0) {
        errno = masked;
        return -1;
    }
    sigpending(&pending);
    bool wasPending = sigismember(&pending, SIGPIPE) == 1;
    ssize_t written = write(fd, data, (size_t)bytes);
    int error = errno;
    if (written < 0 && error == EPIPE && !wasPending) {
        sigpending(&pending);
        if (sigismember(&pending, SIGPIPE) == 1) {
            int signal = 0;
            sigwait(&pipeSignal, &signal);
        }
    }
    pthread_sigmask(SIG_SETMASK, &previous, nullptr);
    errno = error;
    return written;
}

static bool DriverTransportWrite(DriverTransport* transport, int fd, Str data) {
    for (int sent = 0; sent < len(data);) {
        if (!DriverTransportWait(transport, fd, POLLOUT)) return false;
        // A ready pipe can still have limited space. Keep each write within
        // the POSIX minimum atomic pipe write so shutdown can interrupt waits.
        int bytes = std::min(len(data) - sent, 512);
        ssize_t written = DriverWriteWithoutSigpipe(fd, data.s + sent, bytes);
        if (written < 0 &&
            (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
            continue;
        }
        if (written <= 0) return false;
        sent += (int)written;
    }
    return true;
}

bool DriverTransportWriteLine(DriverTransport* transport, Str line) {
    int fd = transport->stdio ? STDOUT_FILENO : transport->peer;
    if (fd < 0) return false;
    bool ok = DriverTransportWrite(transport, fd, line) &&
              DriverTransportWrite(transport, fd, StrL("\n"));
    if (!ok && !transport->stdio) DriverTransportDropPeer(transport);
    return ok;
}

void DriverTransportClose(DriverTransport* transport) {
    if (!transport) return;
    DriverTransportDropPeer(transport);
    if (transport->listener >= 0) close(transport->listener);
    if (transport->path.s) {
        struct stat current;
        if (lstat(transport->path.s, &current) == 0 &&
            DriverSameSocket(current, transport->bound)) {
            PlatFileRemove(transport->path);
        }
        StrFree(transport->path);
    }
    delete transport;
}

} // namespace gpui
#endif
