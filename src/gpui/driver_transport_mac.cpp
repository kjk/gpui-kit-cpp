#include "gpui/driver_transport.h"

#include <unistd.h>

namespace gpui {

bool DriverTransportPublishSocket(Str staged, Str path) {
    return renamex_np(staged.s, path.s, RENAME_EXCL) == 0;
}

bool DriverTransportPeerIsOwner(int peer) {
    uid_t uid;
    gid_t gid;
    return getpeereid(peer, &uid, &gid) == 0 && uid == geteuid();
}

} // namespace gpui
