#ifndef __AOV_LOG_H__
#define __AOV_LOG_H__

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    AOV_LOG_QUIET = -1,
    AOV_LOG_ERROR = 0,
    AOV_LOG_WARN  = 1,
    AOV_LOG_INFO  = 2,
    AOV_LOG_DEBUG = 3,
    AOV_LOG_TRACE = 4,
} aov_log_level_e;

void aov_log_init_from_env(void);
int aov_log_enabled(aov_log_level_e level);
const char *aov_log_level_name(void);
void aov_log_write(aov_log_level_e level, const char *tag, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

#define AOV_LOG(fmt, ...) aov_log_write(AOV_LOG_INFO, AOV_LOG_TAG, fmt, ##__VA_ARGS__)
#define AOV_WARN(fmt, ...) aov_log_write(AOV_LOG_WARN, AOV_LOG_TAG, fmt, ##__VA_ARGS__)
#define AOV_DBG(fmt, ...) aov_log_write(AOV_LOG_DEBUG, AOV_LOG_TAG, fmt, ##__VA_ARGS__)
#define AOV_TRACE(fmt, ...) aov_log_write(AOV_LOG_TRACE, AOV_LOG_TAG, fmt, ##__VA_ARGS__)
#define AOV_ERR(fmt, ...) aov_log_write(AOV_LOG_ERROR, AOV_LOG_TAG, fmt, ##__VA_ARGS__)
#define AOV_LOG_DEBUG_ENABLED() aov_log_enabled(AOV_LOG_DEBUG)
#define AOV_LOG_TRACE_ENABLED() aov_log_enabled(AOV_LOG_TRACE)

#ifdef __cplusplus
}
#endif

#endif /* __AOV_LOG_H__ */
