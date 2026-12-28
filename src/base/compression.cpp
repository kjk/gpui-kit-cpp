#include "base/compression.h"

#include <string.h>

namespace base {

constexpr int kCompressionLimit = 64 * 1024 * 1024;

static void CompressionError(Str* error, Str message) {
    if (!error) return;
    StrFree(*error);
    *error = message.s ? StrDup(message) : Str{};
}

static uint32_t Adler32(Str data) {
    uint32_t a = 1, b = 0;
    for (int i = 0; i < len(data); i++) {
        a = (a + (uint8_t)data.s[i]) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}

static uint32_t Crc32(Str data) {
    uint32_t crc = 0xffffffffu;
    for (int i = 0; i < len(data); i++) {
        crc ^= (uint8_t)data.s[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xedb88320u & (uint32_t)-(int)(crc & 1));
        }
    }
    return ~crc;
}

static void AppendLittle16(StrBuilder* out, uint16_t value) {
    out->AppendChar((char)value);
    out->AppendChar((char)(value >> 8));
}

static void AppendLittle32(StrBuilder* out, uint32_t value) {
    out->AppendChar((char)value);
    out->AppendChar((char)(value >> 8));
    out->AppendChar((char)(value >> 16));
    out->AppendChar((char)(value >> 24));
}

static void AppendBig32(StrBuilder* out, uint32_t value) {
    out->AppendChar((char)(value >> 24));
    out->AppendChar((char)(value >> 16));
    out->AppendChar((char)(value >> 8));
    out->AppendChar((char)value);
}

static bool DeflateStored(Str input, StrBuilder* out) {
    int offset = 0;
    do {
        int count = len(input) - offset;
        if (count > 65535) count = 65535;
        bool final = offset + count == len(input);
        out->AppendChar(final ? 1 : 0);
        AppendLittle16(out, (uint16_t)count);
        AppendLittle16(out, (uint16_t)~count);
        out->Append(Str(input.s ? input.s + offset : "", count));
        offset += count;
    } while (offset < len(input));
    return true;
}

bool ZlibDeflate(Str input, bool gzip, Str* output, Str* error) {
    if (output) {
        StrFree(*output);
        *output = {};
    }
    CompressionError(error, {});
    if (len(input) < 0 || len(input) > kCompressionLimit) {
        CompressionError(error,
                         StrL("compression input exceeds the 64 MiB limit"));
        return false;
    }
    StrBuilder encoded;
    if (gzip) {
        const uint8_t header[10] = {0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 255};
        encoded.Append(Str((const char*)header, 10));
    } else {
        encoded.AppendChar(0x78);
        encoded.AppendChar(0x01);
    }
    DeflateStored(input, &encoded);
    if (gzip) {
        AppendLittle32(&encoded, Crc32(input));
        AppendLittle32(&encoded, (uint32_t)len(input));
    } else {
        AppendBig32(&encoded, Adler32(input));
    }
    if (output) *output = encoded.TakeStr();
    return true;
}

struct BitReader {
    const uint8_t* bytes = nullptr;
    int length = 0;
    int offset = 0;
    uint32_t bits = 0;
    int count = 0;

    bool Read(int wanted, uint32_t* value) {
        while (count < wanted) {
            if (offset >= length) return false;
            bits |= (uint32_t)bytes[offset++] << count;
            count += 8;
        }
        *value = wanted == 0 ? 0 : bits & ((1u << wanted) - 1u);
        bits >>= wanted;
        count -= wanted;
        return true;
    }

