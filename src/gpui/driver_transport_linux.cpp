#include "gpui/driver_transport.h"

#include <sys/socket.h>
#include <unistd.h>

namespace gpui {

bool DriverTransportPublishSocket(Str staged, Str path) {
    return link(staged.s, path.s) == 0;
}

bool DriverTransportPeerIsOwner(int peer) {
    struct ucred credentials = {};
    socklen_t size = sizeof(credentials);
    return getsockopt(peer, SOL_SOCKET, SO_PEERCRED, &credentials, &size) ==
               0 &&
           credentials.uid == geteuid();
}

} // namespace gpui
