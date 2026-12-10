/* Run the real platform STR code against memory-backed registers. No /dev/mem
 * access: sysfs STR and console/clock operations are replaced in this test. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdarg.h>

static int fake_open(const char *path, int flags, ...);
static ssize_t fake_write(int fd, const void *buf, size_t count);
static int fake_close(int fd);
static int fake_isatty(int fd);
static int fake_ioctl(int fd, unsigned long request, ...);
static int fake_clock_gettime(clockid_t clock, struct timespec *ts);
static int fake_usleep(useconds_t usec);
#define open fake_open
#define write fake_write
#define close fake_close
#define isatty fake_isatty
#define ioctl fake_ioctl
#define clock_gettime fake_clock_gettime
#define usleep fake_usleep
#include "../src/aov_platform.c"
#undef open
#undef write
#undef close
#undef isatty
#undef ioctl
#undef clock_gettime
#undef usleep

static uint32_t regs[5][1024];
static int open_failed, write_result = 4, writes, closes;
static uint32_t next_reason, next_wkint, next_status, next_live;
static uint32_t expected_crr = 0x76;
static int console_mode; /* 0=file, 1=ready, 2=queued, 3=HW busy, 4=EINTR, 5=unsupported, 6=EIO. */
static int console_fail_fd = -1; /* -1=both, otherwise only this output fails. */
static uint64_t poll_us;

static int fake_isatty(int fd)
{
    assert(fd == STDOUT_FILENO || fd == STDERR_FILENO);
    return console_mode != 0;
}
static int fake_ioctl(int fd, unsigned long request, ...)
{
    assert(fd == STDOUT_FILENO || fd == STDERR_FILENO);
    va_list args;
    va_start(args, request);
    int *value = va_arg(args, int *);
    va_end(args);
    int mode = console_fail_fd >= 0 && fd != console_fail_fd ? 1 : console_mode;
    if (mode == 4) { errno = EINTR; return -1; }
    if (mode == 5) { errno = ENOTTY; return -1; }
    if (mode == 6) { errno = EIO; return -1; }
    if (request == TIOCOUTQ) *value = mode == 2 ? 32 : 0;
    else {
        assert(request == TIOCSERGETLSR);
        *value = mode == 3 ? 0 : TIOCSER_TEMT;
    }
    return 0;
}
static int fake_clock_gettime(clockid_t clock, struct timespec *ts)
{
    if (clock != CLOCK_MONOTONIC) return clock_gettime(clock, ts);
    ts->tv_sec = 1 + poll_us / 1000000;
    ts->tv_nsec = (poll_us % 1000000) * 1000;
    return 0;
}
static int fake_usleep(useconds_t usec) { poll_us += usec; return 0; }

static int fake_open(const char *path, int flags, ...)
{
    assert(!strcmp(path, "/sys/power/state") && flags == O_WRONLY);
    if (open_failed) { errno = EACCES; return -1; }
    return 100;
}
static int fake_close(int fd) { assert(fd == 100); ++closes; return 0; }
static ssize_t fake_write(int fd, const void *buf, size_t count)
{
    assert(fd == 100 && count == 4 && !memcmp(buf, "mem\n", 4));
    assert(atomic_load(&g_suspend_window));
    assert(regs[0][0x34 / 4] & (1u << 26));
    assert(regs[3][0x04 / 4] == 0 && regs[3][0x1c / 4] == 0x4000);
    assert(regs[3][0x0c / 4] == expected_crr && regs[3][0] == 0xff);
    ++writes;
    if (write_result != 4) { errno = EBUSY; return write_result; }
    regs[1][0xf8 / 4] = next_reason;
    regs[0][0x94 / 4] = next_wkint;
    regs[3][0x10 / 4] = next_status;
    regs[1][0xdc / 4] = next_live;
    return 4;
}

static void assert_stopped(void)
{
    assert(!(regs[0][0x34 / 4] & (1u << 26)));
    assert(!g_wdt_running);
    assert(!atomic_load(&g_suspend_window));
}

