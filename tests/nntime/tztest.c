/* Offline test of nn::time's time zone rule (Windows, or wine: it was nntime.c's nntime_selftest, never called there):
 *   x86_64-w64-mingw32-gcc -Isrc/platform -Isrc/runtime -Isrc/runtime/core -Isrc/runtime/plat -Isrc/runtime/nn \
 *       tests/nntime/tztest.c src/runtime/nn/nntime.c src/runtime/nn/nntime_tz.c src/runtime/nn/nntime_winzone.c \
 *       src/runtime/nn/nntime_rule.c -o tztest.exe -lshlwapi
 *   tztest.exe          (WT_TZDIR=<tz database folder>: the rule's past and names from the zone's file, as in the game)
 * Not in tests/ itself: build_game.py links every .c file of tests/ into the runtime, and this has a main(). */
#include "nntime_internal.h"

void register_imports(const ImportDef *d, int n) { (void)d; (void)n; }          /* nntime.c's table is not used here */
void host_clock_caller(const char *what, uint64_t lr) { (void)what; (void)lr; }

/* Self-test (WT_SDK_SELFTEST): the rule built from the registry against Windows' own conversion
 * (SystemTimeToTzSpecificLocalTimeEx with the zone's dynamic information) for EVERY Windows time zone: every half hour of
 * the current year, every 2 h 59 min of 1990..2037; then the handlers on the PC's own zone. */
