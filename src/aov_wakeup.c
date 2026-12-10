#include "aov_wakeup.h"

unsigned int aov_wakeup_decode(uint32_t reason, uint32_t mask,
                              uint32_t wkint, uint32_t wdt_status)
{
    if ((reason & 15u) != 9u) return AOV_WAKEUP_UNKNOWN;
    unsigned int sources = 0;
    uint32_t input = reason >> 16;
    if ((mask & (1u << 4)) && !(input & (1u << 3))) sources |= AOV_WAKEUP_BUTTON;
    if ((mask & 1u) && (input & (1u << 5))) sources |= AOV_WAKEUP_EXT0;
    if ((mask & 2u) && (input & (1u << 6))) sources |= AOV_WAKEUP_EXT1;
    if ((mask & (1u << 5)) && (input & (1u << 7))) sources |= AOV_WAKEUP_TIMER;
    if ((mask & (1u << 6)) && (input & (1u << 14))) {
        if ((wkint & (1u << 6)) || (wdt_status & 1u)) sources |= AOV_WAKEUP_TIMER;
        else sources |= AOV_WAKEUP_REQ | AOV_WAKEUP_UNKNOWN;
    }
    return sources ? sources : AOV_WAKEUP_UNKNOWN;
}

int aov_wakeup_wdt_period(int milliseconds, uint32_t *torr, uint32_t *toc)
{
    if (!torr || !toc || milliseconds <= 0 || milliseconds > 60000) return -1;
    uint64_t ticks = ((uint64_t)milliseconds * 32768 + 999) / 1000;
    for (uint32_t top = 0; top < 16; ++top) {
        uint32_t scale = 1u << (top + 1);
        uint64_t count = (ticks + scale - 1) / scale;
        if (count && count <= 0xffff) {
            *torr = top | (top << 4); /* Initial and reload use the same range. */
            *toc = (uint32_t)count;
            return 0;
        }
    }
    return -1;
}

void aov_button_filter_init(aov_button_filter_s *button, int pressed, uint64_t now)
{
    *button = (aov_button_filter_s){
        .raw_pressed = !!pressed, .stable_pressed = !!pressed,
        .suppress_until_release = !!pressed, .changed_ms = now,
    };
}

void aov_button_filter_update(aov_button_filter_s *button, int pressed,
                              uint64_t now, unsigned int debounce_ms)
{
    pressed = !!pressed;
    if (pressed != button->raw_pressed) {
        button->raw_pressed = pressed;
        button->changed_ms = now;
    }
    if (now - button->changed_ms < debounce_ms) return;
    if (pressed != button->stable_pressed) {
        button->stable_pressed = pressed;
        if (pressed && !button->suppress_until_release) button->pending = 1;
    }
    if (!pressed) button->suppress_until_release = 0;
}

void aov_button_filter_resume(aov_button_filter_s *button, int pressed,
                              uint64_t now, int button_wakeup)
{
    if (button_wakeup) {
        /* The RTC event has already been delivered; don't reissue it as an
         * awake GPIO event when the same key is still held after resume. */
        aov_button_filter_init(button, pressed, now);
    } else {
        /* Debounce time does not accrue across STR. A release can re-arm the
         * next press without reusing the previous RTC's input snapshot. */
        button->raw_pressed = !!pressed;
        button->changed_ms = now;
    }
}

int aov_button_filter_take(aov_button_filter_s *button)
{
    int pending = button->pending;
    button->pending = 0;
    return pending;
}
