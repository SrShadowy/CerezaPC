/* nn::time: the time zone rule (close4, 2026-10-09).
 * On the console: [sdk 0x391820] ToCalendarTime(out, info, posix) = ITimeZoneService slot +0x60 (ToCalendarTimeWithMyRule),
 * [0x391760] the form with a rule = slot +0x58, [0x391970] ToPosixTime = slot +0x70 with min(count, 2) results,
 * [0x391700] LoadTimeZoneRule = slot +0x40; each answers 0x74 when nn::time is not initialised. The time module (not in
 * the dump) keeps "my rule": the TZif file of the device's location, from the TimeZoneBinary system archive, parsed into
 * the 0x4000-byte rule below (suyu externals/tz/tz/tz.h Rule; glue/time/time_zone.cpp; psc/time/time_zone.cpp), and
 * converts with the public tz code (localsub). The archive is not in ..\sysdata, so the rule is BUILT here, in the same
 * format, from what Windows knows about the zone: registry "Time Zones\<key>" TZI + "Dynamic DST" year entries (the data
 * behind GetDynamicTimeZoneInformation), one transition list for 1970..2037 as a compiled zone file has. Windows has no
 * abbreviations and only a short history (measured, tz_vs_tzdb.py: W. Europe equals the tz database from 1996 on, not
 * before), so when the zone's file of the public tz database is found (%WT_TZDIR%, ..\sysdata\zoneinfo,
 * C:\msys64\usr\share\zoneinfo) its own transitions, types and names are the rule's past (what the console's archive is
 * compiled from) and Windows' transitions continue it after the file's last explicit one; the names of Windows' types
 * come from the file (same offset) or its footer, e.g. "CET-1CEST,M3.5.0,M10.5.0/3". Without the file: Windows' data
 * alone and the tz database's numeric name form ("+01", "+0530"). */
#include "nntime_internal.h"

/* A zone file (TZif) of the public tz database: version 2+ body into the rule, exactly as stored (64-bit transition times,
 * type indices, {offset, isdst, name index} records, names), and the footer's names: std name, offset, optional dst name
 * and offset. Returns 0 when the file was found and read. */
