#include "aov_log.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

static int g_log_level = AOV_LOG_INFO;

static int parse_level(const char *value, int *level)
{
    if (!value || !*value || !level) return -1;
    if (!strcasecmp(value, "quiet") || !strcasecmp(value, "off")) {
        *level = AOV_LOG_QUIET;
        return 0;
    }
    if (!strcasecmp(value, "error") || !strcasecmp(value, "err")) {
        *level = AOV_LOG_ERROR;
        return 0;
    }
    if (!strcasecmp(value, "warn") || !strcasecmp(value, "warning")) {
        *level = AOV_LOG_WARN;
        return 0;
    }
    if (!strcasecmp(value, "info")) {
        *level = AOV_LOG_INFO;
        return 0;
    }
    if (!strcasecmp(value, "debug")) {
        *level = AOV_LOG_DEBUG;
        return 0;
    }
    if (!strcasecmp(value, "trace") || !strcasecmp(value, "verbose")) {
        *level = AOV_LOG_TRACE;
        return 0;
    }

    char *end = NULL;
    long parsed = strtol(value, &end, 0);
    if (end && *end == '\0' && parsed >= AOV_LOG_QUIET && parsed <= AOV_LOG_TRACE) {
        *level = (int)parsed;
        return 0;
    }
    return -1;
}

void aov_log_init_from_env(void)
{
    int level;
    if (parse_level(getenv("AOV_LOG_LEVEL"), &level) == 0)
        g_log_level = level;
}

int aov_log_enabled(aov_log_level_e level)
{
    return g_log_level >= (int)level && g_log_level != AOV_LOG_QUIET;
}

const char *aov_log_level_name(void)
{
    switch (g_log_level) {
    case AOV_LOG_QUIET: return "quiet";
    case AOV_LOG_ERROR: return "error";
    case AOV_LOG_WARN:  return "warn";
    case AOV_LOG_INFO:  return "info";
    case AOV_LOG_DEBUG: return "debug";
    case AOV_LOG_TRACE: return "trace";
    default: return "unknown";
    }
}

void aov_log_write(aov_log_level_e level, const char *tag, const char *fmt, ...)
{
    if (!aov_log_enabled(level)) return;

    FILE *stream = level <= AOV_LOG_ERROR ? stderr : stdout;
    fprintf(stream, "[%s]", tag ? tag : "AOV");
    if (level == AOV_LOG_ERROR)
        fputs("[ERR]", stream);
    else if (level == AOV_LOG_WARN)
        fputs("[WRN]", stream);
    fputc(' ', stream);

    va_list ap;
    va_start(ap, fmt);
    vfprintf(stream, fmt, ap);
    va_end(ap);
    fputc('\n', stream);
}
