#include "aegis_common.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

static pthread_mutex_t  g_log_mu    = PTHREAD_MUTEX_INITIALIZER;
static aegis_log_level_t g_log_lvl  = AEGIS_LOG_LVL_INFO;

static const char *level_str(aegis_log_level_t lvl) {
    switch (lvl) {
        case AEGIS_LOG_LVL_DEBUG: return "DEBUG";
        case AEGIS_LOG_LVL_INFO:  return "INFO ";
        case AEGIS_LOG_LVL_WARN:  return "WARN ";
        case AEGIS_LOG_LVL_ERR:   return "ERROR";
        default:                  return "INFO ";
    }
}

void aegis_log_set_level(aegis_log_level_t level) {
    pthread_mutex_lock(&g_log_mu);
    g_log_lvl = level;
    pthread_mutex_unlock(&g_log_mu);
}

void aegis_log_msg(aegis_log_level_t level, const char *file, int line,
                   const char *fmt, ...) {
    struct timespec ts;
    struct tm tm_buf;
    char time_str[32];
    va_list args;

    pthread_mutex_lock(&g_log_mu);
    if (level < g_log_lvl) {
        pthread_mutex_unlock(&g_log_mu);
        return;
    }

    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
        ts.tv_sec  = 0;
        ts.tv_nsec = 0;
    }
    if (localtime_r(&ts.tv_sec, &tm_buf) != NULL) {
        if (strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", &tm_buf) == 0) {
            snprintf(time_str, sizeof(time_str), "0000-00-00 00:00:00");
        }
    } else {
        snprintf(time_str, sizeof(time_str), "0000-00-00 00:00:00");
    }

    fprintf(stderr, "[%s.%03ld] [%s] %s:%d: ",
            time_str,
            ts.tv_nsec / 1000000L,
            level_str(level),
            file != NULL ? file : "?",
            line);

    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);

    fputc('\n', stderr);
    fflush(stderr);
    pthread_mutex_unlock(&g_log_mu);
}
