// NX_RES_TRACE=1: each new shape the replay draws into, copies or uploads, once (nvn_res_scale.h).
// It looks at every draw: five players fell from 60 to 56 fps with it, so never measure speed with it on.
#include "nvn_res_trace.h"

#include <cstdio>
#include <set>
#include <string>

#include "nvn_draw_state.h"

namespace nx::nvn::res {

namespace {
bool fresh(const std::string& line) {
    static std::set<std::string> seen;
    return seen.size() < 4000 && seen.insert(line).second;
}
std::string shape(uint64_t texture, uint32_t level) {
    const Texture* t = get<Texture>(texture);
    if (!t) return "-";
    char b[128];
    std::snprintf(b, sizeof b, "%ux%ux%u/%u f%x t%u s%u g%x L%u", t->width, t->height, t->depth, t->levels, t->format,
                  t->target, t->samples, t->flags, level);
    return b;
}
void note(const std::string& line) {
    if (fresh(line)) log("res: frame %llu %s", (unsigned long long)g_frame.load(), line.c_str());
}
}  // namespace

void trace_draw(const Targets& t) {
    const auto& s = replay::g_state;
    std::string line = "draw";
    for (uint32_t k = 0; k < t.color_count; k++) line += " c[" + shape(t.colors[k], t.views.level[k]) + "]";
    line += " z[" + shape(t.depth, t.views.level[8]) + "]";
    char b[96];
    std::snprintf(b, sizeof b, " vp %d,%d %dx%d sc %d,%d %dx%d", s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3],
                  s.scissor[0], s.scissor[1], s.scissor[2], s.scissor[3]);
    note(line + b);
}

void trace_copy(uint64_t src, uint32_t src_level, const int32_t* from, uint64_t dst, uint32_t dst_level, const int32_t* to) {
    char b[128];
    std::snprintf(b, sizeof b, " %d,%d %dx%d -> %d,%d %dx%d", from[0], from[1], from[3], from[4], to[0], to[1], to[3], to[4]);
    note("copy " + shape(src, src_level) + " -> " + shape(dst, dst_level) + b);
}

void trace_upload(uint64_t texture, const char* what) {
    const Texture* t = get<Texture>(texture);
    if (t && t->width >= 64 && t->height >= 64) note(std::string(what) + " " + shape(texture, 0));
}

}  // namespace nx::nvn::res