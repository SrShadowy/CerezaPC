#include "cereza_log.h"
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static cereza_log_level_t s_log_level = CEREZA_LOG_INFO;
static int s_initialized = 0;
static FILE *s_log_file = NULL;

static const char *level_names[] = {
    "DEBUG",
    "INFO ",
    "WARN ",
    "ERROR",
    "FATAL"
};

void cereza_log_init(void) {
    if (s_initialized) return;
    s_initialized = 1;

    const char *env_lvl = getenv("CEREZA_LOG_LEVEL");
    if (env_lvl) {
        if (!strcasecmp(env_lvl, "DEBUG")) s_log_level = CEREZA_LOG_DEBUG;
        else if (!strcasecmp(env_lvl, "INFO")) s_log_level = CEREZA_LOG_INFO;
        else if (!strcasecmp(env_lvl, "WARN") || !strcasecmp(env_lvl, "WARNING")) s_log_level = CEREZA_LOG_WARN;
        else if (!strcasecmp(env_lvl, "ERROR")) s_log_level = CEREZA_LOG_ERROR;
        else if (!strcasecmp(env_lvl, "FATAL")) s_log_level = CEREZA_LOG_FATAL;
    }

    const char *log_path = getenv("CEREZA_LOG_FILE");
    if (log_path && *log_path) {
        s_log_file = fopen(log_path, "a");
    }
}

void cereza_log_set_level(cereza_log_level_t level) {
    s_log_level = level;
}

cereza_log_level_t cereza_log_get_level(void) {
    return s_log_level;
}

void cereza_log_write(cereza_log_level_t level, const char *tag, const char *fmt, ...) {
    if (!s_initialized) cereza_log_init();
    if (level < s_log_level) return;

    time_t raw_time = time(NULL);
    struct tm tm_buf;
    localtime_r(&raw_time, &tm_buf);

    char time_str[32];
    strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", &tm_buf);

    char msg_buf[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg_buf, sizeof(msg_buf), fmt, args);
    va_end(args);

    const char *lvl_str = (level <= CEREZA_LOG_FATAL) ? level_names[level] : "UNKN ";
    const char *tag_str = tag ? tag : "Runtime";

    FILE *out = (level >= CEREZA_LOG_WARN) ? stderr : stdout;
    fprintf(out, "[%s] [%s] [%s] %s\n", time_str, lvl_str, tag_str, msg_buf);
    fflush(out);

    if (s_log_file) {
        fprintf(s_log_file, "[%s] [%s] [%s] %s\n", time_str, lvl_str, tag_str, msg_buf);
        fflush(s_log_file);
    }
}
