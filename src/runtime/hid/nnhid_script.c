/* CerezaPC nn::hid input scripting, sequences and frame triggers
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 350 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "nnhid_internal.h"
#include "hostrt.h"

static inline uint64_t script_time_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
}

/* WT_PRESS=<key>,<first second>,<period seconds> holds key for 0.15s at each period */
int nnhid_scripted(int vk) {
    static int parsed, want, first, period;
    static uint64_t start;

    if (!parsed) {
        const char *s = getenv("WT_PRESS");
        char k = 0;
        parsed = 1;
        start = script_time_ms();
        if (s && sscanf(s, "%c,%d,%d", &k, &first, &period) == 3 && period > 0) {
            want = (k == '!') ? VK_RETURN : k;
        }
    }
    if (!want || vk != want) return 0;

    long long ms = (long long)(script_time_ms() - start) - (long long)first * 1000LL;
    return (ms >= 0 && ms % (period * 1000LL) < 150);
}

#define SCRIPT_MAX 4096
static struct {
    double at;
    double len;
    char keys[12];
    int said;
} g_script[SCRIPT_MAX];

static int g_script_count = -1;
static uint64_t g_script_start;

static int script_vk(char k) {
    switch (k) {
    case '!': return VK_RETURN;
    case '-': return VK_BACK;
    case 'u': return VK_UP;
    case 'd': return VK_DOWN;
    case 'l': return VK_LEFT;
    case 'r': return VK_RIGHT;
    default:  return (int)k;
    }
}

int nnhid_script_key(int vk) {
    if (g_script_count < 0) {
        const char *s = getenv("WT_SCRIPT");
        g_script_count = 0;
        g_script_start = script_time_ms();
        while (s && *s && g_script_count < SCRIPT_MAX) {
            double at = 0, len = 0.15;
            char keys[12] = "";
            int used = 0;
            if (sscanf(s, " %lf+%lf:%11[^ ]%n", &at, &len, keys, &used) < 3 &&
                (len = 0.15, sscanf(s, " %lf:%11[^ ]%n", &at, keys, &used) < 2)) {
                break;
            }
            g_script[g_script_count].at = at;
            g_script[g_script_count].len = len;
            strncpy(g_script[g_script_count++].keys, keys, sizeof(g_script[0].keys) - 1);
            s += used;
        }
        if (g_script_count > 0) {
            printf("input script: %d steps\n", g_script_count);
        }
    }
    double t = (double)(script_time_ms() - g_script_start) / 1000.0;
    for (int i = 0; i < g_script_count; i++) {
        if (t < g_script[i].at || t >= g_script[i].at + g_script[i].len) {
            continue;
        }
        if (!g_script[i].said) {
            g_script[i].said = 1;
            printf("input script: t=%.1f s keys %s\n", t, g_script[i].keys);
        }
        for (const char *k = g_script[i].keys; *k; k++) {
            if (script_vk(*k) == vk) return 1;
        }
    }
    return 0;
}

#define SEQ_MAX 256
#define MARK_MAX 128
enum { SEQ_KEYS = 0, SEQ_MARK, SEQ_DRAWS, SEQ_UNTIL };
static struct {
    int wait;
    int hold;
    int kind;
    int lo;
    int hi;
    int need;
    char keys[12];
    char mark[40];
} g_seq[SEQ_MAX];

static int g_seq_count = -1;
static int g_seq_index;
static int g_seq_left;
static int g_seq_holding;
static int g_seq_run;
static char g_marks[MARK_MAX][40];
static volatile int32_t g_mark_count;
static volatile int32_t g_frame_draws_seen = -1;
static int64_t g_seq_polls;

int64_t nnhid_seq_polls(void) {
    return g_seq_polls;
}

int nnhid_frame_draws_seen(void) {
    return (int)g_frame_draws_seen;
}

void input_mark(const char *what) {
    int32_t i = __sync_fetch_and_add(&g_mark_count, 1);
    if (i < MARK_MAX) {
        strncpy(g_marks[i], what, sizeof(g_marks[i]) - 1);
        __sync_synchronize();
    }
}

