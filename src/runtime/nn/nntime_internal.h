/* nn::time: contract between its modules (included only by them and tests/nntime/tztest.c).
 *   nntime.c          orchestrator: the nn::time imports (clock, calendar conversions, LoadTimeZoneRule)
 *   nntime_tz.c       calendar arithmetic and the tz code's conversions on a rule (localsub, the inverse)
 *   nntime_winzone.c  a Windows time zone from the registry (TZI, Dynamic DST) as a list of transitions
 *   nntime_rule.c     the console's 0x4000-byte rule built from Windows' data and the tz database, the location name
 * PosixTime { int64 seconds }. CalendarTime { int16 year; int8 month, day, hour, minute, second; }.
 * CalendarAdditionalInfo { int32 dayOfWeek (0 = Sunday); int32 yearDay; char zoneName[8]; bool isDst; int32 utcOffsetSeconds; }. */
#ifndef NNTIME_INTERNAL_H
#define NNTIME_INTERNAL_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <windows.h>
#include <shlwapi.h>
#include "runtime.h"
#include "hostrt.h"

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define RET(v) (c->x[0] = (uint64_t)(v))

typedef struct { int32_t utoff; uint8_t isdst, p0[3]; int32_t desigidx; uint8_t ttisstd, ttisut, p1[2]; } TzType;
typedef struct {
    int32_t timecnt, typecnt, charcnt; uint8_t goback, goahead, pad0[2];
    int64_t ats[1000]; uint8_t types[1000]; TzType ttis[128]; char chars[512]; int32_t defaulttype; uint8_t pad1[0x12c4];
} TzRule;
_Static_assert(sizeof(TzRule) == 0x4000 && sizeof(TzType) == 0x10, "time zone rule layout");
typedef struct { int year, mon, mday, hour, min, sec, wday, yday, isdst, utoff; char zone[16]; } TzTm;
typedef struct { LONG Bias, StandardBias, DaylightBias; SYSTEMTIME StandardDate, DaylightDate; } RegTzi;
typedef struct { RegTzi base; int first, last; RegTzi dyn[160]; uint8_t have[160]; } WinZone;
#define TZ_OVERFLOW 0x19274u            /* module 116, description 201 */
#define TZ_OUT_OF_RANGE 0x70c74u        /* 902 */
#define TZ_NOT_FOUND 0x7ba74u           /* 989 */

/* nntime_tz.c */
int64_t days_from_civil(int64_t y, int m, int d);
int tz_split(int64_t t, int32_t utoff, TzTm *o);                       /* UTC seconds + offset -> fields; -1 out of range */
int tz_local(const TzRule *r, int64_t t, TzTm *o);                     /* tz localsub; -1 out of range */
int tz_validate(const TzRule *r);
int tz_to_posix(const TzRule *r, int year, int mon, int mday, int hour, int min, int sec, int64_t out[2]);

/* nntime_winzone.c */
int winzone_load(const wchar_t *key, WinZone *z);                      /* -1: no TZI for that key */
void winrule_build(TzRule *w, const WinZone *z, int fixed, LONG fixed_bias);

/* nntime_rule.c */
void tzrule_build(TzRule *r, const WinZone *z, const char *iana, int fixed, LONG fixed_bias);
TzRule *my_rule(void);                                                 /* the PC's zone, built once */
int tzrule_for_location(TzRule *out, const char *iana);
void location_name(char out[0x24]);

/* nntime.c: the handlers the offline test calls directly (only some are imported by the game) */
void time_ToCalendarTime(Ctx *c);
void time_ToCalendarTimeRule(Ctx *c);
void time_LoadTimeZoneRule(Ctx *c);
void time_ToPosixTime(Ctx *c);

#endif
