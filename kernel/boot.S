.section ".text.boot", "ax"
.global _start

_start:
    ldr x0, =_stack_top
    mov sp, x0

    /* Report faults on the UART instead of hanging silently. */
    ldr x0, =exception_vectors
    msr vbar_el1, x0
    isb

    ldr x1, =__bss_start
    ldr x2, =__bss_end
1:
    cmp x1, x2
    b.hs 2f
    str xzr, [x1], #8
    b 1b
2:
    bl kmain

.global halt
halt:
    wfe
    b halt

/* IRQs stay masked (the kernel polls and uses WFI), so any vector taken is fatal. */
.balign 0x800
exception_vectors:
    .irp kind, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    .balign 0x80
    mov x0, #\kind
    b exception_common
    .endr

exception_common:
    mrs x1, esr_el1
    mrs x2, elr_el1
    mrs x3, far_el1
    ldr x4, =_stack_top
    mov sp, x4
    bl exception_report
    b halt
