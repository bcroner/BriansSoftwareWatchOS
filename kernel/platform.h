#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdint.h>

void     plat_init(void);
uint64_t plat_ms(void);              /* milliseconds, monotonic */
void     plat_delay_ns(uint32_t ns); /* busy-wait */
void     plat_sleep_ms(uint32_t ms); /* CPU idles in WFI */
uint32_t plat_rtc_seconds(void);     /* Unix time from the PL031 RTC */
void     plat_power_off(void);       /* PSCI SYSTEM_OFF */

#endif
