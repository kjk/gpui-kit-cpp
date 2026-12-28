#ifndef GPUI_BASE_COMPRESSION_H_
#define GPUI_BASE_COMPRESSION_H_

#include "base.h"

namespace base {

inline uint32_t ReadBigEndian32(const uint8_t* value) {
    return ((uint32_t)value[0] << 24) | ((uint32_t)value[1] << 16) |
           ((uint32_t)value[2] << 8) | value[3];
}

inline bool IsGzipEncoded(Str bytes) {
    return bytes.s && len(bytes) >= 2 && (uint8_t)bytes.s[0] == 0x1f &&
           (uint8_t)bytes.s[1] == 0x8b;
}

// Output and an optional diagnostic own their storage. Input and output are
// bounded at 64 MiB by the codec.
bool ZlibDeflate(Str input, bool gzip, Str* output, Str* error = nullptr);
// maxOutput below zero keeps the codec's own 64 MiB bound. A smaller bound
// stops the stream once the output would pass it.
bool ZlibInflate(Str input, bool gzip, Str* output, Str* error = nullptr,
                 int maxOutput = -1);
bool ZlibInflateRaw(Str input, Str* output, Str* error = nullptr);

} // namespace base
#endif // GPUI_BASE_COMPRESSION_H_
