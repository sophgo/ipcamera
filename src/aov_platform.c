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

#include "aov_platform.h"

#define AOV_LOG_TAG "AOV_PLATFORM"
#include "aov_log.h"

static int g_pir_gpio_num = -1;

typedef struct {
    uintptr_t address;
    void *mapping;
    volatile uint32_t *regs;
} platform_mmio_s;

static platform_mmio_s g_rtc_ctrl = {.address = 0x05025000};
static platform_mmio_s g_rtc = {.address = 0x05026000};
static platform_mmio_s g_rtc_io = {.address = 0x05027000};
static platform_mmio_s g_wdt = {.address = 0x0502d000};
static platform_mmio_s g_pinmux = {.address = 0x03001000};
static platform_mmio_s *const g_mmio[] = {
    &g_rtc_ctrl, &g_rtc, &g_rtc_io, &g_wdt, &g_pinmux
};
static size_t g_page_size;
static uint32_t g_wdt_torr, g_wdt_toc;
static int g_wdt_running; /* Only the state controller changes the LOW timer. */
static uint64_t g_suspend_cycle;
static struct timespec g_last_resume_time;
static int g_have_last_resume_time;
static aov_wakeup_info_s g_wakeup;
static int g_wakeup_available;
static aov_low_profile_s g_low_profile;
static int g_have_low_profile;
static pthread_mutex_t g_button_lock = PTHREAD_MUTEX_INITIALIZER;
static aov_button_filter_s g_button;
static pthread_t g_button_thread;
static int g_button_thread_started;
static _Atomic int g_poll_running, g_suspend_window;
static unsigned int g_button_debounce_ms;

static uint32_t platform_read(const platform_mmio_s *block, unsigned int offset)
{
    uint32_t value = block->regs[offset / sizeof(uint32_t)];
    __sync_synchronize();
    return value;
}

static void platform_write(const platform_mmio_s *block, unsigned int offset, uint32_t value)
{
    block->regs[offset / sizeof(uint32_t)] = value;
    __sync_synchronize();
}

static int platform_map_registers(void)
{
    long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) return -1;
    g_page_size = (size_t)page_size;
    int fd = open("/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC);
    if (fd < 0) return -1;
    for (size_t i = 0; i < sizeof(g_mmio) / sizeof(g_mmio[0]); ++i) {
        platform_mmio_s *block = g_mmio[i];
        uintptr_t base = block->address & ~(uintptr_t)(g_page_size - 1);
        void *map = mmap(NULL, g_page_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)base);
        if (map == MAP_FAILED) {
            int saved_errno = errno;
            close(fd);
            errno = saved_errno;
            return -1;
        }
        block->mapping = map;
        block->regs = (volatile uint32_t *)((uint8_t *)map + block->address - base);
    }
    close(fd);
    return 0;
}