    void Align() {
        bits = 0;
        count = 0;
    }
};

struct Huffman {
    uint16_t counts[16] = {};
    uint16_t symbols[320] = {};
};

static bool BuildHuffman(Huffman* table, const uint8_t* lengths, int count) {
    uint16_t offsets[16] = {};
    for (int i = 0; i < count; i++) {
        if (lengths[i] > 15) return false;
        table->counts[lengths[i]]++;
    }
    if (table->counts[0] == count) return false;
    int left = 1;
    for (int bits = 1; bits <= 15; bits++) {
        left = (left << 1) - table->counts[bits];
        if (left < 0) return false;
    }
    offsets[1] = 0;
    for (int bits = 1; bits < 15; bits++) {
        offsets[bits + 1] = offsets[bits] + table->counts[bits];
    }
    for (int symbol = 0; symbol < count; symbol++) {
        int length = lengths[symbol];
        if (length) table->symbols[offsets[length]++] = (uint16_t)symbol;
    }
    return true;
}

static int DecodeSymbol(BitReader* reader, const Huffman& table) {
    uint32_t code = 0;
    int first = 0, index = 0;
    for (int length = 1; length <= 15; length++) {
        uint32_t bit = 0;
        if (!reader->Read(1, &bit)) return -1;
        code |= bit;
        int count = table.counts[length];
        if ((int)code < first + count) {
            return table.symbols[index + ((int)code - first)];
        }
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return -1;
}

static bool FixedTables(Huffman* literals, Huffman* distances) {
    uint8_t litLengths[288];
    uint8_t distLengths[32];
    for (int i = 0; i <= 143; i++) litLengths[i] = 8;
    for (int i = 144; i <= 255; i++) litLengths[i] = 9;
    for (int i = 256; i <= 279; i++) litLengths[i] = 7;
    for (int i = 280; i < 288; i++) litLengths[i] = 8;
    memset(distLengths, 5, sizeof(distLengths));
    return BuildHuffman(literals, litLengths, 288) &&
           BuildHuffman(distances, distLengths, 32);
}

static bool DynamicTables(BitReader* reader, Huffman* literals,
                          Huffman* distances) {
    static const uint8_t order[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                      11, 4,  12, 3, 13, 2, 14, 1, 15};
    uint32_t hlit = 0, hdist = 0, hclen = 0;
    if (!reader->Read(5, &hlit) || !reader->Read(5, &hdist) ||
        !reader->Read(4, &hclen))
        return false;
    int literalCount = (int)hlit + 257;
    int distanceCount = (int)hdist + 1;
    int codeCount = (int)hclen + 4;
    uint8_t codeLengths[19] = {};
    for (int i = 0; i < codeCount; i++) {
        uint32_t length = 0;
        if (!reader->Read(3, &length)) return false;
        codeLengths[order[i]] = (uint8_t)length;
    }
    Huffman codes;
    if (!BuildHuffman(&codes, codeLengths, 19)) return false;
    uint8_t lengths[320] = {};
    int total = literalCount + distanceCount;
    int at = 0;
    while (at < total) {
        int symbol = DecodeSymbol(reader, codes);
        if (symbol >= 0 && symbol <= 15) {
            lengths[at++] = (uint8_t)symbol;
            continue;
        }
        uint32_t extra = 0;
        int repeat = 0;
        uint8_t value = 0;
        if (symbol == 16 && at > 0) {
            if (!reader->Read(2, &extra)) return false;
            repeat = (int)extra + 3;
            value = lengths[at - 1];
        } else if (symbol == 17) {
            if (!reader->Read(3, &extra)) return false;
            repeat = (int)extra + 3;
        } else if (symbol == 18) {
            if (!reader->Read(7, &extra)) return false;
            repeat = (int)extra + 11;
        } else {
            return false;
        }
        if (repeat > total - at) return false;
        while (repeat-- > 0) lengths[at++] = value;
    }
    if (lengths[256] == 0) return false;
    return BuildHuffman(literals, lengths, literalCount) &&
           BuildHuffman(distances, lengths + literalCount, distanceCount);
}

static bool AppendOutput(Vec<uint8_t>* output, uint8_t value, int maxOut,
                         bool* hitLimit) {
    if (len(output) >= maxOut) {
        if (hitLimit) *hitLimit = true;
        return false;
    }
    return VecAppend(*output, value);
}

static bool InflateCodes(BitReader* reader, const Huffman& literals,
                         const Huffman& distances, Vec<uint8_t>* output,
                         int maxOut, bool* hitLimit) {
    static const uint16_t lengthBase[29] = {
        3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
        31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t lengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1,
                                            1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
                                            4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t distanceBase[30] = {
        1,    2,    3,    4,    5,    7,    9,    13,    17,    25,
        33,   49,   65,   97,   129,  193,  257,  385,   513,   769,
        1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const uint8_t distanceExtra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
        6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
        int symbol = DecodeSymbol(reader, literals);
        if (symbol < 0) return false;
        if (symbol < 256) {
            if (!AppendOutput(output, (uint8_t)symbol, maxOut, hitLimit))
                return false;
            continue;
        }
        if (symbol == 256) return true;
        if (symbol < 257 || symbol > 285) return false;
        int lengthIndex = symbol - 257;
        uint32_t extra = 0;
        if (!reader->Read(lengthExtra[lengthIndex], &extra)) return false;
        int length = lengthBase[lengthIndex] + (int)extra;
        int distanceSymbol = DecodeSymbol(reader, distances);
        if (distanceSymbol < 0 || distanceSymbol >= 30) return false;
        if (!reader->Read(distanceExtra[distanceSymbol], &extra)) return false;
        int distance = distanceBase[distanceSymbol] + (int)extra;
        if (distance <= 0 || distance > len(output)) return false;
        if (length > maxOut - len(output)) {
            if (hitLimit) *hitLimit = true;
            return false;
        }
        for (int i = 0; i < length; i++) {
            uint8_t byte = (*output)[len(output) - distance];
            if (!VecAppend(*output, byte)) return false;
        }
    }
}

static bool InflateRaw(const uint8_t* bytes, int length, Vec<uint8_t>* output,
                       int* consumed, int maxOut, bool* hitLimit) {
    BitReader reader = {bytes, length};
    bool final = false;
    while (!final) {
        uint32_t finalBit = 0, type = 0;
        if (!reader.Read(1, &finalBit) || !reader.Read(2, &type)) return false;
        final = finalBit != 0;
        if (type == 0) {
            reader.Align();
            if (reader.offset + 4 > reader.length) return false;
            int count = reader.bytes[reader.offset] |
                        (reader.bytes[reader.offset + 1] << 8);
            int inverted = reader.bytes[reader.offset + 2] |
                           (reader.bytes[reader.offset + 3] << 8);
            reader.offset += 4;
            if (((count ^ inverted) & 0xffff) != 0xffff ||
                count > reader.length - reader.offset)
                return false;
            if (count > maxOut - len(output)) {
                if (hitLimit) *hitLimit = true;
                return false;
            }
            for (int i = 0; i < count; i++) {
                if (!VecAppend(*output, reader.bytes[reader.offset + i]))
                    return false;
            }
            reader.offset += count;
        } else if (type == 1 || type == 2) {
            Huffman literals, distances;
            bool ok = type == 1 ? FixedTables(&literals, &distances)
                                : DynamicTables(&reader, &literals, &distances);
            if (!ok || !InflateCodes(&reader, literals, distances, output,
                                     maxOut, hitLimit))
                return false;
        } else {
            return false;
        }
    }
    if (consumed) *consumed = reader.offset;
    return true;
}

static uint32_t ReadLittle32(const uint8_t* value) {
    return value[0] | ((uint32_t)value[1] << 8) | ((uint32_t)value[2] << 16) |
           ((uint32_t)value[3] << 24);
}

bool ZlibInflate(Str input, bool gzip, Str* output, Str* error, int maxOutput) {
    if (output) {
        StrFree(*output);
        *output = {};
    }
    CompressionError(error, {});
    if (!input.s || len(input) < (gzip ? 18 : 6) ||
        len(input) > kCompressionLimit) {
        CompressionError(
            error,
            StrL("compressed input is invalid or exceeds the 64 MiB limit"));
        return false;
    }
    const uint8_t* bytes = (const uint8_t*)input.s;
    int start = 0, trailer = 4;
    if (gzip) {
        if (bytes[0] != 0x1f || bytes[1] != 0x8b || bytes[2] != 8 ||
            (bytes[3] & 0xe0) != 0) {
            CompressionError(error, StrL("invalid gzip header"));
            return false;
        }
        uint8_t flags = bytes[3];
        start = 10;
        if (flags & 4) {
            if (start + 2 > len(input) - 8) {
                CompressionError(error, StrL("invalid gzip extra field"));
                return false;
            }
            int extra = bytes[start] | (bytes[start + 1] << 8);
            start += 2 + extra;
        }
        auto skipTerminated = [&] {
            while (start < len(input) - 8) {
                if (bytes[start++] == 0) return true;
            }
            return false;
        };
        if (((flags & 8) && !skipTerminated()) ||
            ((flags & 16) && !skipTerminated())) {
            CompressionError(error, StrL("unterminated gzip name or comment"));
            return false;
        }
        if (flags & 2) start += 2;
        trailer = 8;
    } else {
        int header = (bytes[0] << 8) | bytes[1];
        if ((bytes[0] & 15) != 8 || (bytes[0] >> 4) > 7 || header % 31 != 0 ||
            (bytes[1] & 32) != 0) {
            CompressionError(error, StrL("invalid zlib header"));
            return false;
        }
        start = 2;
    }
    if (start < 0 || start > len(input) - trailer) {
        CompressionError(error, StrL("compressed header exceeds its input"));
        return false;
    }
    Vec<uint8_t> decoded;
    int consumed = 0;
    int compressedLength = len(input) - start - trailer;
    int maxOut = kCompressionLimit;
    if (maxOutput >= 0 && maxOutput < maxOut) maxOut = maxOutput;
    bool hitLimit = false;
    bool ok = InflateRaw(bytes + start, compressedLength, &decoded, &consumed,
                         maxOut, &hitLimit) &&
              consumed == compressedLength;
    if (!ok) {
        CompressionError(
            error, hitLimit ? StrL("output exceeds maxOutputLength")
                            : StrL("invalid or oversized DEFLATE stream"));
        VecReset(decoded);
        return false;
    }
    Str decodedText((const char*)decoded.els, len(decoded));
    const uint8_t* check = bytes + len(input) - trailer;
    if (gzip) {
        ok = ReadLittle32(check) == Crc32(decodedText) &&
             ReadLittle32(check + 4) == (uint32_t)len(decoded);
    } else {
        ok = ReadBigEndian32(check) == Adler32(decodedText);
    }
    if (!ok) {
        CompressionError(error,
                         StrL("compressed stream checksum does not match"));
        return false;
    }
    if (output) {
        char* result = (char*)Alloc(nullptr, len(decoded) + 1);
        if (!result) {
            CompressionError(error,
                             StrL("allocating decompressed data failed"));
            return false;
        }
        if (len(decoded)) memcpy(result, decoded.els, (size_t)len(decoded));
        result[len(decoded)] = 0;
        *output = Str(result, len(decoded));
    }
    return true;
}

bool ZlibInflateRaw(Str input, Str* output, Str* error) {
    if (output) {
        StrFree(*output);
        *output = {};
    }
    CompressionError(error, {});
    if (!input.s || len(input) < 0 || len(input) > kCompressionLimit) {
        CompressionError(
            error,
            StrL("compressed input is invalid or exceeds the 64 MiB limit"));
        return false;
    }
    Vec<uint8_t> decoded;
    int consumed = 0;
    bool ok = InflateRaw((const uint8_t*)input.s, len(input), &decoded,
                         &consumed, kCompressionLimit, nullptr) &&
              consumed == len(input);
    if (!ok) {
        CompressionError(error, StrL("invalid or oversized DEFLATE stream"));
        VecReset(decoded);
        return false;
    }
    if (output) {
        char* result = (char*)Alloc(nullptr, len(decoded) + 1);
        if (!result) {
            CompressionError(error,
                             StrL("allocating decompressed data failed"));
            VecReset(decoded);
            return false;
        }
        if (len(decoded)) memcpy(result, decoded.els, (size_t)len(decoded));
        result[len(decoded)] = 0;
        *output = Str(result, len(decoded));
    }
    VecReset(decoded);
    return true;
}

} // namespace base
