#ifndef GPUI_BASE_AVATAR_H_
#define GPUI_BASE_AVATAR_H_
/* Unstyled avatar — crates/base/src/avatar.rs */

#include "gpui/gpui.h"

namespace gpui {

// Rust renders `image.or_else(fallback)`: the fallback is the *alternative* to
// a picture, not something drawn beside or under one. An avatar with both set
// shows the image alone. A failed picture shows the fallback that image
// was given with WithFallback.
struct Avatar {
    El* root = nullptr;
    El* image = nullptr;
    El* fallback = nullptr;

    static Avatar* New(Ctx* cx);
    Avatar* Size(float px);
    Avatar* Image(El* image);
    Avatar* Fallback(El* fallback);
    El* IntoEl();
};

struct AvatarImage {
    static El* New(Ctx* cx);
    // The image element itself, so callers can style its object fit.
    static El* New(Ctx* cx, ImageSource source);
};
struct AvatarFallback {
    static El* New(Ctx* cx);
};
} // namespace gpui
#endif // GPUI_BASE_AVATAR_H_