static uint64_t platform_time_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    return (uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static long long platform_elapsed_ms(const struct timespec *start,
                                     const struct timespec *end)
{
    return (long long)(end->tv_sec - start->tv_sec) * 1000
         + (end->tv_nsec - start->tv_nsec) / 1000000;
}

void aov_platform_set_low_profile(const aov_low_profile_s *profile)
{
    if (!profile) {
        g_have_low_profile = 0;
        memset(&g_low_profile, 0, sizeof(g_low_profile));
        return;
    }
    g_low_profile = *profile;
    g_have_low_profile = 1;
}

static int platform_button_pressed(void)
{
    /* RTC_DEBUG0 bit4: pwr_button1_din, documented by the supplied Mars3
     * board reference. Live input is only for awake events/held-key checks;
     * hardware wake reasons always come from RTC_ST_ON_REASON bit19. */
    return !(platform_read(&g_rtc, 0xdc) & (1u << 4));
}

static void *platform_button_thread(void *unused)
{
    (void)unused;
    while (atomic_load(&g_poll_running)) {
        pthread_mutex_lock(&g_button_lock);
        if (!atomic_load(&g_suspend_window))
            aov_button_filter_update(&g_button, platform_button_pressed(),
                                     platform_time_ms(), g_button_debounce_ms);
        pthread_mutex_unlock(&g_button_lock);
        usleep(5000);
    }
    return NULL;
}

static void platform_stop_wdt(void)
{
    g_wdt_running = 0;
    if (!g_rtc_ctrl.regs || !g_wdt.regs) return;
    /* WDT enable is sticky. Stop its clock for HIGH, errors or BUTTON defer. */
    platform_write(&g_rtc_ctrl, 0x34, platform_read(&g_rtc_ctrl, 0x34) & ~(1u << 26));
    (void)platform_read(&g_wdt, 0x14); /* EOI after evidence was captured. */
}

static int platform_wdt_period_matches(void)
{
    return (platform_read(&g_wdt, 0x04) & 0xff) == g_wdt_torr &&
           (platform_read(&g_wdt, 0x1c) & 0xffff) == g_wdt_toc;
}

static int platform_arm_wdt(void)
{
    int start = !g_wdt_running;
    platform_write(&g_rtc_ctrl, 0x34, platform_read(&g_rtc_ctrl, 0x34) | (1u << 26));
    if (!platform_wdt_period_matches()) return -1;
    if (start) {
        (void)platform_read(&g_wdt, 0x14);
        platform_write(&g_wdt, 0x0c, 0x76);
        g_wdt_running = 1;
    } else if (platform_read(&g_wdt, 0x10) & 1u) {
        /* The next period expired during frame/SD processing. Don't enter
         * STR with a stale IRQ or silently restart the requested cadence. */
        AOV_ERR("WDT expired again before STR; LOW processing exceeded its interval");
        return -1;
    }
    return 0;
}

void aov_platform_pause_wdt(void)
{
    platform_stop_wdt();
}

/* Flush stdio; debug logs may also wait for the tty queue and transmitter. */
static int platform_drain_terminal(FILE *stream, int wait_for_tx)
{
    if (fflush(stream) != 0) return -1;
    int fd = fileno(stream);
    if (!wait_for_tx) return 0;
    if (!isatty(fd)) return 0;

    struct timespec start, now;
    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) return -1;
    for (;;) {
        int queued = 0;
        if (ioctl(fd, TIOCOUTQ, &queued) != 0) {
            if (errno == ENOTTY || errno == EINVAL) return 0;
            if (errno != EINTR) return -1;
            queued = -1; /* Repeated signals still consume the polling budget. */
        }
        if (queued == 0) {
            int lsr = 0;
            if (ioctl(fd, TIOCSERGETLSR, &lsr) == 0) {
                if (lsr & TIOCSER_TEMT) return 0;
            } else if (errno == ENOTTY || errno == EINVAL || errno == EOPNOTSUPP) {
                return 0; /* No physical transmitter on a pseudo-terminal. */
            } else if (errno != EINTR) {
                return -1;
            }
        }
        /* Readiness first: a scheduling delay must not reject an empty UART.
         * The timeout bounds polling, not a blocked fflush or driver ioctl. */
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return -1;
        long long elapsed_ms = (long long)(now.tv_sec - start.tv_sec) * 1000
                             + (now.tv_nsec - start.tv_nsec) / 1000000;
        if (elapsed_ms >= 500) {
            errno = ETIMEDOUT;
            return -1;
        }
        usleep(1000);
    }
}

/**
 * @brief 通过 sysfs 导出 GPIO
 */
static int gpio_export(int gpio_num)
{
    char path[64];
    snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d", gpio_num);

    /* 已经导出则跳过 */
    if (access(path, F_OK) == 0) {
        return 0;
    }

    int fd = open("/sys/class/gpio/export", O_WRONLY);
    if (fd < 0) {
        AOV_ERR("open gpio export failed: %s", strerror(errno));
        return -1;
    }

    char buf[16];
    int len = snprintf(buf, sizeof(buf), "%d", gpio_num);
    if (write(fd, buf, len) < 0) {
        AOV_ERR("export gpio %d failed: %s", gpio_num, strerror(errno));
        close(fd);
        return -1;
    }

    close(fd);
    usleep(50000); /* 等待 sysfs 节点创建 */
    return 0;
}

/**
 * @brief 设置 GPIO 方向
 */
static int gpio_set_direction(int gpio_num, const char *direction)
{
    char path[64];
    snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/direction", gpio_num);

    int fd = open(path, O_WRONLY);
    if (fd < 0) {
        AOV_ERR("open gpio%d direction failed: %s", gpio_num, strerror(errno));
        return -1;
    }

    if (write(fd, direction, strlen(direction)) < 0) {
        AOV_ERR("set gpio%d direction %s failed: %s", gpio_num, direction, strerror(errno));
        close(fd);
        return -1;
    }

    close(fd);
    return 0;
}

