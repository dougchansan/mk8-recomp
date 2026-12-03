/* SPDX-License-Identifier: MIT */
/* C8 (M5b race-binding fixes F1..F5): four stubs, all inert unless the player index or the D-map
 * index is 4 or more (and, for F2 and F3, 5 <= R <= 8 in the character-select scene class).
 *
 * F1  mk8_hook_bind_dmap_store, a BL replacing the native instruction at the five D-map store
 *     sites 0x879314 0x8793C8 0x879B68 0x879ED0 0x87BE24 (x19 = manager, x12 = manager + 4*idx).
 *     Index 0..3 replays the store; index 4..7 goes to the module sidecar D_hi[idx-4]; 8 and up
 *     is dropped. Native D[4..7] would overwrite P[0..3] (mgr+0x18C..): P is never clobbered.
 *     The site is mid-function, so x9 x10 x13 x14 and NZCV are saved; only x30 is lost, and the
 *     function saves x30 in its frame (listing check in tools/test_c8_binding.py).
 * F2  mk8_hook_bind_loop_bound, a BL replacing the native instruction at 0x4BAF8C (loop bound of
 *     the kind-0 marking loop); mk8_hook_bind_getter, a BL replacing the native instruction at 0x4BAFB8.
 * F3  mk8_hook_bind_setkind, a BL replacing the native instruction (SetKind) at 0x4BAFC8: for p >= 4 the
 *     four id setters run for the record first, then the native SetKind is tail-branched.
 *
 * The last three sites are call replacements, so the caller-saved registers are dead there. This
 * object is linked after every other hook object so that no existing stub moves. */
#include "c8_layout.h"
#include "orig_words.h"
.section .text.hooks,"ax",%progbits

/* Publish the block header on the first counted event. blk and t are register numbers. */
.macro MK8_BIND_INIT blk, t
    ldr  x\t, [x\blk, #MK8_BIND_MAGIC]
    cbnz x\t, 9f
    mov  x\t, #0x4431
    movk x\t, #0x494e, lsl #16
    movk x\t, #0x3842, lsl #32
    movk x\t, #0x4d4b, lsl #48
    str  x\t, [x\blk, #MK8_BIND_MAGIC]
    mov  w\t, #MK8_BIND_VERSION
    str  w\t, [x\blk, #MK8_BIND_VERSION_OFF]
9:
.endm

.balign 4
.global mk8_hook_bind_dmap_store
.type mk8_hook_bind_dmap_store,%function
mk8_hook_bind_dmap_store:
    stp  x9, x10, [sp, #-48]!
    stp  x13, x14, [sp, #16]
    mrs  x10, nzcv
    str  x10, [sp, #32]
    sub  x9, x12, x19
    cmp  x9, #16
    b.hs 2f
    ldr  x10, [sp, #32]
    msr  nzcv, x10
    ldp  x13, x14, [sp, #16]
    ldp  x9, x10, [sp], #48
    .inst MK8_ORIG_879314
    ret
2:
    adr  x13, mk8_bind
    MK8_BIND_INIT 13, 14
    lsr  x9, x9, #2
    str  w9, [x13, #MK8_BIND_DMAP_LAST_IDX]
    str  w11, [x13, #MK8_BIND_DMAP_LAST_VAL]
    str  x30, [x13, #MK8_BIND_DMAP_LAST_LR]
    cmp  x9, #8
    b.hs 5f
    sub  w10, w9, #4
    add  x14, x13, x10, lsl #3
    ldr  x9, [x14, #MK8_BIND_DMAP_HI_WRITES]
    add  x9, x9, #1
    str  x9, [x14, #MK8_BIND_DMAP_HI_WRITES]
    add  x14, x13, x10, lsl #2
    str  w11, [x14, #MK8_BIND_DMAP_HI]
    mov  w9, #1
    lsl  w9, w9, w10
    cbz  w10, 4f
    ldr  w14, [x13, #MK8_BIND_DMAP_HI_MASK]
    orr  w9, w9, w14
4:
    str  w9, [x13, #MK8_BIND_DMAP_HI_MASK]
    b    6f
5:
    ldr  x9, [x13, #MK8_BIND_DMAP_DROPPED]
    add  x9, x9, #1
    str  x9, [x13, #MK8_BIND_DMAP_DROPPED]
6:
    ldr  x10, [sp, #32]
    msr  nzcv, x10
    ldp  x13, x14, [sp, #16]
    ldp  x9, x10, [sp], #48
    ret
.size mk8_hook_bind_dmap_store, . - mk8_hook_bind_dmap_store

/* In: x19 = scene. Out: w25 = the loop bound. The previous instruction is a call, so x0..x17 are
 * dead; the C helper preserves x19..x28. */
.balign 4
.global mk8_hook_bind_loop_bound
.type mk8_hook_bind_loop_bound,%function
mk8_hook_bind_loop_bound:
    stp  x29, x30, [sp, #-16]!
    mov  x29, sp
    ldr  w1, [x19, #0x8c0]
    mov  x0, x19
    bl   mk8_bind_loop_bound
    mov  w25, w0
    ldp  x29, x30, [sp], #16
    ret
.size mk8_hook_bind_loop_bound, . - mk8_hook_bind_loop_bound

/* In: w0 = player index. Counts 4..7, then tail-branches to mk8_extended_get_handle, which serves
 * 4..7 from the sidecar descriptors (id p + 1) and delegates every other index to 0x8CF66C. */
.balign 4
.global mk8_hook_bind_getter
.type mk8_hook_bind_getter,%function
mk8_hook_bind_getter:
    sub  w9, w0, #4
    cmp  w9, #4
    b.hs 1f
    adr  x10, mk8_bind
    MK8_BIND_INIT 10, 11
    add  x11, x10, x9, lsl #3
    ldr  x12, [x11, #MK8_BIND_GETTER_REROUTES]
    add  x12, x12, #1
    str  x12, [x11, #MK8_BIND_GETTER_REROUTES]
    str  w0, [x10, #MK8_BIND_GETTER_LAST_P]
1:
    b    mk8_extended_get_handle
.size mk8_hook_bind_getter, . - mk8_hook_bind_getter

/* In: w0 = record index (0x8CE550), x1 = &kind, x21 = p, x19 = scene. Indices below 4 branch
 * straight to SetKind with nothing touched. Otherwise mk8_bind_commit(rec, p, scene) runs first
 * (the id setters, guarded); x0 and x1 come back unchanged for the native call. */
.balign 4
.global mk8_hook_bind_setkind
.type mk8_hook_bind_setkind,%function
mk8_hook_bind_setkind:
    lsr  w9, w21, #2
    cbz  w9, 1f
    stp  x29, x30, [sp, #-32]!
    mov  x29, sp
    stp  x0, x1, [sp, #16]
    mov  w1, w21
    mov  x2, x19
    bl   mk8_bind_commit
    ldp  x0, x1, [sp, #16]
    ldp  x29, x30, [sp], #32
1:
.global mk8_hook_bind_setkind_native
mk8_hook_bind_setkind_native:
    .word 0x14000000
.size mk8_hook_bind_setkind, . - mk8_hook_bind_setkind
