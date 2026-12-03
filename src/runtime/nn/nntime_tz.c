/* nn::time calendar arithmetic and the tz code's conversions on a rule: UTC seconds <-> calendar fields, localsub
 * (suyu externals/tz/tz/tz.cpp) with its 400-year repetition outside the transitions, the rule check of the console's
 * service, and the inverse (every instant with a given local time). Contract: nntime_internal.h. */
#include "nntime_internal.h"

int64_t days_from_civil(int64_t y, int m, int d) {
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}
static void civil_from_days(int64_t z, int64_t *y, int *m, int *d) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097, doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = yoe + era * 400 + (*m <= 2);
}
int tz_split(int64_t t, int32_t utoff, TzTm *o) {                   /* tz timesub: UTC seconds + offset -> fields */
    if (t > 67767976233532799LL || t < -67768040609740800LL) return -1;       /* the year would not fit 32 bits */
    int64_t local = t + utoff, days = local / 86400, rem = local % 86400, y;
    if (rem < 0) { rem += 86400; days--; }
    civil_from_days(days, &y, &o->mon, &o->mday);
    o->year = (int)y;
    o->hour = (int)(rem / 3600); o->min = (int)(rem / 60 % 60); o->sec = (int)(rem % 60);
    o->wday = (int)(((days % 7) + 11) % 7);                                   /* 1970-01-01 was a Thursday */
    o->yday = (int)(days - days_from_civil(y, 1, 1));
    o->utoff = utoff;
    return 0;
}
int tz_local(const TzRule *r, int64_t t, TzTm *o) {                 /* tz localsub (suyu externals/tz/tz/tz.cpp line 525..) */
    int i;
    if (r->timecnt > 0 && ((r->goback && t < r->ats[0]) || (r->goahead && t > r->ats[r->timecnt - 1]))) {
        const int64_t repeat = 146097LL * 86400;
        int64_t seconds = (t < r->ats[0] ? r->ats[0] - t : t - r->ats[r->timecnt - 1]) - 1;
        int64_t years = seconds / repeat * 400, newt;
        seconds = years * (repeat / 400);
        years += 400;
        newt = t < r->ats[0] ? t + seconds + repeat : t - seconds - repeat;
        if (newt < r->ats[0] || newt > r->ats[r->timecnt - 1]) return -1;
        if (tz_local(r, newt, o)) return -1;
        int64_t newy = (int64_t)o->year + (t < r->ats[0] ? -years : years);
        if (newy < INT32_MIN || newy > INT32_MAX) return -1;
        o->year = (int)newy;
        return 0;
    }
    if (r->timecnt == 0 || t < r->ats[0]) i = r->defaulttype;
    else {
        int lo = 1, hi = r->timecnt;
        while (lo < hi) { int mid = (lo + hi) >> 1; if (t < r->ats[mid]) hi = mid; else lo = mid + 1; }
        i = r->types[lo - 1];
    }
    if (i < 0 || i >= 128) return -1;
    if (tz_split(t, r->ttis[i].utoff, o)) return -1;
    o->isdst = r->ttis[i].isdst;
    memset(o->zone, 0, sizeof o->zone);
    if (r->ttis[i].desigidx >= 0 && r->ttis[i].desigidx < (int)sizeof r->chars) strncpy(o->zone, r->chars + r->ttis[i].desigidx, sizeof o->zone - 1);
    return 0;
}
int tz_validate(const TzRule *r) {                                   /* suyu psc/time/time_zone.cpp ValidateRule */
    if (r->typecnt > 128 || r->timecnt > 1000 || r->charcnt > 50 || r->typecnt < 0 || r->timecnt < 0) return -1;
    for (int i = 0; i < r->timecnt; i++) if (r->types[i] >= r->typecnt) return -1;
    for (int i = 0; i < r->typecnt; i++) if (r->ttis[i].desigidx >= (int)sizeof r->chars) return -1;
    return 0;
}
/* All instants whose local time is the calendar time: none inside a spring-forward gap, two in a fall-back hour (ascending). */
int tz_to_posix(const TzRule *r, int year, int mon, int mday, int hour, int min, int sec, int64_t out[2]) {
    int n = 0;
    if (mon < 1 || mon > 12) return 0;
    int64_t utc = days_from_civil(year, mon, mday) * 86400 + hour * 3600 + min * 60 + sec;
    for (int i = 0; i < r->typecnt && n < 2; i++) {
        int64_t t = utc - r->ttis[i].utoff;
        TzTm b;
        if (n && out[0] == t) continue;
        if (tz_local(r, t, &b) || b.year != year || b.mon != mon || b.mday != mday || b.hour != hour || b.min != min || b.sec != sec) continue;
        out[n++] = t;
    }
    if (n == 2 && out[0] > out[1]) { int64_t s = out[0]; out[0] = out[1]; out[1] = s; }
    return n;
}
