/* Timer, idle, real-time clock, power-off and fault reporting for QEMU 'virt'
 * (GICv2, ARM generic timer, PL031 RTC, PSCI over HVC). */
#include "platform.h"
#include "uart.h"

#define GICD_CTLR       ((volatile uint32_t *)0x08000000ULL)
#define GICD_ISENABLER0 ((volatile uint32_t *)0x08000100ULL)
#define GICC_CTLR       ((volatile uint32_t *)0x08010000ULL)
#define GICC_PMR        ((volatile uint32_t *)0x08010004ULL)
#define PL031_DR        ((volatile uint32_t *)0x09010000ULL)

#define VTIMER_PPI 27u

static uint64_t cntfrq;

static inline uint64_t counter(void) {
    uint64_t v;
    __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(v));
    return v;
}

void plat_init(void) {
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(cntfrq));
    /* The timer interrupt is routed to the CPU but left masked in PSTATE:
     * it never vectors, it only wakes WFI. */
    *GICD_ISENABLER0 = 1u << VTIMER_PPI;
    *GICD_CTLR = 1;
    *GICC_PMR = 0xFF;
    *GICC_CTLR = 1;
}

uint64_t plat_ms(void) {
    uint64_t c = counter();
    return c / cntfrq * 1000 + c % cntfrq * 1000 / cntfrq;
}

void plat_delay_ns(uint32_t ns) {
    uint64_t deadline = counter() + cntfrq * ns / 1000000000u;
    while (counter() < deadline) {}
}

void plat_sleep_ms(uint32_t ms) {
    uint64_t deadline = counter() + cntfrq * ms / 1000;
    __asm__ volatile("msr cntv_cval_el0, %0; msr cntv_ctl_el0, %1; isb"
                     :: "r"(deadline), "r"(1ULL));
    while (counter() < deadline) __asm__ volatile("dsb sy; wfi");
    __asm__ volatile("msr cntv_ctl_el0, xzr; isb");
}

uint32_t plat_rtc_seconds(void) {
    return *PL031_DR;
}

void plat_power_off(void) {
    register uint64_t x0 __asm__("x0") = 0x84000008u; /* PSCI SYSTEM_OFF */
    __asm__ volatile("hvc #0" : "+r"(x0) :: "x1", "x2", "x3", "memory");
    uart_puts("[WatchOS] PSCI power-off unavailable, halting\n");
    for (;;) __asm__ volatile("wfe");
}

static void put_hex(const char *name, uint64_t v) {
    uart_puts(name);
    for (int s = 60; s >= 0; s -= 4) uart_putc("0123456789abcdef"[(v >> s) & 15]);
}

void exception_report(uint64_t kind, uint64_t esr, uint64_t elr, uint64_t far) {
    put_hex("\n[PANIC] exception vector=", kind);
    put_hex(" esr=", esr);
    put_hex(" elr=", elr);
    put_hex(" far=", far);
    uart_puts("\n");
}