/**
 * @brief 配置 WDT 定时唤醒
 */
static int platform_setup_wdt_wakeup(const AOV_CONFIG_S *cfg)
{
    if (aov_wakeup_wdt_period(cfg->wakeup_interval_ms, &g_wdt_torr, &g_wdt_toc) != 0)
        return -1;
    platform_stop_wdt();
    platform_write(&g_rtc_io, 0x84, 1);
    platform_write(&g_pinmux, 0x98, platform_read(&g_pinmux, 0x98) & ~7u);
    platform_write(&g_rtc_io, 0x84, 0);
    platform_write(&g_rtc, 0x6c, platform_read(&g_rtc, 0x6c) & ~2u);
    platform_write(&g_rtc, 0xbc, (platform_read(&g_rtc, 0xbc) & ~0x7fu) | 0x50);
    platform_write(&g_rtc, 0xd0, 3);
    platform_write(&g_rtc, 0xe4, 1);
    platform_write(&g_rtc_ctrl, 0xac, 2);
    platform_write(&g_rtc_ctrl, 0x38, 0xbf);
    platform_write(&g_rtc, 0x120, 3);
    platform_write(&g_rtc_ctrl, 0x34, 0xfbffffff); /* Working sequence, WDT still stopped. */
    platform_write(&g_rtc, 0x130, 0xbf);
    if ((platform_read(&g_rtc, 0xbc) & 0x7f) != 0x50 ||
        (platform_read(&g_pinmux, 0x98) & 7u) ||
        (platform_read(&g_rtc, 0x6c) & 2u)) return -1;

    /* Override the standalone test's 16-second period once. Enable the WDT
     * clock before programming, then leave it stopped until the first STR. */
    platform_write(&g_rtc_ctrl, 0x34, platform_read(&g_rtc_ctrl, 0x34) | (1u << 26));
    platform_write(&g_wdt, 0x04, g_wdt_torr);
    platform_write(&g_wdt, 0x1c, g_wdt_toc);
    (void)platform_read(&g_wdt, 0x14);
    platform_write(&g_wdt, 0x00, 0xff);
    int period_matches = platform_wdt_period_matches();
    platform_stop_wdt();
    if (!period_matches) return -1;
    AOV_LOG("wake paths: TIMER(WDT/REQ_WAKEUP) + BUTTON1, falling edge, mask=0x%08x",
            platform_read(&g_rtc, 0xbc));
    AOV_LOG("WDT LOW period=%dms TORR=0x%02x TOC=0x%04x; configured once, TIMER keeps period, HIGH pauses",
            cfg->wakeup_interval_ms, g_wdt_torr, g_wdt_toc);
    return 0;
}

int aov_platform_init(const AOV_CONFIG_S *cfg)
{
    if (!cfg || cfg->button_debounce_ms < 5 || cfg->button_debounce_ms > 1000) {
        return -1;
    }

    g_pir_gpio_num = cfg->pir_gpio_num;

    g_wakeup_available = 0;
    g_suspend_cycle = 0;
    g_have_last_resume_time = 0;
    if (platform_map_registers() != 0) {
        AOV_ERR("map RTC registers failed: %s", strerror(errno));
        goto error;
    }
    if (platform_setup_wdt_wakeup(cfg) != 0) {
        AOV_ERR("failed to configure/verify wakeup registers");
        goto error;
    }

    /* 导出 PIR GPIO 并设置为输入 */
    if (g_pir_gpio_num >= 0) {
        if (gpio_export(g_pir_gpio_num) != 0) {
            AOV_ERR("failed to export PIR gpio %d", g_pir_gpio_num);
            goto error;
        }
        if (gpio_set_direction(g_pir_gpio_num, "in") != 0) {
            AOV_ERR("failed to set PIR gpio %d as input", g_pir_gpio_num);
            goto error;
        }
        AOV_LOG("PIR GPIO %d configured as input", g_pir_gpio_num);
        AOV_LOG("PIR GPIO %d level=%d (current check assumes active-high)",
                g_pir_gpio_num, aov_platform_gpio_read(g_pir_gpio_num));
    } else {
        AOV_LOG("PIR level events disabled; TIMER + BUTTON1 wakeup enabled");
    }

    g_button_debounce_ms = (unsigned int)cfg->button_debounce_ms;
    int pressed = platform_button_pressed();
    aov_button_filter_init(&g_button, pressed, platform_time_ms());
    atomic_store(&g_suspend_window, 0);
    atomic_store(&g_poll_running, 1);
    int ret = pthread_create(&g_button_thread, NULL, platform_button_thread, NULL);
    if (ret != 0) {
        AOV_ERR("button monitor creation failed: %s", strerror(ret));
        goto error;
    }
    g_button_thread_started = 1;
    AOV_LOG("BUTTON1 live level=%d raw=0x%08x debounce=%ums (release=1, press=0)",
            !pressed, platform_read(&g_rtc, 0xdc), g_button_debounce_ms);

    AOV_LOG("platform init done");
    AOV_LOG("STR console guard enabled: drain tty output before suspend (500ms timeout)");
    return 0;
error:
    aov_platform_deinit();
    return -1;
}

