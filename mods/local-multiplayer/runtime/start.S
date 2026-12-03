/* SPDX-License-Identifier: MIT */
.section .text.start,"ax",%progbits
.global _start
.type _start,%function
_start:
    b 1f
    .word mod0 - _start
mod0:
    .ascii "MOD0"
    .word dynamic_table - mod0
    .word __bss_start - mod0
    .word __bss_end - mod0
    .word 0
    .word 0
    .word module_object - mod0
1:
    ret
