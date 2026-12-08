#ifndef GPUI_SHELL_STANDARD_H_
#define GPUI_SHELL_STANDARD_H_

#include "base.h"
#include "base/compression.h"

namespace gpui::shell {

constexpr int kStandardDataLimit = 64 * 1024 * 1024;

void Sha256(Str data, uint8_t digest[32]);
bool SecureRandom(uint8_t* bytes, int count);
// Linux and Android only (urandom_inotify.cpp): fills bytes[offset, count)
// from /dev/urandom. True once every byte is filled.
bool SecureRandomFromUrandom(uint8_t* bytes, int offset, int count);

// A raw DEFLATE stream: no zlib or gzip wrapper. What a zip method-8 entry
// holds. `output` is owned.
using base::ZlibDeflate;
using base::ZlibInflate;
using base::ZlibInflateRaw;

} // namespace gpui::shell
#endif // GPUI_SHELL_STANDARD_H_
