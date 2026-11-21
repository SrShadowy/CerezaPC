#pragma once
#include <stdio.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CEREZA_LOG_DEBUG = 0,
    CEREZA_LOG_INFO  = 1,
    CEREZA_LOG_WARN  = 2,
    CEREZA_LOG_ERROR = 3,
    CEREZA_LOG_FATAL = 4
} cereza_log_level_t;

void cereza_log_init(void);
void cereza_log_set_level(cereza_log_level_t level);
cereza_log_level_t cereza_log_get_level(void);
void cereza_log_write(cereza_log_level_t level, const char *tag, const char *fmt, ...);

#define LOG_D(tag, ...) cereza_log_write(CEREZA_LOG_DEBUG, tag, __VA_ARGS__)
#define LOG_I(tag, ...) cereza_log_write(CEREZA_LOG_INFO,  tag, __VA_ARGS__)
#define LOG_W(tag, ...) cereza_log_write(CEREZA_LOG_WARN,  tag, __VA_ARGS__)
#define LOG_E(tag, ...) cereza_log_write(CEREZA_LOG_ERROR, tag, __VA_ARGS__)
#define LOG_F(tag, ...) cereza_log_write(CEREZA_LOG_FATAL, tag, __VA_ARGS__)

#ifdef __cplusplus
}
#endif