void aov_platform_deinit(void)
{
    atomic_store(&g_poll_running, 0);
    if (g_button_thread_started) pthread_join(g_button_thread, NULL);
    g_button_thread_started = 0;
    platform_stop_wdt();
    for (size_t i = 0; i < sizeof(g_mmio) / sizeof(g_mmio[0]); ++i) {
        if (g_mmio[i]->mapping) munmap(g_mmio[i]->mapping, g_page_size);
        g_mmio[i]->mapping = NULL;
        g_mmio[i]->regs = NULL;
    }
    g_wakeup_available = 0;
    AOV_LOG("platform deinit");
}

int aov_platform_suspend(void)
{
    g_wakeup_available = 0; /* Failed/deferred STR must not replay an old reason. */
    if (AOV_LOG_DEBUG_ENABLED() || !g_wdt_running ||
        (g_suspend_cycle + 1) % AOV_LOW_SUMMARY_INTERVAL == 0)
        AOV_LOG("suspending to RAM... WDT counter=%s", g_wdt_running ? "continue" : "start");

    struct timespec drain_start, drain_end;
    int have_drain_time = clock_gettime(CLOCK_MONOTONIC, &drain_start) == 0;
    int console_error = 0;
    int wait_for_tx = AOV_LOG_DEBUG_ENABLED();
    if (platform_drain_terminal(stdout, wait_for_tx) != 0 ||
        platform_drain_terminal(stderr, wait_for_tx) != 0) {
        console_error = errno; /* Console output must not block AOV operation. */
    }
    long long drain_ms = -1;
    if (have_drain_time && clock_gettime(CLOCK_MONOTONIC, &drain_end) == 0) {
        drain_ms = (long long)(drain_end.tv_sec - drain_start.tv_sec) * 1000
                 + (drain_end.tv_nsec - drain_start.tv_nsec) / 1000000;
    }

    int fd = open("/sys/power/state", O_WRONLY);
    if (fd < 0) {
        platform_stop_wdt();
        AOV_ERR("open /sys/power/state failed: %s", strerror(errno));
        return -1;
    }

    /* Recheck after draining UART. Polling is paused across the STR call so
     * the RTC press cannot also become a second awake event after resume. */
    pthread_mutex_lock(&g_button_lock);
    int pressed = platform_button_pressed();
    aov_button_filter_update(&g_button, pressed, platform_time_ms(), g_button_debounce_ms);
    if (pressed || g_button.stable_pressed || g_button.pending) {
        pthread_mutex_unlock(&g_button_lock);
        platform_stop_wdt();
        close(fd);
        return AOV_SUSPEND_BUTTON_PENDING;
    }
    atomic_store(&g_suspend_window, 1);
    pthread_mutex_unlock(&g_button_lock);

    if (platform_arm_wdt() != 0) {
        platform_stop_wdt();
        atomic_store(&g_suspend_window, 0);
        close(fd);
        AOV_ERR("WDT prepare failed; staying awake");
        return -1;
    }
    const char *cmd = "mem\n";
    struct timespec before, after;
    int have_time = 0;
    long long active_ms = -1;
    have_time = (clock_gettime(CLOCK_BOOTTIME, &before) == 0);
    active_ms = (have_time && g_have_last_resume_time) ?
                platform_elapsed_ms(&g_last_resume_time, &before) : -1;
    if (have_time) {
        AOV_LOG("timepoint AS app_pre_str: next_cycle=%llu boottime=%lld.%09ld since_AR=%lldms console_drain=%lldms",
                (unsigned long long)(g_suspend_cycle + 1),
                (long long)before.tv_sec, before.tv_nsec,
                active_ms, drain_ms);
        if (g_have_low_profile) {
            long long prof_sum = g_low_profile.wake_ms + g_low_profile.get_ai_ms +
                                 g_low_profile.ai_ms + g_low_profile.release_ai_ms +
                                 g_low_profile.get_venc_ms + g_low_profile.record_ms +
                                 g_low_profile.release_venc_ms +
                                 g_low_profile.request_idr_ms;
            AOV_LOG("LOW profile cycle=%lu total=%lldms accounted=%lldms "
                    "wake=%lld get_ai=%lld ai=%lld rel_ai=%lld get_venc=%lld "
                    "record=%lld rel_venc=%lld req_idr=%lld suspend_prep=%lld",
                    g_low_profile.cycle, active_ms, prof_sum,
                    g_low_profile.wake_ms, g_low_profile.get_ai_ms,
                    g_low_profile.ai_ms, g_low_profile.release_ai_ms,
                    g_low_profile.get_venc_ms, g_low_profile.record_ms,
                    g_low_profile.release_venc_ms, g_low_profile.request_idr_ms,
                    active_ms - prof_sum);
            g_have_low_profile = 0;
        }
    }
    ssize_t written = write(fd, cmd, strlen(cmd));
    if (written != (ssize_t)strlen(cmd)) {
        if (written >= 0) errno = EIO;
        AOV_ERR("write /sys/power/state failed: %s", strerror(errno));
        platform_stop_wdt();
        atomic_store(&g_suspend_window, 0);
        close(fd);
        return -1;
    }
    int have_resume_time = have_time && clock_gettime(CLOCK_BOOTTIME, &after) == 0;
    g_wakeup = (aov_wakeup_info_s){
        .rtc_reason = platform_read(&g_rtc, 0xf8),
        .wkint = platform_read(&g_rtc_ctrl, 0x94),
        .wdt_status = platform_read(&g_wdt, 0x10),
        .wake_mask = platform_read(&g_rtc, 0xbc),
        .cycle = ++g_suspend_cycle,
    };
    g_wakeup.sources = aov_wakeup_decode(g_wakeup.rtc_reason, g_wakeup.wake_mask,
                                       g_wakeup.wkint, g_wakeup.wdt_status);
    g_wakeup_available = 1;
    if (g_wakeup.sources == AOV_WAKEUP_TIMER) {
        /* Hardware reloaded on timeout. Clear only IRQ, preserving countdown
         * through AI/record/SD processing and the next ordinary LOW STR. */
        (void)platform_read(&g_wdt, 0x14);
    } else {
        platform_stop_wdt(); /* BUTTON/mixed/unknown never leaves WDT in HIGH. */
    }
    pthread_mutex_lock(&g_button_lock);
    aov_button_filter_resume(&g_button, platform_button_pressed(), platform_time_ms(),
                             !!(g_wakeup.sources & AOV_WAKEUP_BUTTON));
    atomic_store(&g_suspend_window, 0);
    pthread_mutex_unlock(&g_button_lock);
    close(fd);

    /* 执行到这里说明已经 resume 回来了 */
    if (have_resume_time) {
        long long elapsed_ms = platform_elapsed_ms(&before, &after);
        AOV_LOG("timepoint AR app_post_str: cycle=%llu boottime=%lld.%09ld str_call_elapsed=%lldms",
                (unsigned long long)g_suspend_cycle,
                (long long)after.tv_sec, after.tv_nsec, elapsed_ms);
    }
    int report = AOV_LOG_DEBUG_ENABLED() || g_suspend_cycle == 1 ||
                 g_suspend_cycle % AOV_LOW_SUMMARY_INTERVAL == 0 ||
                 g_wakeup.sources != AOV_WAKEUP_TIMER;
    if (report) AOV_LOG("resumed from suspend");
    if (report && have_resume_time) {
        long long elapsed_ms = platform_elapsed_ms(&before, &after);
        if (active_ms >= 0)
            AOV_LOG("suspend/resume elapsed=%lldms (includes STR sleep), active since resume=%lldms, console drain=%lldms",
                    elapsed_ms, active_ms, drain_ms);
        else
            AOV_LOG("suspend/resume elapsed=%lldms (includes STR sleep), active since resume=N/A, console drain=%lldms",
                    elapsed_ms, drain_ms);
    }
    if (have_resume_time) {
        g_last_resume_time = after;
        g_have_last_resume_time = 1;
    }
    if (console_error)
        AOV_LOG("console output did not drain: %s; STR continued", strerror(console_error));
    return 0;
}

