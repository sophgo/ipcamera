#ifndef AOV_WAKEUP_H
#define AOV_WAKEUP_H

#include <stdint.h>

typedef enum {
    AOV_WAKEUP_TIMER = 1u << 0,
    AOV_WAKEUP_BUTTON = 1u << 1,
    AOV_WAKEUP_REQ = 1u << 2,
    AOV_WAKEUP_EXT0 = 1u << 3,
    AOV_WAKEUP_EXT1 = 1u << 4,
    AOV_WAKEUP_UNKNOWN = 1u << 5,
} aov_wakeup_source_e;

typedef struct {
    unsigned int sources; /* Multiple inputs can be latched together. */
    uint32_t rtc_reason, wake_mask, wkint, wdt_status;
    uint64_t cycle;
} aov_wakeup_info_s;

unsigned int aov_wakeup_decode(uint32_t reason, uint32_t mask,
                              uint32_t wkint, uint32_t wdt_status);
/* Custom WDT period at the board's STR clock, nominally 32768Hz. */
int aov_wakeup_wdt_period(int milliseconds, uint32_t *torr, uint32_t *toc);

/* Caller serializes access. An initial held key is not a new press. */
typedef struct {
    int raw_pressed, stable_pressed, pending, suppress_until_release;
    uint64_t changed_ms;
} aov_button_filter_s;
void aov_button_filter_init(aov_button_filter_s *button, int pressed, uint64_t now);
void aov_button_filter_update(aov_button_filter_s *button, int pressed,
                              uint64_t now, unsigned int debounce_ms);
void aov_button_filter_resume(aov_button_filter_s *button, int pressed,
                              uint64_t now, int button_wakeup);
int aov_button_filter_take(aov_button_filter_s *button);

#endif
