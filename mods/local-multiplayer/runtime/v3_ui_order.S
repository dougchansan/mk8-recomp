/* Three BL hooks inside native 0x8CE104. Its frame is 0x60 bytes; [sp] is
 * unused, context is [sp+8..0x2f], saved registers occupy [sp+0x30..0x5f]. */
#include "orig_words.h"
.section .text.hooks,"ax",%progbits
.balign 4
.global mk8_hook_v3_ui_init
.type mk8_hook_v3_ui_init,%function
mk8_hook_v3_ui_init:
    .inst MK8_ORIG_8CE11C // original 0x8CE11C
    str xzr, [sp]       // invocation-local deferred page
    ret
.size mk8_hook_v3_ui_init, . - mk8_hook_v3_ui_init

.balign 4
.global mk8_hook_v3_ui_dispatch
.type mk8_hook_v3_ui_dispatch,%function
mk8_hook_v3_ui_dispatch:
    sub sp, sp, #0x30
    stp x0, x1, [sp]
    stp x8, x30, [sp, #0x10]
    add x2, sp, #0x30
    mov x3, x19
    mov w4, w20
    bl mk8_v3_ui_defer
    cmp w0, #0
    ldp x0, x1, [sp]
    ldp x8, x30, [sp, #0x10]
    add sp, sp, #0x30
    b.ne 1f
    br x8               // original callback returns to native 0x8CE180
1:  ret
.size mk8_hook_v3_ui_dispatch, . - mk8_hook_v3_ui_dispatch

.balign 4
.global mk8_hook_v3_ui_flush
.type mk8_hook_v3_ui_flush,%function
mk8_hook_v3_ui_flush:
    sub sp, sp, #0x20
    str x30, [sp]
    ldr x0, [sp, #0x20]
    .inst MK8_ORIG_8CE11C // clear before callback, including nested draw calls
    cbz x0, 1f
    add x1, sp, #0x28
    .inst MK8_ORIG_8CE170
    .inst MK8_ORIG_8CE174
    .inst MK8_ORIG_8CE17C
1:  ldr x16, [sp]
    add sp, sp, #0x20
    .inst MK8_ORIG_8CE18C // original 0x8CE18C
    br x16                  // resume remaining native epilogue, not caller LR
.size mk8_hook_v3_ui_flush, . - mk8_hook_v3_ui_flush
