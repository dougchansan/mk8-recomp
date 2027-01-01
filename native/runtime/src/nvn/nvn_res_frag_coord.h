// NX_RES_SCALE: a fragment shader that turns gl_FragCoord.xy into a texture coordinate with the size the game has in
// mind gets it in the game's pixels. One of the game's 9500 fragment shaders does; the rest read only its w.
#pragma once
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

namespace nx::nvn::res {

// False, with `out` empty: nothing reads x or y, or in a form not known here (`unknown` set).
inline bool patch_frag_coord(const std::vector<uint32_t>& in, float x, float y, std::vector<uint32_t>& out, bool* unknown = nullptr) {
    out.clear();
    if (unknown) *unknown = false;
    if (in.size() < 5 || in[0] != 0x07230203) return false;
    uint32_t coord = 0, float_type = 0;
    std::map<uint32_t, uint32_t> constants, axis;  // id -> word; pointer -> 0 x, 1 y
    bool reads = false;
    for (size_t at = 5; at < in.size();) {
        const uint32_t n = in[at] >> 16, op = in[at] & 0xffff, *a = &in[at + 1];
        if (!n || n > in.size() - at) return false;
        if (op == 71 && n >= 4 && a[1] == 11 && a[2] == 15) coord = a[0];            // OpDecorate BuiltIn FragCoord
        if (op == 22 && n == 3 && a[1] == 32) float_type = a[0];                     // OpTypeFloat 32
        if (op == 43 && n == 4) constants[a[1]] = a[2];                              // OpConstant
        if (op == 65 && n == 5 && coord && a[2] == coord && constants.count(a[3]) && constants[a[3]] < 2)
            axis[a[1]] = constants[a[3]];                                            // OpAccessChain to x or y
        if (op == 61 && n >= 4 && axis.count(a[2])) reads = true;                    // OpLoad
        if (op == 61 && n >= 4 && coord && a[2] == coord) {
            if (unknown) *unknown = true;
            return false;
        }
        at += n;
    }
    if (!reads || !float_type) return false;
    uint32_t next = in[3];
    const uint32_t factor[2] = {next, next + 1};
    next += 2;
    uint32_t bits[2];
    std::memcpy(&bits[0], &x, 4), std::memcpy(&bits[1], &y, 4);
    out.assign(in.begin(), in.begin() + 5);
    bool declared = false;
    for (size_t at = 5; at < in.size();) {
        const uint32_t n = in[at] >> 16, op = in[at] & 0xffff, *a = &in[at + 1];
        if (op == 54 && !declared) {  // before the first OpFunction
            for (int k = 0; k < 2; k++) out.insert(out.end(), {4u << 16 | 43u, float_type, factor[k], bits[k]});
            declared = true;
        }
        const size_t copy = out.size();
        out.insert(out.end(), in.begin() + at, in.begin() + at + n);
        if (op == 61 && axis.count(a[2])) {
            out[copy + 2] = next;
            out.insert(out.end(), {5u << 16 | 133u, a[0], a[1], next, factor[axis[a[2]]]});  // OpFMul
            next++;
        }
        at += n;
    }
    out[3] = next;
    return true;
}

}  // namespace nx::nvn::res