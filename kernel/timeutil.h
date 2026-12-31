#ifndef TIMEUTIL_H
#define TIMEUTIL_H

#include <stdint.h>

typedef struct {
    int year, month, day;    /* month 1-12, day 1-31 */
    int hour, minute, second;
    int weekday;             /* 0 = Sunday */
} datetime_t;

void time_from_unix(int64_t t, datetime_t *out);

#endif
