// SPDX-License-Identifier: GPL-3.0-or-later
// The few Win32 calls the MK8D runtime files use, so they also build on Linux and macOS. On Windows this is just
// <windows.h> and <bcrypt.h>. Elsewhere: the process owns its only window (SDL), so the ownership checks reduce to a
// non-null handle; timers use the monotonic clock; SHA-256 is computed here (every caller compares the result with a
// pinned digest, so a wrong hash stops at boot) and random bytes come from the OS (getentropy, on Linux and macOS).
#pragma once
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#else
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sys/random.h>  // getentropy (Linux); macOS declares it here too
#include <unistd.h>
#include <unistd.h>

using HWND = void*;
using DWORD = uint32_t;
using ULONG = uint32_t;
using UCHAR = uint8_t;
using PUCHAR = uint8_t*;
using NTSTATUS = int32_t;
union LARGE_INTEGER { int64_t QuadPart; };

inline DWORD GetCurrentProcessId() { return DWORD(getpid()); }
inline bool IsWindow(HWND window) { return window != nullptr; }
inline bool IsWindowVisible(HWND window) { return window != nullptr; }
inline bool IsIconic(HWND) { return false; }
inline DWORD GetWindowThreadProcessId(HWND window, DWORD* process) {
    if (!window) return 0;
    if (process) *process = GetCurrentProcessId();
    return 1;
}
inline bool QueryPerformanceFrequency(LARGE_INTEGER* f) { f->QuadPart = 1000000000; return true; }
inline bool QueryPerformanceCounter(LARGE_INTEGER* c) {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    c->QuadPart = int64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
    return true;
}
inline void Sleep(DWORD ms) { usleep(useconds_t(ms) * 1000); }
inline int _putenv_s(const char* name, const char* value) {
    return *value ? setenv(name, value, 1) : unsetenv(name);
}

using BCRYPT_ALG_HANDLE = void*;
#define BCRYPT_SHA256_ALGORITHM "SHA256"
#define BCRYPT_USE_SYSTEM_PREFERRED_RNG 2u
namespace nx::win_compat {
inline void sha256(const uint8_t* data, size_t size, uint8_t out[32]) {
    static constexpr uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    auto rotr = [](uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
    auto block = [&](const uint8_t* p) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    };
    size_t full = size / 64;
    for (size_t i = 0; i < full; ++i) block(data + 64 * i);
    uint8_t tail[128] = {};
    const size_t rest = size % 64;
    if (rest) std::memcpy(tail, data + 64 * full, rest);
    tail[rest] = 0x80;
    const size_t tail_size = rest < 56 ? 64 : 128;
    const uint64_t bits = uint64_t(size) * 8;
    for (int i = 0; i < 8; ++i) tail[tail_size - 1 - i] = uint8_t(bits >> (8 * i));
    block(tail);
    if (tail_size == 128) block(tail + 64);
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 4; ++j) out[4 * i + j] = uint8_t(h[i] >> (24 - 8 * j));
}
}  // namespace nx::win_compat
inline NTSTATUS BCryptOpenAlgorithmProvider(BCRYPT_ALG_HANDLE* algorithm, const char* id, const void*, ULONG) {
    if (std::strcmp(id, BCRYPT_SHA256_ALGORITHM) != 0) return -1;
    static int sha256_provider;
    *algorithm = &sha256_provider;
    return 0;
}
inline NTSTATUS BCryptCloseAlgorithmProvider(BCRYPT_ALG_HANDLE, ULONG) { return 0; }
inline NTSTATUS BCryptHash(BCRYPT_ALG_HANDLE algorithm, const void*, ULONG, const uint8_t* input, ULONG input_size,
                           uint8_t* output, ULONG output_size) {
    if (!algorithm || output_size != 32) return -1;
    nx::win_compat::sha256(input, input_size, output);
    return 0;
}
inline NTSTATUS BCryptGenRandom(BCRYPT_ALG_HANDLE, uint8_t* buffer, ULONG size, ULONG) {
    for (ULONG done = 0; done < size;) {
        const ULONG n = size - done < 256 ? size - done : 256;  // getentropy's per-call limit
        if (getentropy(buffer + done, n) != 0) return -1;
        done += n;
    }
    return 0;
}
#endif