void input_frame_draws(int draws) {
    g_frame_draws_seen = draws;
}

int nnhid_mark_seen(const char *what) {
    int32_t n = g_mark_count;
    for (int32_t i = 0; i < n && i < MARK_MAX; i++) {
        if (strcmp(g_marks[i], what) == 0) return 1;
    }
    return 0;
}

static void seq_begin(int i) {
    g_seq_index = i;
    g_seq_holding = 0;
    g_seq_run = 0;
    g_seq_left = (i < g_seq_count) ? g_seq[i].wait : 0;
}

void nnhid_seq_tick(void) {
    if (g_seq_count < 0) {
        const char *s = getenv("WT_SEQ");
        g_seq_count = 0;
        while (s && *s && g_seq_count < SEQ_MAX) {
            char tok[60];
            int used = 0;
            if (sscanf(s, " %59[^ \t\r\n]%n", tok, &used) < 1) break;
            s += used;
            memset(&g_seq[g_seq_count], 0, sizeof(g_seq[0]));
            g_seq[g_seq_count].hold = 8;
            if (!strncmp(tok, "@until:", 7)) {
                g_seq[g_seq_count].kind = SEQ_UNTIL;
                g_seq[g_seq_count].need = 20;
                g_seq[g_seq_count].wait = 200;
                const char *k = strchr(tok + 7, ':');
                if (sscanf(tok + 7, "%d-%d/%d", &g_seq[g_seq_count].lo, &g_seq[g_seq_count].hi, &g_seq[g_seq_count].need) < 2 ||
                    !k || sscanf(k + 1, "%11[^/]/%d", g_seq[g_seq_count].keys, &g_seq[g_seq_count].wait) < 1) {
                    printf("input sequence: bad step %s\n", tok);
                    break;
                }
            } else if (!strncmp(tok, "@draws:", 7)) {
                g_seq[g_seq_count].kind = SEQ_DRAWS;
                g_seq[g_seq_count].need = 20;
                if (sscanf(tok + 7, "%d-%d/%d", &g_seq[g_seq_count].lo, &g_seq[g_seq_count].hi, &g_seq[g_seq_count].need) < 2) {
                    printf("input sequence: bad step %s\n", tok);
                    break;
                }
            } else if (tok[0] == '@') {
                g_seq[g_seq_count].kind = SEQ_MARK;
                strncpy(g_seq[g_seq_count].mark, tok + 1, sizeof(g_seq[0].mark) - 1);
            } else if (sscanf(tok, "%d:%11[^/]/%d", &g_seq[g_seq_count].wait, g_seq[g_seq_count].keys, &g_seq[g_seq_count].hold) < 1) {
                printf("input sequence: bad step %s\n", tok);
                break;
            }
            g_seq_count++;
        }
        if (g_seq_count > 0) printf("input sequence: %d steps\n", g_seq_count);
        seq_begin(0);
    }

    {
        static int hz = -1;
        static uint64_t t0;
        static int64_t done;
        if (hz < 0) {
            const char *e = getenv("WT_SEQ_HZ");
            hz = e ? atoi(e) : 0;
        }
        if (hz > 0) {
            uint64_t now = script_time_ms();
            if (!t0) t0 = now;
            if (done >= (int64_t)((now - t0) * (uint64_t)hz / 1000ULL + 1ULL)) return;
            done++;
        }
    }

    g_seq_polls++;
    {
        static int every = -1;
        if (every < 0) every = getenv("WT_SEQ_LOG") ? atoi(getenv("WT_SEQ_LOG")) : 0;
        if (every > 0 && g_seq_polls % every == 0) {
            printf("input sequence: poll %lld: %d draws\n", (long long)g_seq_polls, (int)g_frame_draws_seen);
        }
    }

    if (g_seq_index >= g_seq_count) return;

    if (g_seq[g_seq_index].kind == SEQ_MARK) {
        if (nnhid_mark_seen(g_seq[g_seq_index].mark)) {
            printf("input sequence: poll %lld step %d: %s seen\n",
                   (long long)g_seq_polls, g_seq_index, g_seq[g_seq_index].mark);
            seq_begin(g_seq_index + 1);
        }
        return;
    }

    if (g_seq[g_seq_index].kind == SEQ_UNTIL) {
        int32_t d = g_frame_draws_seen;
        static int since;
        if (g_seq_run == 0 && !g_seq_holding && g_seq_left == g_seq[g_seq_index].wait) {
            since = g_seq[g_seq_index].wait;
        }
        g_seq_left = 0;
        g_seq_run = (d >= g_seq[g_seq_index].lo && d <= g_seq[g_seq_index].hi) ? g_seq_run + 1 : 0;
        if (g_seq_run >= g_seq[g_seq_index].need && !g_seq_holding) {
            printf("input sequence: poll %lld step %d: %d..%d draws per frame for %d polls (now %d)\n",
                   (long long)g_seq_polls, g_seq_index, g_seq[g_seq_index].lo, g_seq[g_seq_index].hi,
                   g_seq[g_seq_index].need, (int)d);
            seq_begin(g_seq_index + 1);
            return;
        }
        since++;
        if (g_seq_holding && since >= 8) g_seq_holding = 0;
        if (!g_seq_holding && since >= g_seq[g_seq_index].wait && g_seq_run == 0) {
            g_seq_holding = 1;
            since = 0;
            printf("input sequence: poll %lld step %d keys %s for 8 (%d draws), repeated until %d..%d draws\n",
                   (long long)g_seq_polls, g_seq_index, g_seq[g_seq_index].keys, (int)d,
                   g_seq[g_seq_index].lo, g_seq[g_seq_index].hi);
        }
        return;
    }

    if (g_seq[g_seq_index].kind == SEQ_DRAWS) {
        int32_t d = g_frame_draws_seen;
        g_seq_run = (d >= g_seq[g_seq_index].lo && d <= g_seq[g_seq_index].hi) ? g_seq_run + 1 : 0;
        if (g_seq_run >= g_seq[g_seq_index].need) {
            printf("input sequence: poll %lld step %d: %d..%d draws per frame for %d polls (now %d)\n",
                   (long long)g_seq_polls, g_seq_index, g_seq[g_seq_index].lo, g_seq[g_seq_index].hi,
                   g_seq[g_seq_index].need, (int)d);
            seq_begin(g_seq_index + 1);
        }
        return;
    }

    if (g_seq_left > 0) {
        g_seq_left--;
        return;
    }
    if (!g_seq_holding) {
        if (!g_seq[g_seq_index].keys[0]) {
            seq_begin(g_seq_index + 1);
            return;
        }
        g_seq_holding = 1;
        g_seq_left = g_seq[g_seq_index].hold;
        printf("input sequence: poll %lld step %d keys %s for %d (%d draws)\n",
               (long long)g_seq_polls, g_seq_index, g_seq[g_seq_index].keys,
               g_seq[g_seq_index].hold, (int)g_frame_draws_seen);
        void nvn_front_shot_step(int step);
        nvn_front_shot_step(g_seq_index);
        return;
    }
    seq_begin(g_seq_index + 1);
}

int nnhid_seq_key(int vk) {
    if (g_seq_count <= 0 || g_seq_index >= g_seq_count || !g_seq_holding) return 0;
    for (const char *k = g_seq[g_seq_index].keys; *k; k++) {
        if (script_vk(*k) == vk) return 1;
    }
    return 0;
}

void nnhid_fight_shot_poll(int ticks) {
    static int list[16], n = -1, next;
    static long long ff;
    void nvn_front_shot_fight(int frame);
    if (n < 0) {
        const char *e = getenv("WT_SHOT_FIGHT");
        n = 0;
        while (e && *e && n < 16) {
            list[n++] = atoi(e);
            e = strchr(e, ',');
            if (e) e++;
        }
    }
    if (next >= n || !nnhid_mark_seen("fight")) return;
    ff += ticks;
    if (ff >= list[next]) {
        printf("shot: fight frame %lld reached at poll %lld (wanted %d): the next queued present is saved\n",
               ff, (long long)g_seq_polls, list[next]);
        fflush(stdout);
        nvn_front_shot_fight(list[next]);
        next++;
    }
}
