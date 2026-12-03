/* Draw page 0x76 (foreground guides/favorites) after pause/menu veils on layer 16.
 * The sole mutation is the reserved eight-byte slot in this native draw invocation.
 * No active-vector, input-priority, page-layer or global state is changed here. */
#include <stdint.h>
#define EXPORT __attribute__((visibility("default"), used))
static int pointer(uintptr_t p) { return p && !(p & 7) && p < (UINT64_C(1) << 40); }
static uintptr_t ptr(uintptr_t p, unsigned o) { return *(const uintptr_t *)(p + o); }
static uint32_t word(uintptr_t p, unsigned o) { return *(const uint32_t *)(p + o); }
EXPORT int mk8_v3_ui_defer(uintptr_t page, uintptr_t context, uintptr_t stack,
                         uintptr_t registry, uint32_t layer) {
    if (layer != 16 || !pointer(page) || !pointer(registry) || !pointer(stack)
        || (stack & 15) || context != stack + 8 || ptr(stack, 0)
        || ptr(page, 0x20) != registry || word(page, 0xa0) != 0x76
        || *(const uint8_t *)(page + 0xdc) != 16) return 0;
    uint32_t count = word(registry, 0xb50);
    uintptr_t array = ptr(registry, 0xb58);
    if (!count || count > 160 || !pointer(array)) return 0;
    int menu = 0, member = 0;
    for (uint32_t i = 0; i < count; ++i) {
        uintptr_t item = ptr(array, i * 8);
        if (!pointer(item)) return 0;
        if (item == page) member = 1;
        if ((word(item, 0xa0) == 0x72 || word(item, 0xa0) == 0x6f)
            && ptr(item, 0x20) == registry
            && *(const uint8_t *)(item + 0xdc) == 16) menu = 1;
    }
    if (!menu || !member) return 0;
    *(uintptr_t *)stack = page;
    return 1;
}
