/* nn::time on the host clock: the imports. The time zone work (the rule, the conversions) is in nntime_tz.c,
 * nntime_winzone.c and nntime_rule.c (nntime_internal.h, with the guest structures); the offline test that compares the
 * rule with Windows' own conversion for every zone is tests/nntime/tztest.c. */
#include "nntime_internal.h"

static int64_t now_posix(void) { return (int64_t)_time64(NULL); }


void host_clock_caller(const char *what, uint64_t lr);       /* nnsdk.c: WT_TICK_CALLERS */
static void time_GetCurrentTime(Ctx *c) { host_clock_caller("GetCurrentTime", c->x[30]); wr64(A0, (uint64_t)now_posix()); RET(0); }

static void calendar_out(Ctx *c, const TzRule *r) {
    TzTm t;
    if (tz_validate(r)) { RET(TZ_OUT_OF_RANGE); return; }
    if (tz_local(r, (int64_t)rd64(A2), &t)) { RET(TZ_OVERFLOW); return; }
    if (A0) {
        wr16(A0, (uint16_t)(int16_t)t.year); wr8(A0 + 2, (uint8_t)t.mon); wr8(A0 + 3, (uint8_t)t.mday);
        wr8(A0 + 4, (uint8_t)t.hour); wr8(A0 + 5, (uint8_t)t.min); wr8(A0 + 6, (uint8_t)t.sec); wr8(A0 + 7, 0);
    }
    if (A1) {                                                               /* [sdk 0x3918a8..0x3918c0] the four parts the SDK copies out */
        wr32(A1, (uint32_t)t.wday);
        wr32(A1 + 4, (uint32_t)t.yday);
        memcpy((void *)(uintptr_t)(A1 + 8), t.zone, 8);
        wr8(A1 + 15, 0);
        wr32(A1 + 16, 0);
        wr8(A1 + 16, (uint8_t)(t.isdst != 0));
        wr32(A1 + 20, (uint32_t)t.utoff);
    }
    RET(0);
}
void time_ToCalendarTime(Ctx *c) { calendar_out(c, my_rule()); }    /* (CalendarTime *out, CalendarAdditionalInfo *info, const PosixTime &t) */
void time_ToCalendarTimeRule(Ctx *c) { calendar_out(c, (const TzRule *)(uintptr_t)A3); }   /* ... , const TimeZoneRule &) */
void time_LoadTimeZoneRule(Ctx *c) {                                 /* (TimeZoneRule *out, const LocationName &) */
    char name[0x25];
    memcpy(name, (void *)(uintptr_t)A1, 0x24); name[0x24] = 0;
    RET(tzrule_for_location((TzRule *)(uintptr_t)A0, name) ? TZ_NOT_FOUND : 0);
}
void time_ToPosixTime(Ctx *c) {                    /* (int *outCount, PosixTime *out, int count, const CalendarTime &) */
    int64_t v[2];                                         /* [sdk 0x391970]: at most min(count, 2) results; the module answers 0 for a time that does not exist */
    const TzRule *r = my_rule();
    int max = (int32_t)A2 < 2 ? (int32_t)A2 : 2;
    int n = tz_to_posix(r, (int16_t)rd16(A3), (int8_t)rd8(A3 + 2), (int8_t)rd8(A3 + 3), (int8_t)rd8(A3 + 4), (int8_t)rd8(A3 + 5), (int8_t)rd8(A3 + 6), v);
    if (n > max) n = max < 0 ? 0 : max;
    for (int i = 0; i < n; i++) wr64(A1 + (uint64_t)i * 8, (uint64_t)v[i]);
    if (A0) wr32(A0, (uint32_t)n);
    RET(0);
}
static void ret0(Ctx *c) { RET(0); }
static void ret1(Ctx *c) { RET(1); }

#define T(n) "_ZN2nn4time" n
static const ImportDef time_imports[] = {
    {T("13IsInitializedEv"), ret1}, {T("10InitializeEv"), ret0}, {T("8FinalizeEv"), ret0},
    {T("23StandardUserSystemClock14GetCurrentTimeEPNS0_9PosixTimeE"), time_GetCurrentTime},
    {T("26StandardNetworkSystemClock14GetCurrentTimeEPNS0_9PosixTimeE"), time_GetCurrentTime},
    {T("14ToCalendarTimeEPNS0_12CalendarTimeEPNS0_22CalendarAdditionalInfoERKNS0_9PosixTimeE"), time_ToCalendarTime},
};

void register_time_imports(void) {
    register_imports(time_imports, (int)(sizeof time_imports / sizeof time_imports[0]));
}