static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static int tzdb_load(const char *iana, TzRule *r, char *std_name, int32_t *std_off, char *dst_name, int32_t *dst_off) {
    const char *dirs[3] = {getenv("WT_TZDIR"), "..\\sysdata\\zoneinfo", "C:\\msys64\\usr\\share\\zoneinfo"};
    std_name[0] = dst_name[0] = 0;
    if (!iana || !iana[0] || strstr(iana, "..") || strchr(iana, ':') || iana[0] == '/' || iana[0] == '\\') return -1;
    for (int k = 0; k < 3; k++) {
        char path[MAX_PATH];
        static uint8_t buf[256 * 1024];
        if (!dirs[k] || !dirs[k][0]) continue;
        snprintf(path, sizeof path, "%s\\%s", dirs[k], iana);
        for (char *p = path; *p; p++) if (*p == '/') *p = '\\';
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        size_t n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        if (n < 44 * 2 || memcmp(buf, "TZif", 4) || buf[4] < '2' || buf[n - 1] != '\n') continue;
        /* skip the 32-bit block: counts are isut, isstd, leap, time, type, char */
        size_t v1 = (size_t)be32(buf + 32) * 5 + (size_t)be32(buf + 36) * 6 + be32(buf + 40) + (size_t)be32(buf + 28) * 8 + be32(buf + 24) + be32(buf + 20);
        const uint8_t *h = buf + 44 + v1;
        if (44 + v1 + 44 > n || memcmp(h, "TZif", 4)) continue;
        uint32_t isut = be32(h + 20), isstd = be32(h + 24), leap = be32(h + 28), timecnt = be32(h + 32), typecnt = be32(h + 36), charcnt = be32(h + 40);
        const uint8_t *p8 = h + 44;
        size_t body = (size_t)timecnt * 9 + (size_t)typecnt * 6 + charcnt + (size_t)leap * 12 + isstd + isut;
        if (timecnt > 1000 || typecnt == 0 || typecnt > 128 || charcnt > 50 || (size_t)(p8 - buf) + body + 2 > n) continue;
        memset(r, 0, sizeof *r);
        r->timecnt = (int32_t)timecnt; r->typecnt = (int32_t)typecnt; r->charcnt = (int32_t)charcnt;
        for (uint32_t i = 0; i < timecnt; i++) r->ats[i] = (int64_t)(((uint64_t)be32(p8 + i * 8) << 32) | be32(p8 + i * 8 + 4));
        p8 += (size_t)timecnt * 8;
        int ok = 1;
        for (uint32_t i = 0; i < timecnt; i++) { r->types[i] = p8[i]; if (p8[i] >= typecnt) ok = 0; }
        p8 += timecnt;
        for (uint32_t i = 0; i < typecnt; i++, p8 += 6) {
            r->ttis[i].utoff = (int32_t)be32(p8); r->ttis[i].isdst = p8[4] != 0; r->ttis[i].desigidx = p8[5];
            if (p8[5] >= charcnt) ok = 0;
        }
        memcpy(r->chars, p8, charcnt);
        p8 += charcnt + (size_t)leap * 12;
        for (uint32_t i = 0; i < isstd && i < typecnt; i++) r->ttis[i].ttisstd = p8[i] != 0;
        p8 += isstd;
        for (uint32_t i = 0; i < isut && i < typecnt; i++) r->ttis[i].ttisut = p8[i] != 0;
        if (!ok) continue;
        {                                                                   /* tz code: the type for times before the first transition */
            int i;
            for (i = 0; i < r->timecnt; i++) if (r->types[i] == 0) break;
            i = i < r->timecnt ? -1 : 0;
            if (i < 0 && r->timecnt > 0 && r->ttis[r->types[0]].isdst) { i = r->types[0]; while (--i >= 0) if (!r->ttis[i].isdst) break; }
            if (i < 0) { i = 0; while (r->ttis[i].isdst) if (++i >= r->typecnt) { i = 0; break; } }
            r->defaulttype = i;
        }
        size_t e = n - 1, s = e;
        while (s > 0 && buf[s - 1] != '\n') s--;
        buf[e] = 0;
        const char *p = (const char *)buf + s;
        for (int which = 0; which < 2; which++) {
            char *name = which ? dst_name : std_name;
            int len = 0, sign = 1, v[3] = {0, 0, 0}, got = 0;
            if (*p == '<') { for (p++; *p && *p != '>' && len < 15; p++) name[len++] = *p; if (*p == '>') p++; }
            else while (((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) && len < 15) name[len++] = *p++;
            name[len] = 0;
            if (!len) break;
            if (*p == '-') { sign = -1; p++; } else if (*p == '+') p++;
            for (int part = 0; part < 3 && *p >= '0' && *p <= '9'; part++) {
                while (*p >= '0' && *p <= '9') v[part] = v[part] * 10 + (*p++ - '0');
                got = 1;
                if (*p != ':') break;
                p++;
            }
            int32_t off = -sign * (v[0] * 3600 + v[1] * 60 + v[2]);        /* POSIX counts west of Greenwich as positive */
            if (which == 0) { if (!got) { std_name[0] = 0; break; } *std_off = off; }
            else *dst_off = got ? off : *std_off + 3600;
            if (*p == ',' || !*p) break;
        }
        return 0;
    }
    return -1;
}
static int tzrule_name(TzRule *r, const char *name) {                       /* index of a name in the rule's name block */
    for (int p = 0; p < r->charcnt; p += (int)strlen(r->chars + p) + 1) if (!strcmp(r->chars + p, name)) return p;
    if (r->charcnt + (int)strlen(name) + 1 > 50) return 0;
    int at = r->charcnt;
    strcpy(r->chars + at, name);
    r->charcnt += (int)strlen(name) + 1;
    return at;
}
/* The rule of a location. With the zone's tz database file: the file's own transitions (the zone's history, as the
 * console's archive has it), continued after the file's last explicit transition by the transitions Windows' data gives
 * (a compiled zone file continues with the rule in its footer; Windows' current entry is that rule, kept up to date by
 * Windows Update). Without the file (iana NULL or not found): Windows' data for all of 1970..2037, numeric names. */
void tzrule_build(TzRule *r, const WinZone *z, const char *iana, int fixed, LONG fixed_bias) {
    static TzRule w;
    static SRWLOCK lock = SRWLOCK_INIT;                                     /* w and the file buffer are shared */
    AcquireSRWLockExclusive(&lock);
    char std_name[16], dst_name[16];
    int32_t n_std = 0, n_dst = 0;
    int map[128], cur, have_file = iana && tzdb_load(iana, r, std_name, &n_std, dst_name, &n_dst) == 0;
    int64_t last = INT64_MIN;
    winrule_build(&w, z, fixed, fixed_bias);
    if (!have_file) { memset(r, 0, sizeof *r); std_name[0] = dst_name[0] = 0; cur = -1; }
    else { cur = r->timecnt ? r->types[r->timecnt - 1] : r->defaulttype; if (r->timecnt) last = r->ats[r->timecnt - 1]; }
    for (int i = 0; i < w.typecnt; i++) {                                   /* Windows' types in the rule: the newest file type with the same offset, else a new one */
        char name[16];
        int32_t off = w.ttis[i].utoff, a = off < 0 ? -off : off;
        map[i] = -1;
        for (int k = r->typecnt - 1; k >= 0 && map[i] < 0; k--) if (r->ttis[k].utoff == off && r->ttis[k].isdst == w.ttis[i].isdst) map[i] = k;
        if (map[i] >= 0 || r->typecnt >= 128) { if (map[i] < 0) map[i] = 0; continue; }
        if (!w.ttis[i].isdst && std_name[0] && off == n_std) strcpy(name, std_name);
        else if (w.ttis[i].isdst && dst_name[0] && off == n_dst) strcpy(name, dst_name);
        else if (a % 3600 == 0) snprintf(name, sizeof name, "%c%02d", off < 0 ? '-' : '+', a / 3600);
        else snprintf(name, sizeof name, "%c%02d%02d", off < 0 ? '-' : '+', a / 3600, a / 60 % 60);
        map[i] = r->typecnt;
        r->ttis[r->typecnt].utoff = off; r->ttis[r->typecnt].isdst = w.ttis[i].isdst; r->ttis[r->typecnt].desigidx = tzrule_name(r, name);
        r->typecnt++;
    }
    if (cur < 0) r->defaulttype = cur = map[w.defaulttype];
    for (int k = 0; k < w.timecnt; k++) {
        int type = map[w.types[k]];
        if (w.ats[k] <= last) continue;
        if (type == cur || r->timecnt >= 1000) continue;
        r->ats[r->timecnt] = w.ats[k]; r->types[r->timecnt++] = (uint8_t)type; cur = type;
    }
    ReleaseSRWLockExclusive(&lock);
}
TzRule *my_rule(void) {                                              /* the rule of the Windows time zone, built once */
    static TzRule rule;
    static volatile LONG ready;
    if (InterlockedCompareExchange(&ready, 1, 0) == 0) {
        DYNAMIC_TIME_ZONE_INFORMATION d;
        static WinZone z;
        char iana[0x24];
        memset(&d, 0, sizeof d);
        GetDynamicTimeZoneInformation(&d);
        location_name(iana);
        if (winzone_load(d.TimeZoneKeyName, &z)) {                          /* a zone without a registry key: what the API gave */
            memset(&z, 0, sizeof z);
            z.base.Bias = d.Bias; z.base.StandardBias = d.StandardBias; z.base.DaylightBias = d.DaylightBias;
            z.base.StandardDate = d.StandardDate; z.base.DaylightDate = d.DaylightDate;
        }
        tzrule_build(&rule, &z, iana, d.DynamicDaylightTimeDisabled != 0, d.Bias + d.StandardBias);   /* "adjust for daylight saving time" off */
        ready = 2;
    }
    while (ready != 2) SwitchToThread();
    return &rule;
}
int tzrule_for_location(TzRule *out, const char *iana) {            /* LoadTimeZoneRule: any location Windows has a zone for */
    char mine[0x24];
    location_name(mine);
    if (!strcmp(mine, iana)) { memcpy(out, my_rule(), sizeof *out); return 0; }
    HMODULE icu = LoadLibraryA("icu.dll");
    typedef int (__cdecl *ToWin)(const unsigned short *, int, unsigned short *, int, int *);
    ToWin to_win = icu ? (ToWin)GetProcAddress(icu, "ucal_getWindowsTimeZoneID") : NULL;
    unsigned short id[0x24], win[128];
    int err = 0, n = 0;
    static WinZone z;                                                       /* callers are serialised by the service's lock on the console; here by this lock */
    static SRWLOCK lock = SRWLOCK_INIT;
    if (!to_win) return -1;
    for (; iana[n] && n < 0x23; n++) id[n] = (unsigned char)iana[n];
    id[n] = 0;
    n = to_win(id, n, win, 127, &err);
    if (err > 0 || n <= 0) return -1;
    win[n] = 0;
    AcquireSRWLockExclusive(&lock);
    int bad = winzone_load((const wchar_t *)win, &z);
    if (!bad) tzrule_build(out, &z, iana, 0, 0);
    ReleaseSRWLockExclusive(&lock);
    return bad;
}
void location_name(char out[0x24]) {
    static char name[0x24];
    static volatile LONG ready;
    if (InterlockedCompareExchange(&ready, 1, 0) == 0) {
        strcpy(name, "UTC");
        HMODULE icu = LoadLibraryA("icu.dll");
        typedef int (__cdecl *GetTz)(unsigned short *, int, int *);
        GetTz get = icu ? (GetTz)GetProcAddress(icu, "ucal_getDefaultTimeZone") : NULL;
        if (get) {
            unsigned short w[64];
            int err = 0, n = get(w, 64, &err);
            if (err <= 0 && n > 0 && n < 0x24) { for (int i = 0; i < n; i++) name[i] = (char)w[i]; name[n] = 0; }
        }
        ready = 2;
    }
    while (ready != 2) SwitchToThread();
    memset(out, 0, 0x24);
    strcpy(out, name);
}