int aov_platform_take_wakeup(aov_wakeup_info_s *info)
{
    if (!info) return -1;
    if (!g_wakeup_available) return 0;
    *info = g_wakeup;
    g_wakeup_available = 0;
    if (!AOV_LOG_DEBUG_ENABLED() && info->cycle != 1 &&
        info->cycle % AOV_LOW_SUMMARY_INTERVAL != 0 &&
        info->sources == AOV_WAKEUP_TIMER) return 1;
    char label[96] = {0};
    const struct {unsigned int bit; const char *name;} names[] = {
        {AOV_WAKEUP_BUTTON, "BUTTON"}, {AOV_WAKEUP_TIMER, "TIMER"},
        {AOV_WAKEUP_REQ, "REQ_WAKEUP"}, {AOV_WAKEUP_EXT0, "EXT0"},
        {AOV_WAKEUP_EXT1, "EXT1"}, {AOV_WAKEUP_UNKNOWN, "UNKNOWN"},
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (info->sources & names[i].bit) {
            if (*label) strcat(label, "+");
            strcat(label, names[i].name);
        }
    }
    const char *color = "", *reset = "";
    if (isatty(STDOUT_FILENO)) {
        if (info->sources & AOV_WAKEUP_UNKNOWN) color = "\033[1;31m";
        else if (info->sources == AOV_WAKEUP_TIMER) color = "\033[1;36m";
        else if (info->sources == AOV_WAKEUP_BUTTON) color = "\033[1;32m";
        else color = "\033[1;33m"; /* Mixed or other external wake sources. */
        reset = "\033[0m";
    }
    AOV_LOG("%s>>> wakeup source: %s <<<%s cycle=%llu rtc=0x%08x wkint=0x%08x wdt=0x%08x mask=0x%08x",
            color, label, reset, (unsigned long long)info->cycle, info->rtc_reason,
            info->wkint, info->wdt_status, info->wake_mask);
    return 1;
}

