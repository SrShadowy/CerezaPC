/*
 * CerezaPC NVN OpenGL Backend — Subsystem Contract
 * Budget: <= 120 lines. Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 */

#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include <time.h>

#include "plat.h"
#include "win32_absent.h"
#include "runtime.h"
#include "hostrt.h"
#include "mx_translate.h"
#include "gfx_options.h"
#include "nvn_front.h"
#include "tex_decode.h"
#include "tex_pack.h"
#include "nvn_sdk.h"
#include "nvn_c4.h"

#ifdef _WIN32
#include <GL/gl.h>
#else
#include <GL/gl.h>
#endif

#define A0 (c->x[0])
#define A1 (c->x[1])
#define A2 (c->x[2])
#define A3 (c->x[3])
#define A4 (c->x[4])
#define A5 (c->x[5])
#define A6 (c->x[6])
#define A7 (c->x[7])
#define F0 (*(float *)&c->x[0])
#define F1 (*(float *)&c->x[1])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define P(a) ((void *)(uintptr_t)(a))

/* Public / Shared Subsystem API */
void nvn_gl_start(void *hwnd);
void nvn_gl_report(FILE *out);
unsigned nvn_gl_held_ms(void);
void nvn_gl_memory_written(uint64_t addr, uint64_t size);
ImportFn nvn_gl_pick(const char *name);
void nvn_render_run(void (*fn)(void *), void *arg);
void nvn_pf_pace(LONG64 ticks);
