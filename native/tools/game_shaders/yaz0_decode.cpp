// SPDX-License-Identifier: MIT
// Yaz0 decoder for the offline shader inventory: yaz0_decode <image> <offset> <out>
// Reads a Yaz0 stream starting at <offset> in <image> (header: "Yaz0", u32 big-endian decompressed size, 8 reserved
// bytes) and writes the decompressed bytes to <out>. The compressed length need not be known: decoding stops when the
// declared size is produced.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 4) {
        std::fprintf(stderr, "usage: yaz0_decode <image> <offset> <out>\n");
        return 2;
    }
    FILE* in = std::fopen(argv[1], "rb");
    if (!in) return 3;
    const long long offset = std::strtoll(argv[2], nullptr, 10);
    if (_fseeki64(in, offset, SEEK_SET) != 0) return 4;
    uint8_t header[16];
    if (std::fread(header, 1, 16, in) != 16 || std::memcmp(header, "Yaz0", 4) != 0) return 5;
    const uint32_t size = uint32_t(header[4]) << 24 | uint32_t(header[5]) << 16 | uint32_t(header[6]) << 8 | header[7];
    if (size == 0 || size > (1u << 30)) return 6;
    std::vector<uint8_t> out(size);
    // Read generously: compressed data is at most size + size / 8 + 16 bytes.
    std::vector<uint8_t> src(size_t(size) + size / 8 + 64);
    const size_t have = std::fread(src.data(), 1, src.size(), in);
    std::fclose(in);
    size_t s = 0, d = 0;
    while (d < size) {
        if (s >= have) return 7;
        uint8_t code = src[s++];
        for (int bit = 7; bit >= 0 && d < size; bit--) {
            if (code & (1u << bit)) {
                if (s >= have) return 7;
                out[d++] = src[s++];
            } else {
                if (s + 1 >= have) return 7;
                const uint8_t b0 = src[s], b1 = src[s + 1];
                s += 2;
                size_t dist = ((b0 & 0x0F) << 8 | b1) + 1, len = b0 >> 4;
                if (len == 0) {
                    if (s >= have) return 7;
                    len = size_t(src[s++]) + 0x12;
                } else {
                    len += 2;
                }
                if (dist > d) return 8;
                for (size_t k = 0; k < len && d < size; k++, d++) out[d] = out[d - dist];
            }
        }
    }
    FILE* o = std::fopen(argv[3], "wb");
    if (!o) return 9;
    const bool ok = std::fwrite(out.data(), 1, out.size(), o) == out.size();
    return std::fclose(o) == 0 && ok ? 0 : 10;
}