int aov_platform_take_button_event(void)
{
    pthread_mutex_lock(&g_button_lock);
    int pending = aov_button_filter_take(&g_button);
    pthread_mutex_unlock(&g_button_lock);
    return pending;
}

int aov_platform_button_is_pressed(void)
{
    pthread_mutex_lock(&g_button_lock);
    int pressed = g_button.stable_pressed;
    pthread_mutex_unlock(&g_button_lock);
    return pressed;
}

int aov_platform_gpio_read(int gpio_num)
{
    char path[64];
    snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/value", gpio_num);

    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        AOV_ERR("open gpio%d value failed: %s", gpio_num, strerror(errno));
        return -1;
    }

    char buf[4] = {0};
    if (read(fd, buf, sizeof(buf) - 1) < 0) {
        AOV_ERR("read gpio%d value failed: %s", gpio_num, strerror(errno));
        close(fd);
        return -1;
    }

    close(fd);
    return atoi(buf);
}

int aov_platform_gpio_write(int gpio_num, int value)
{
    char path[64];
    snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/value", gpio_num);

    int fd = open(path, O_WRONLY);
    if (fd < 0) {
        AOV_ERR("open gpio%d value for write failed: %s", gpio_num, strerror(errno));
        return -1;
    }

    char buf[4];
    int len = snprintf(buf, sizeof(buf), "%d", value ? 1 : 0);
    if (write(fd, buf, len) < 0) {
        AOV_ERR("write gpio%d value failed: %s", gpio_num, strerror(errno));
        close(fd);
        return -1;
    }

    close(fd);
    return 0;
}
