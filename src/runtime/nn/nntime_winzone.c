/* nn::time: a Windows time zone from the registry ("Time Zones\\<key>": TZI and the Dynamic DST year entries, the data
 * behind GetDynamicTimeZoneInformation) turned into one list of transitions for 1970..2037, as a compiled zone file has.
 * Contract: nntime_internal.h. */
#include "nntime_internal.h"

int winzone_load(const wchar_t *key, WinZone *z) {
    wchar_t path[256];
    DWORD size = sizeof z->base, type = 0, v = 0;
    memset(z, 0, sizeof *z);
    _snwprintf(path, 255, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones\\%ls", key); path[255] = 0;
    if (SHGetValueW(HKEY_LOCAL_MACHINE, path, L"TZI", &type, &z->base, &size) != ERROR_SUCCESS || size != sizeof z->base) return -1;
    wcscat(path, L"\\Dynamic DST");
    size = sizeof v;
    if (SHGetValueW(HKEY_LOCAL_MACHINE, path, L"FirstEntry", &type, &v, &size) != ERROR_SUCCESS) return 0;
    z->first = (int)v;
    size = sizeof v;
    if (SHGetValueW(HKEY_LOCAL_MACHINE, path, L"LastEntry", &type, &v, &size) != ERROR_SUCCESS) { z->first = 0; return 0; }
    z->last = (int)v;
    if (z->last < z->first || z->last - z->first >= 160) { z->first = z->last = 0; return 0; }
    for (int y = z->first; y <= z->last; y++) {
        wchar_t name[16];
        _snwprintf(name, 15, L"%d", y);
        size = sizeof z->base;
        z->have[y - z->first] = SHGetValueW(HKEY_LOCAL_MACHINE, path, name, &type, &z->dyn[y - z->first], &size) == ERROR_SUCCESS && size == sizeof z->base;
    }
    return 0;
}
static const RegTzi *winzone_year(const WinZone *z, int year) {             /* a year outside the entries uses the nearest one */
    if (!z->first) return &z->base;
    int y = year < z->first ? z->first : year > z->last ? z->last : year;
    return z->have[y - z->first] ? &z->dyn[y - z->first] : &z->base;
}
static int winzone_yearstart(const SYSTEMTIME *st) {                       /* Windows' form of "at the start of the year": 1 January 00:00:00.000, any weekday */
    return !st->wYear && st->wMonth == 1 && st->wDay == 1 && !st->wHour && !st->wMinute && !st->wSecond && !st->wMilliseconds;
}
static int winzone_date(const SYSTEMTIME *st, int year, int64_t *local) {  /* local wall-clock second of a TZI transition date */
    static const int mdays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int d;
    if (st->wMonth < 1 || st->wMonth > 12) return 0;
    if (st->wYear) { if (st->wYear != year) return 0; d = st->wDay; }      /* absolute date */
    else if (winzone_yearstart(st)) d = 1;                                  /* (measured: Central Brazilian Standard Time before 2004) */
    else {                                                                  /* wDay-th wDayOfWeek of the month, 5 = last */
        int len = mdays[st->wMonth - 1] + (st->wMonth == 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0));
        int64_t first = days_from_civil(year, st->wMonth, 1);
        int wd = (int)(((first % 7) + 11) % 7);
        d = 1 + (st->wDayOfWeek - wd + 7) % 7 + 7 * (st->wDay - 1);
        while (d > len) d -= 7;
    }
    *local = days_from_civil(year, st->wMonth, d) * 86400 + st->wHour * 3600 + st->wMinute * 60 + st->wSecond + (st->wMilliseconds >= 500);
    return 1;
}
static int tzrule_type(TzRule *r, int32_t utoff, int isdst) {
    for (int i = 0; i < r->typecnt; i++) if (r->ttis[i].utoff == utoff && r->ttis[i].isdst == isdst) return i;
    if (r->typecnt >= 128) return 0;
    r->ttis[r->typecnt].utoff = utoff; r->ttis[r->typecnt].isdst = (uint8_t)isdst;
    return r->typecnt++;
}
static void tzrule_at(TzRule *r, int64_t at, int type, int *cur) {
    if (type == *cur) return;
    if (r->timecnt && at <= r->ats[r->timecnt - 1]) {                       /* two changes at one instant: the later rule wins */
        r->types[r->timecnt - 1] = (uint8_t)type; *cur = type;
        if (r->timecnt >= 2 ? r->types[r->timecnt - 2] == type : r->defaulttype == type) r->timecnt--;
        return;
    }
    if (r->timecnt >= 1000) return;
    r->ats[r->timecnt] = at; r->types[r->timecnt++] = (uint8_t)type; *cur = type;
}
/* w = the transitions Windows' data gives for 1970..2037 (types without names). */
void winrule_build(TzRule *w, const WinZone *z, int fixed, LONG fixed_bias) {
    int cur = -1;
    memset(w, 0, sizeof *w);
    for (int year = 1970; year <= 2037; year++) {
        const RegTzi *t = winzone_year(z, year);
        int64_t to_dst = 0, to_std = 0;
        int32_t std_off = -(t->Bias + t->StandardBias) * 60, dst_off = -(t->Bias + t->DaylightBias) * 60;
        int both = !fixed && winzone_date(&t->DaylightDate, year, &to_dst) && winzone_date(&t->StandardDate, year, &to_std);
        if (fixed) std_off = -fixed_bias * 60;
        int std_type = tzrule_type(w, std_off, 0), dst_type = both ? tzrule_type(w, dst_off, 1) : std_type;
        to_dst -= std_off; to_std -= dst_off;                               /* the dates are in the wall clock before the change */
        int start = both && to_std < to_dst ? dst_type : std_type;          /* southern pattern: the year begins in daylight time */
        if (cur >= 0 && both && winzone_yearstart(&t->StandardDate)) start = cur;   /* not for "standard time from 1 January 00:00": the year begins as the last one ended
                                                                               and that date is a change at 00:00 local time (Windows' conversion, measured: Alberta 2026 stays in standard
                                                                               time, Central Brazilian 1971..2003 keeps daylight time until 00:00 local) */
        if (cur < 0) { w->defaulttype = cur = start; }
        else if (cur != start) tzrule_at(w, days_from_civil(year, 1, 1) * 86400, start, &cur);       /* Windows changes the year's entry at 00:00 UTC (measured) */
        if (!both) continue;
        if (to_dst < to_std) { tzrule_at(w, to_dst, dst_type, &cur); tzrule_at(w, to_std, std_type, &cur); }
        else { tzrule_at(w, to_std, std_type, &cur); tzrule_at(w, to_dst, dst_type, &cur); }
    }
}