#define GP(p) ((uint64_t)(uintptr_t)(p))
static int nntime_selftest(Ctx *c) {
    typedef BOOL (WINAPI *ToLocal)(const DYNAMIC_TIME_ZONE_INFORMATION *, const SYSTEMTIME *, SYSTEMTIME *);
    typedef DWORD (WINAPI *EnumTz)(DWORD, DYNAMIC_TIME_ZONE_INFORMATION *);
    ToLocal to_local = (ToLocal)GetProcAddress(GetModuleHandleA("kernel32.dll"), "SystemTimeToTzSpecificLocalTimeEx");
    EnumTz enum_tz = (EnumTz)GetProcAddress(LoadLibraryA("advapi32.dll"), "EnumDynamicTimeZoneInformation");
    static TzRule r;
    static WinZone z;
    static uint8_t cal[8], info[0x18], cal2[8];
    static int64_t posix, back[2];
    static int32_t count;
    static char loc[0x24];
    int bad = 0, zones = 0, zones_now = 0, zones_other = 0;
    long long cases = 0, diff_now = 0, diff_other = 0, edge = 0;
    SYSTEMTIME st;
    GetSystemTime(&st);
    int this_year = st.wYear;
    int64_t y0 = days_from_civil(this_year, 1, 1) * 86400, y1 = days_from_civil(this_year + 1, 1, 1) * 86400;
    if (!to_local || !enum_tz) { printf("  time zone: Windows conversion functions not found\n"); return 1; }
    for (DWORD i = 0; ; i++) {
        DYNAMIC_TIME_ZONE_INFORMATION d;
        long long dn = 0, dother = 0;
        int64_t first_bad = 0;
        if (enum_tz(i, &d) != ERROR_SUCCESS) break;
        if (winzone_load(d.TimeZoneKeyName, &z)) { printf("  time zone: no registry data for %ls\n", d.TimeZoneKeyName); bad++; continue; }
        tzrule_build(&r, &z, NULL, 0, 0);
        zones++;
        for (int pass = 0; pass < 2; pass++) {
            int64_t from = pass ? days_from_civil(1990, 1, 1) * 86400 : y0, to = pass ? days_from_civil(2038, 1, 1) * 86400 : y1, step = pass ? 10740 : 1800;
            for (int64_t t = from; t < to; t += step) {
                TzTm u, l;
                SYSTEMTIME su, sl;
                tz_split(t, 0, &u);
                memset(&su, 0, sizeof su);
                su.wYear = (WORD)u.year; su.wMonth = (WORD)u.mon; su.wDay = (WORD)u.mday; su.wHour = (WORD)u.hour; su.wMinute = (WORD)u.min; su.wSecond = (WORD)u.sec;
                if (!to_local(&d, &su, &sl) || tz_local(&r, t, &l)) { bad++; break; }
                cases++;
                if (sl.wYear != l.year || sl.wMonth != l.mon || sl.wDay != l.mday || sl.wHour != l.hour || sl.wMinute != l.min || sl.wSecond != l.sec) {
                    int64_t into_year = t - days_from_civil(u.year, 1, 1) * 86400, to_next = days_from_civil(u.year + 1, 1, 1) * 86400 - t;
                    if (pass && (into_year < 86400 || to_next <= 86400)) { edge++; continue; }   /* within a day of 1 January: which year's entry Windows applies there */
                    if (pass) dother++; else dn++;
                    if (!first_bad) first_bad = t;
                }
            }
        }
        if (dn) zones_now++;
        if (dother) zones_other++;
        diff_now += dn; diff_other += dother;
        if ((dn || dother) && zones_now + zones_other <= 12) printf("  time zone: %ls: %lld differences in %d, %lld in 1990..2037 (first at posix %lld); %d transitions\n", d.TimeZoneKeyName, dn, this_year, dother, (long long)first_bad, r.timecnt);
    }
    printf("  time zone: %d Windows zones, %lld conversions compared with SystemTimeToTzSpecificLocalTimeEx: %lld different in %d (%d zones), %lld different in 1990..2037 (%d zones), plus %lld in 1990..2037 within one day of a 1 January (not counted: around a change of the registry entry, Windows and this rule can apply different years' entries for a few hours; the tz database agrees with either side, depending on the zone)\n",
           zones, cases, diff_now, this_year, zones_now, diff_other, zones_other, edge);
    bad += zones_now + zones_other;
    #define TCHECK(cond, text) do { if (!(cond)) { bad++; printf("  FAIL time zone: %s\n", text); } } while (0)
    /* the PC's own zone through the import handlers */
    const TzRule *mine = my_rule();
    long long own = 0, own_bad = 0, two = 0, none = 0;
    location_name(loc);
    if (getenv("WT_TZ_DUMP")) {                                   /* for tools_audit/patches/close4/tz_rule_check.py */
        FILE *f = fopen(getenv("WT_TZ_DUMP"), "w");
        if (f) {
            fprintf(f, "%s default %d %d %s\n", loc, mine->ttis[mine->defaulttype].utoff, mine->ttis[mine->defaulttype].isdst, mine->chars + mine->ttis[mine->defaulttype].desigidx);
            for (int k = 0; k < mine->timecnt; k++) fprintf(f, "%lld %d %d %s\n", (long long)mine->ats[k], mine->ttis[mine->types[k]].utoff, mine->ttis[mine->types[k]].isdst, mine->chars + mine->ttis[mine->types[k]].desigidx);
            fclose(f);
        }
    }
    for (int64_t t = y0; t < y1; t += 1800) {
        struct tm lt;
        __time64_t tt = (__time64_t)t;
        posix = t;
        c->x[0] = GP(cal); c->x[1] = GP(info); c->x[2] = GP(&posix);
        time_ToCalendarTime(c);
        own++;
        if (c->x[0] || _localtime64_s(&lt, &tt) || rd16(GP(cal)) != lt.tm_year + 1900 || cal[2] != lt.tm_mon + 1 || cal[3] != lt.tm_mday || cal[4] != lt.tm_hour || cal[5] != lt.tm_min || cal[6] != lt.tm_sec
            || (int)rd32(GP(info)) != lt.tm_wday || (int)rd32(GP(info) + 4) != lt.tm_yday || info[16] != (lt.tm_isdst > 0)) own_bad++;
        c->x[0] = GP(&count); c->x[1] = GP(back); c->x[2] = 2; c->x[3] = GP(cal);
        time_ToPosixTime(c);
        if (c->x[0] || count < 1 || (back[0] != t && !(count == 2 && back[1] == t))) own_bad++;
        if (count == 2) two++;
    }
    for (int k = 0; k < mine->timecnt; k++) {                       /* one minute after each spring-forward of the year: a time that does not exist */
        int before = k ? mine->types[k - 1] : mine->defaulttype;
        TzTm g;
        if (mine->ats[k] < y0 || mine->ats[k] >= y1 || mine->ttis[mine->types[k]].utoff <= mine->ttis[before].utoff) continue;
        tz_split(mine->ats[k] + 60, mine->ttis[before].utoff, &g);
        wr16(GP(cal2), (uint16_t)g.year); cal2[2] = (uint8_t)g.mon; cal2[3] = (uint8_t)g.mday; cal2[4] = (uint8_t)g.hour; cal2[5] = (uint8_t)g.min; cal2[6] = (uint8_t)g.sec;
        c->x[0] = GP(&count); c->x[1] = GP(back); c->x[2] = 2; c->x[3] = GP(cal2);
        time_ToPosixTime(c);
        TCHECK(c->x[0] == 0 && count == 0, "a calendar time inside the spring-forward gap must give 0 results");
        none++;
    }
    TCHECK(own_bad == 0, "ToCalendarTime / ToPosixTime of the PC's zone differ from the C runtime's localtime");
    {
        int changes = 0;
        for (int k = 0; k < mine->timecnt; k++) if (mine->ats[k] >= y0 && mine->ats[k] < y1) changes++;
        TCHECK(changes == 0 ? two == 0 && none == 0 : two > 0 && none > 0, "fall-back hour (2 results) / gap (0 results) not found where the zone has transitions");
    }
    posix = (int64_t)_time64(NULL);
    c->x[0] = GP(cal); c->x[1] = GP(info); c->x[2] = GP(&posix);
    time_ToCalendarTime(c);
    TCHECK(strcmp((char *)info + 8, "LOC") != 0 && info[8] != 0, "zone abbreviation");
    printf("  time zone: location %s, now %04d-%02d-%02d %02d:%02d:%02d %s (UTC%+d s, dst %d); rule: %d transitions, %d types, names", loc,
           rd16(GP(cal)), cal[2], cal[3], cal[4], cal[5], cal[6], (char *)info + 8, (int)rd32(GP(info) + 20), info[16], mine->timecnt, mine->typecnt);
    for (int p = 0; p < mine->charcnt; p += (int)strlen(mine->chars + p) + 1) printf(" %s", mine->chars + p);
    printf("; %lld half hours of %d equal to localtime, %lld with two instants, %lld gap checks\n", own, this_year, two, none);
    /* LoadTimeZoneRule + the form with a rule */
    memset(loc, 0, sizeof loc); strcpy(loc, "Asia/Tokyo");
    c->x[0] = GP(&r); c->x[1] = GP(loc);
    time_LoadTimeZoneRule(c);
    TCHECK(c->x[0] == 0, "LoadTimeZoneRule(Asia/Tokyo)");
    posix = 1700000000;                                             /* 2023-11-14 22:13:20 UTC = 2023-11-15 07:13:20 in Tokyo, a Wednesday */
    c->x[0] = GP(cal); c->x[1] = GP(info); c->x[2] = GP(&posix); c->x[3] = GP(&r);
    time_ToCalendarTimeRule(c);
    TCHECK(c->x[0] == 0 && rd16(GP(cal)) == 2023 && cal[2] == 11 && cal[3] == 15 && cal[4] == 7 && cal[5] == 13 && cal[6] == 20 && (int)rd32(GP(info) + 20) == 32400 && info[16] == 0 && rd32(GP(info)) == 3, "Tokyo conversion with a loaded rule");
    printf("  time zone: Asia/Tokyo rule: abbreviation %s\n", (char *)info + 8);
    r.typecnt = 200;
    c->x[0] = GP(cal); c->x[1] = GP(info); c->x[2] = GP(&posix); c->x[3] = GP(&r);
    time_ToCalendarTimeRule(c);
    TCHECK(c->x[0] == TZ_OUT_OF_RANGE, "a rule with too many types must be refused (0x70c74)");
    memset(loc, 0, sizeof loc); strcpy(loc, "Mars/Phobos");
    c->x[0] = GP(&r); c->x[1] = GP(loc);
    time_LoadTimeZoneRule(c);
    TCHECK(c->x[0] == TZ_NOT_FOUND, "LoadTimeZoneRule of an unknown location must give 0x7ba74");
    #undef TCHECK
    return bad;
}

int main(void) {
    static Ctx c;
    memset(&c, 0, sizeof c);
    int bad = nntime_selftest(&c);
    printf("selftest: %d failures\n", bad);
    return bad != 0;
}
