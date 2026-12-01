/*
 * CerezaPC cvk — pipeline workers: graphics and compute pipelines are made here, off the submitting thread.
 * The pipeline cache is not kept on disk: the drivers keep their own (RADV: ~/.cache/mesa_shader_cache), and RADV
 * puts nothing useful in the application's (a run left 13 KB).
 * Linux First: POSIX / C11. Budget: <= 300 lines.
 *
 * A job is a function and its argument (cvk_pipe.c builds one pipeline per job). Whoever waits for a pipeline waits on
 * its state word: 0 while it is being made, 1 made, -1 failed (cvk_pipeq_done sets it and wakes the waiters).
 * Two queues: CVK_PIPEQ_NOW (a draw or dispatch waits for it) is always taken before CVK_PIPEQ_LATER (pipeline
 * libraries made ahead, optimized links).
 * Workers: half the CPU threads (at least 1, at most 8), below the game's threads in priority (nice), as the shader
 * workers (cvk_shq.c), which are idle by the time most of this work comes.
 */
#include <errno.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "cvk_sh.h"
#include "os_proc.h"                /* os_cpu_count / os_worker_below_normal (Fase 8.1) */

#define CVK_PIPEQ_MAX_WORKERS 8

typedef struct PJob {
    void (*fn)(void *);
    void *arg;
    struct PJob *next;
} PJob;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_work = PTHREAD_COND_INITIALIZER, g_done = PTHREAD_COND_INITIALIZER;
static PJob *g_head[2], *g_tail[2];        /* CVK_PIPEQ_NOW, CVK_PIPEQ_LATER */
static int g_workers, g_busy;
static long g_jobs[2];

static pthread_once_t g_cache_once = PTHREAD_ONCE_INIT;
static VkPipelineCache g_cache;

/* one cache for every pipeline of the run: a stage pair met again under other state reuses the driver's work */
static void cache_open(void) {
    VkPipelineCacheCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    vkCreatePipelineCache(g_cvk.dev, &ci, NULL, &g_cache);
}

VkPipelineCache cvk_pipeq_cache(void) {
    pthread_once(&g_cache_once, cache_open);
    return g_cache;
}

static void *worker(void *arg) {
    (void)arg;
    if (os_worker_below_normal() == -1) { /* a lower priority is a wish: the workers run anyway */ }
    for (;;) {
        pthread_mutex_lock(&g_lock);
        while (!g_head[0] && !g_head[1]) pthread_cond_wait(&g_work, &g_lock);
        int q = g_head[CVK_PIPEQ_NOW] ? CVK_PIPEQ_NOW : CVK_PIPEQ_LATER;
        PJob *j = g_head[q];
        g_head[q] = j->next;
        if (!g_head[q]) g_tail[q] = NULL;
        g_busy++;
        pthread_mutex_unlock(&g_lock);
        j->fn(j->arg);
        free(j);
        pthread_mutex_lock(&g_lock);
        g_busy--;
        pthread_mutex_unlock(&g_lock);
    }
    return NULL;
}

static void start_workers(void) {
    long n = os_cpu_count() / 2;
    if (n < 1) n = 1;
    if (n > CVK_PIPEQ_MAX_WORKERS) n = CVK_PIPEQ_MAX_WORKERS;
    for (long i = 0; i < n; i++) {
        pthread_t t;
        if (pthread_create(&t, NULL, worker, NULL) == 0) {
            pthread_detach(t);
            g_workers++;
        }
    }
    LOG_I("CVK", "pipeline workers: %d", g_workers);
}

/* 0: no worker could be started (or no memory): the caller makes the pipeline itself */
int cvk_pipeq_run(int queue, void (*fn)(void *), void *arg) {
    PJob *j = calloc(1, sizeof *j);
    if (!j) return 0;
    j->fn = fn;
    j->arg = arg;
    pthread_mutex_lock(&g_lock);
    if (!g_workers) start_workers();
    if (!g_workers) {
        pthread_mutex_unlock(&g_lock);
        free(j);
        return 0;
    }
    if (g_tail[queue]) g_tail[queue]->next = j; else g_head[queue] = j;
    g_tail[queue] = j;
    g_jobs[queue]++;
    pthread_cond_signal(&g_work);
    pthread_mutex_unlock(&g_lock);
    return 1;
}

void cvk_pipeq_done(volatile int *state, int value) {
    pthread_mutex_lock(&g_lock);
    __atomic_store_n(state, value, __ATOMIC_RELEASE);
    pthread_cond_broadcast(&g_done);
    pthread_mutex_unlock(&g_lock);
}

/* waits while *state is 0, at most ms milliseconds (ms < 0: until it is set); returns *state */
int cvk_pipeq_wait(volatile int *state, double ms) {
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    if (ms >= 0) {
        long long ns = until.tv_nsec + (long long)(ms * 1e6);
        until.tv_sec += (time_t)(ns / 1000000000LL);
        until.tv_nsec = (long)(ns % 1000000000LL);
    }
    pthread_mutex_lock(&g_lock);
    while (__atomic_load_n(state, __ATOMIC_ACQUIRE) == 0) {
        if (ms < 0) {
            pthread_cond_wait(&g_done, &g_lock);
        } else if (pthread_cond_timedwait(&g_done, &g_lock, &until) == ETIMEDOUT) {
            break;
        }
    }
    int st = __atomic_load_n(state, __ATOMIC_ACQUIRE);
    pthread_mutex_unlock(&g_lock);
    return st;
}

void cvk_pipeq_report(FILE *out) {
    pthread_mutex_lock(&g_lock);
    fprintf(out, "cvk: pipeline jobs %ld now + %ld later on %d workers (%d busy)\n", g_jobs[0], g_jobs[1], g_workers,
            g_busy);
    pthread_mutex_unlock(&g_lock);
}