int main(void)
{
    for (size_t i = 0; i < 5; ++i) g_mmio[i]->regs = regs[i];
    regs[1][0xbc / 4] = 0x1500;
    regs[1][0x6c / 4] = 0x1e;
    regs[4][0x98 / 4] = 0xa7;
    regs[3][0x04 / 4] = 0x44; /* Inherit standalone 16s test. */
    regs[1][0xdc / 4] = 0x10; /* Key released. */
    AOV_CONFIG_S cfg = aov_config_get_default();
    cfg.wakeup_interval_ms = 1000; /* Keep the original 1s lifecycle fixture. */
    assert(!platform_setup_wdt_wakeup(&cfg));
    g_button_debounce_ms = cfg.button_debounce_ms;
    aov_button_filter_init(&g_button, 0, platform_time_ms());
    assert(regs[1][0xbc / 4] == 0x1550); /* Preserve ST_OFF field. */
    assert(regs[1][0x6c / 4] == 0x1c && regs[4][0x98 / 4] == 0xa0);
    assert(regs[2][0x84 / 4] == 0 && regs[0][0x38 / 4] == 0xbf);
    assert(regs[3][0x04 / 4] == 0 && regs[3][0x1c / 4] == 0x4000);
    assert(regs[3][0] == 0xff); /* Period/mode already configured before any STR. */
    assert_stopped();

    aov_wakeup_info_s wake;
    const uint32_t reasons[] = {0x40090009, 0x40090009, 0x00010009, 0x40090009, 0x00010009, 0x40010009};
    const int completed = sizeof(reasons) / sizeof(reasons[0]);
    for (unsigned int i = 0; i < (unsigned int)completed; ++i) {
        int button = i == 2 || i >= 4, timer = i != 2 && i != 4;
        next_reason = reasons[i]; next_wkint = timer ? 0x40 : 0;
        next_status = timer; next_live = button ? 0 : 0x10;
        regs[3][0x0c / 4] = 0x23;
        expected_crr = g_wdt_running ? 0x23 : 0x76;
        assert(!aov_platform_suspend());
        if (button) assert_stopped();
        else assert(g_wdt_running && (regs[0][0x34 / 4] & (1u << 26)));
        assert(aov_platform_take_wakeup(NULL) == -1); /* Doesn't consume. */
        assert(aov_platform_take_wakeup(&wake) == 1);
        assert(wake.cycle == i + 1 && wake.rtc_reason == next_reason);
        assert(wake.wdt_status == next_status && wake.wkint == next_wkint);
        assert(wake.sources == (unsigned int)((button ? AOV_WAKEUP_BUTTON : 0) |
                                              (timer ? AOV_WAKEUP_TIMER : 0)));
        assert(!aov_platform_take_wakeup(&wake));
        assert(!aov_platform_take_button_event()); /* No duplicate after STR. */
        if (button) {
            aov_button_filter_update(&g_button, 1, platform_time_ms() + 100, 20);
            assert(!aov_platform_take_button_event());
        }
        regs[1][0xdc / 4] = 0x10;
        regs[3][0x10 / 4] = 0; /* Model the hardware EOI read clearing IRQ. */
        aov_button_filter_init(&g_button, 0, platform_time_ms());
    }
    assert(writes == completed && closes == completed);

    /* An unconsumed old record must be invalidated on failure or defer. */
    g_wakeup_available = 1;
    regs[1][0xdc / 4] = 0;
    assert(aov_platform_suspend() == AOV_SUSPEND_BUTTON_PENDING);
    assert(!aov_platform_take_wakeup(&wake) && writes == completed);
    assert_stopped();
    regs[1][0xdc / 4] = 0x10;
    aov_button_filter_init(&g_button, 0, platform_time_ms());
    g_button.pending = 1;
    assert(aov_platform_suspend() == AOV_SUSPEND_BUTTON_PENDING);
    assert(aov_platform_take_button_event() == 1 && !aov_platform_take_button_event());
    assert(writes == completed);

    open_failed = 1; g_wakeup_available = 1;
    assert(aov_platform_suspend() == -1);
    assert(!aov_platform_take_wakeup(&wake));
    open_failed = 0;
    for (int n = 0; n < 2; ++n) {
        write_result = n ? 2 : -1; g_wakeup_available = 1;
        assert(aov_platform_suspend() == -1);
        assert(!aov_platform_take_wakeup(&wake));
        assert_stopped();
    }
    assert(g_suspend_cycle == (unsigned int)completed);

    /* Subsequent STR does not rewrite period registers. Reject an externally
     * changed range instead of quietly arming the inherited 16s timeout. */
    regs[3][0x04 / 4] = 0x44; g_wakeup_available = 1;
    int calls_before = writes;
    assert(aov_platform_suspend() == -1 && writes == calls_before);
    assert(regs[3][0x04 / 4] == 0x44 && !aov_platform_take_wakeup(&wake));
    assert_stopped();
    regs[3][0x04 / 4] = 0;
    write_result = 4; next_reason = 0x40010003;
    expected_crr = 0x76;
    next_live = 0x10;
    assert(!aov_platform_suspend());
    assert(aov_platform_take_wakeup(&wake) == 1 && wake.sources == AOV_WAKEUP_UNKNOWN);
    assert_stopped();

    /* If the next IRQ arrives while LOW is processing, fail before STR;
     * don't silently kick the timer and disguise a missed period. */
    regs[3][0x10 / 4] = 0;
    assert(!platform_arm_wdt());
    regs[3][0x10 / 4] = 1;
    g_wakeup_available = 1;
    calls_before = writes;
    assert(aov_platform_suspend() == -1 && writes == calls_before);
    assert(!aov_platform_take_wakeup(&wake));
    assert_stopped();
    regs[3][0x10 / 4] = 0;

    /* Empty/unsupported consoles return immediately. Each busy/EINTR output
     * has a 500ms polling limit; timeout/errors must still permit STR. */
    for (console_mode = 1; console_mode <= 5; ++console_mode) {
        uint64_t before_poll = poll_us;
        int busy = console_mode >= 2 && console_mode <= 4;
        assert((platform_drain_terminal(stdout) != 0) == busy);
        assert((platform_drain_terminal(stderr) != 0) == busy);
        assert(poll_us - before_poll == (busy ? 1000000u : 0u));
        if (busy) assert(errno == ETIMEDOUT);
    }
    const int failures[] = {2, 3, 4, 6};
    for (console_fail_fd = STDOUT_FILENO; console_fail_fd <= STDERR_FILENO; ++console_fail_fd) {
        for (size_t i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i) {
            console_mode = failures[i];
            next_reason = 0x40090009; next_wkint = 0x40; next_status = 1; next_live = 0x10;
            regs[3][0x10 / 4] = 0;
            aov_button_filter_init(&g_button, 0, platform_time_ms());
            expected_crr = g_wdt_running ? 0x23 : 0x76;
            regs[3][0x0c / 4] = 0x23;
            uint64_t before_poll = poll_us;
            calls_before = writes;
            assert(!platform_arm_wdt());
            g_wakeup_available = 1;
            uint64_t previous_cycle = g_suspend_cycle;
            assert(!aov_platform_suspend() && writes == calls_before + 1);
            assert(poll_us - before_poll == (console_mode == 6 ? 0u : 500000u));
            assert(g_wdt_running && (regs[0][0x34 / 4] & (1u << 26)));
            assert(aov_platform_take_wakeup(&wake) == 1 && wake.sources == AOV_WAKEUP_TIMER);
            assert(wake.cycle == previous_cycle + 1 && !aov_platform_take_wakeup(&wake));
            assert(regs[3][0x0c / 4] == expected_crr); /* TIMER still preserves countdown. */
        }
    }
    console_fail_fd = -1;
    console_mode = 1;
    regs[3][0x10 / 4] = 0;
    expected_crr = 0x23;
    uint64_t before_poll = poll_us;
    calls_before = writes;
    assert(!aov_platform_suspend() && writes == calls_before + 1);
    assert(poll_us == before_poll && g_wdt_running);
    assert(aov_platform_take_wakeup(&wake) == 1 && wake.sources == AOV_WAKEUP_TIMER);
    console_mode = 0;

    cfg.wakeup_interval_ms = 5000; /* Longer window for the current button test. */
    assert(!platform_setup_wdt_wakeup(&cfg));
    assert(regs[3][0x04 / 4] == 0x11 && regs[3][0x1c / 4] == 0xa000);
    assert_stopped();
    assert(!platform_arm_wdt());
    assert(regs[0][0x34 / 4] & (1u << 26));
    assert(regs[3][0x0c / 4] == 0x76);
    aov_platform_pause_wdt();
    assert_stopped();
    puts("platform STR setup, periodic TIMER without kick, BUTTON pause/restart, overrun guard, "
         "per-cycle evidence, 500ms nonfatal console wait and failure/defer cleanup: PASS");
    return 0;
}
