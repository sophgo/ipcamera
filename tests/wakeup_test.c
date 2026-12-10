#include <assert.h>
#include <stdio.h>
#include "aov_wakeup.h"

static void decode_tests(void)
{
    /* Actual consecutive board samples: previous BUTTON must not leak. */
    const uint32_t reason[] = {0x40090009, 0x00010009, 0x40090009, 0x00010009};
    for (unsigned int i = 0; i < 4; ++i) {
        int timer = !(i & 1);
        assert(aov_wakeup_decode(reason[i], 0x50, timer ? 0x40 : 0, timer) ==
               (timer ? AOV_WAKEUP_TIMER : AOV_WAKEUP_BUTTON));
    }
    assert(aov_wakeup_decode(0x40010009, 0x50, 0x40, 1) ==
           (AOV_WAKEUP_BUTTON | AOV_WAKEUP_TIMER));
    assert(aov_wakeup_decode(0x40090009, 0x50, 0, 1) == AOV_WAKEUP_TIMER);
    assert(aov_wakeup_decode(0x40090009, 0x50, 0x40, 0) == AOV_WAKEUP_TIMER);
    assert(aov_wakeup_decode(0x40090009, 0x50, 0, 0) ==
           (AOV_WAKEUP_REQ | AOV_WAKEUP_UNKNOWN));
    assert(aov_wakeup_decode(0x00010009, 0x40, 0, 0) == AOV_WAKEUP_UNKNOWN);
    assert(aov_wakeup_decode(0x40090009, 0x10, 0x40, 1) == AOV_WAKEUP_UNKNOWN);
    assert(aov_wakeup_decode(0x40010003, 0x50, 0x40, 1) == AOV_WAKEUP_UNKNOWN);
    assert(aov_wakeup_decode(0x00090009, 0x50, 0x40, 1) == AOV_WAKEUP_UNKNOWN);
    assert(aov_wakeup_decode(0x00880009, 0x20, 0, 0) == AOV_WAKEUP_TIMER);
    assert(aov_wakeup_decode(0x00680009, 3, 0, 0) == (AOV_WAKEUP_EXT0 | AOV_WAKEUP_EXT1));
    assert(aov_wakeup_decode(0x00680009, 0, 0, 0) == AOV_WAKEUP_UNKNOWN);
}

static void filter_tests(void)
{
    aov_button_filter_s b;
    aov_button_filter_init(&b, 0, 100);
    aov_button_filter_update(&b, 1, 101, 20);
    aov_button_filter_update(&b, 0, 108, 20); /* Bounce, not a press. */
    aov_button_filter_update(&b, 0, 130, 20);
    assert(!aov_button_filter_take(&b) && !b.stable_pressed);
    aov_button_filter_update(&b, 1, 150, 20);
    aov_button_filter_update(&b, 1, 169, 20);
    assert(!aov_button_filter_take(&b));
    aov_button_filter_update(&b, 1, 170, 20);
    assert(b.stable_pressed && aov_button_filter_take(&b));
    assert(!aov_button_filter_take(&b));
    aov_button_filter_update(&b, 1, 5000, 20);
    assert(!aov_button_filter_take(&b)); /* Held never retriggers. */
    aov_button_filter_update(&b, 0, 5010, 20);
    aov_button_filter_update(&b, 0, 5030, 20);
    aov_button_filter_update(&b, 1, 5040, 20);
    aov_button_filter_update(&b, 1, 5060, 20);
    assert(aov_button_filter_take(&b));

    aov_button_filter_resume(&b, 1, 6000, 1); /* RTC already delivered it. */
    aov_button_filter_update(&b, 1, 7000, 20);
    assert(b.stable_pressed && !aov_button_filter_take(&b));
    aov_button_filter_update(&b, 0, 7010, 20);
    aov_button_filter_update(&b, 0, 7030, 20);
    aov_button_filter_update(&b, 1, 7040, 20);
    aov_button_filter_update(&b, 1, 7060, 20);
    assert(aov_button_filter_take(&b));
    aov_button_filter_resume(&b, 0, 8000, 1); /* Already released by resume. */
    aov_button_filter_update(&b, 1, 8010, 20);
    aov_button_filter_update(&b, 1, 8030, 20);
    assert(aov_button_filter_take(&b));

    aov_button_filter_init(&b, 1, 9000); /* Held at startup is not a new press. */
    aov_button_filter_update(&b, 1, 9500, 20);
    assert(b.stable_pressed && !aov_button_filter_take(&b));
    aov_button_filter_update(&b, 0, 9510, 20);
    aov_button_filter_resume(&b, 0, 20000, 0);
    aov_button_filter_update(&b, 0, 20019, 20);
    assert(b.stable_pressed); /* Sleeping time cannot finish debounce. */
    aov_button_filter_update(&b, 0, 20020, 20);
    assert(!b.stable_pressed && !b.suppress_until_release);
}

static void period_tests(void)
{
    uint32_t torr, toc;
    assert(!aov_wakeup_wdt_period(1000, &torr, &toc));
    assert(torr == 0 && toc == 0x4000); /* Override the test's TORR=0x44. */
    const int intervals[] = {1, 500, 2000, 5000, 8000, 16000, 32000, 60000};
    for (unsigned int i = 0; i < sizeof(intervals) / sizeof(intervals[0]); ++i) {
        int ms = intervals[i];
        assert(!aov_wakeup_wdt_period(ms, &torr, &toc));
        assert((torr & 15) == (torr >> 4) && toc && toc <= 65535);
        uint64_t ticks = ((uint64_t)ms * 32768 + 999) / 1000;
        uint64_t scale = 1u << ((torr & 15) + 1);
        assert(toc * scale >= ticks && toc * scale - ticks < scale);
    }
    assert(aov_wakeup_wdt_period(0, &torr, &toc) == -1);
    assert(aov_wakeup_wdt_period(-1, &torr, &toc) == -1);
    assert(aov_wakeup_wdt_period(60001, &torr, &toc) == -1);
    assert(aov_wakeup_wdt_period(1000, NULL, &toc) == -1);
    assert(aov_wakeup_wdt_period(1000, &torr, NULL) == -1);
}

int main(void)
{
    decode_tests();
    filter_tests();
    period_tests();
    puts("board wake samples, mixed/unknown/masked sources, debounce and WDT periods: PASS");
    return 0;
}
