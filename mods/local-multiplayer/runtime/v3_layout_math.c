/* SPDX-License-Identifier: MIT */
/* V3-layout float arithmetic (runtime/v3_layout.c), linked after every other object so that no earlier text entry moves.
 *
 * The only module code with FP instructions after the CS2 helpers. It is reached from the V3-layout stub, which sits on a
 * call boundary (0x147FD8's native instruction), so the caller-saved FP registers are dead there; d8..d15 are saved by the
 * compiler. No literal constants: the float values come from memory, so nothing joins the module's earlier rodata. */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))

static inline float root_sqrt(float v) {
    float r;
    __asm__("fsqrt %s0, %s1" : "=w"(r) : "w"(v));
    return r;
}

/* The lower-half stand of a view whose upper stand is at the origin: cam and up are the view camera's position and up axis
 * (3 floats each), k is K as float bits. out: the position -K |cam| up (3 floats) and |cam|. */
EXPORT void mk8_v3l_lower(const float *cam, const float *up, const float *k, float *out) {
    float dist = root_sqrt(cam[0] * cam[0] + cam[1] * cam[1] + cam[2] * cam[2]), kk = *k * dist;
    out[0] = -kk * up[0];
    out[1] = -kk * up[1];
    out[2] = -kk * up[2];
    out[3] = dist;
}
