/* SPDX-License-Identifier: MIT */

/* The stock view stack selects the adjacent racer camera while X is held. */
static uintptr_t rear_camera_block(uintptr_t main, uintptr_t forward, uint32_t index) {
    uintptr_t pool = NATIVE(uintptr_t (*)(void), 0x8bd320)();
    uintptr_t locals = ok(pool) && index < u32_at(pool, 0x50) ? ptr_at(pool, 0x58) : 0;
    uintptr_t ctrl = ok(locals) ? ptr_at(locals, 8 * index) : 0;
    if (!ok(ctrl) || u32_at(ctrl, 0x768) != index || !(u32_at(ctrl, 0x4ec) & 0x200u)) {
        return forward;
    }
    uintptr_t rear = forward + 0x38;
    return ptr_at(rear, 0) == main + BLOCK_VT && u32_at(rear, 8) - 1u <= 1u ? rear : forward;
}
