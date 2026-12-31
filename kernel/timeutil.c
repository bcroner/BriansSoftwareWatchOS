#include "timeutil.h"

/* Unix seconds to proleptic Gregorian date (era/day-of-era method). */
void time_from_unix(int64_t t, datetime_t *out) {
    int64_t days = t / 86400;
    int rem = (int)(t % 86400);
    if (rem < 0) { rem += 86400; days--; }

    out->hour = rem / 3600;
    out->minute = rem / 60 % 60;
    out->second = rem % 60;
    out->weekday = (int)(((days + 4) % 7 + 7) % 7);

    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int doe = (int)(z - era * 146097);
    int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int mp = (5 * doy + 2) / 153;
    out->day = doy - (153 * mp + 2) / 5 + 1;
    out->month = mp < 10 ? mp + 3 : mp - 9;
    out->year = (int)(yoe + era * 400) + (out->month <= 2);
}
