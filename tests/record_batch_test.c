/* Exercise actual RAM batching, transitions, size rotation and write errors. */
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <libavformat/avformat.h>
#include "aov_record.h"

static int fail_video_write;

ssize_t __real_write(int fd, const void *data, size_t length);
ssize_t __wrap_write(int fd, const void *data, size_t length)
{
    if (fail_video_write) {
        char link[64], path[4096];
        snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
        ssize_t n = readlink(link, path, sizeof(path) - 1);
        assert(n >= 0);
        path[n] = '\0';
        if (strstr(path, ".mp4.part")) {
            fail_video_write = 0;
            errno = ENOSPC;
            return -1;
        }
    }
    return __real_write(fd, data, length);
}

static AVPacket *first_packet(const char *path)
{
    AVFormatContext *input = NULL;
    AVPacket *packet = av_packet_alloc();
    assert(packet && !avformat_open_input(&input, path, NULL, NULL));
    assert(!av_read_frame(input, packet));
    avformat_close_input(&input);
    assert(aov_record_is_idr(packet->data, packet->size));
    return packet;
}

static int fd_count(void)
{
    DIR *dir = opendir("/proc/self/fd");
    assert(dir);
    int count = -1; /* Exclude opendir fd. */
    struct dirent *entry;
    while ((entry = readdir(dir)))
        if (entry->d_name[0] != '.') ++count;
    assert(!closedir(dir));
    return count;
}

static void find_session(const char *root, char *path, size_t capacity)
{
    DIR *dir = opendir(root);
    assert(dir);
    struct dirent *entry;
    int found = 0;
    while ((entry = readdir(dir))) {
        if (strncmp(entry->d_name, "session_", 8)) continue;
        assert(!found++);
        assert(snprintf(path, capacity, "%s/%s", root, entry->d_name) < (int)capacity);
    }
    assert(!closedir(dir) && found == 1);
}

static void same_file(const char *path, const struct stat *before)
{
    struct stat after;
    assert(!stat(path, &after));
    assert(before->st_size == after.st_size);
    assert(before->st_mtim.tv_sec == after.st_mtim.tv_sec);
    assert(before->st_mtim.tv_nsec == after.st_mtim.tv_nsec);
}

int main(int argc, char **argv)
{
    assert(argc == 5);
    const char *scenario = argv[3];
    AVPacket *packet = first_packet(argv[1]);
    AVPacket *changed = first_packet(argv[4]);
    int baseline = fd_count();
    AOV_CONFIG_S cfg = aov_config_get_default();
    assert(cfg.wakeup_interval_ms == 1000 && cfg.record_segment_seconds == 0);
    assert(cfg.record_segment_mb == 40 && cfg.record_low_batch_frames == 30);
    cfg.main_width = 320;
    cfg.main_height = 180;
    cfg.record_path = argv[2];
    int large = !strcmp(scenario, "large");
    int switching = !strcmp(scenario, "switch");
    int parameters = !strcmp(scenario, "parameters");
    int partial = !strcmp(scenario, "partial");
    int error = !strcmp(scenario, "error");
    if (!strcmp(scenario, "config")) {
        cfg.wakeup_interval_ms = 5000;
        cfg.high_fps = 25;
        cfg.record_low_batch_frames = 4;
    }
    uint8_t *data = packet->data;
    size_t length = packet->size;
    if (large) {
        length = AOV_RECORD_MAX_FRAME_BYTES;
        data = malloc(length);
        assert(data);
        memcpy(data, packet->data, packet->size);
        /* H.264 filler data NAL; makes a valid maximum-size encoded frame. */
        memcpy(data + packet->size, "\0\0\0\1\14", 5);
        memset(data + packet->size + 5, 0xff, length - packet->size - 6);
        data[length - 1] = 0x80;
    }
    assert(!aov_record_init(&cfg));
    assert(!aov_record_set_mode(AOV_RECORD_LOW, "no_target"));
    char session[4096], index[8192], video[8192];
    find_session(cfg.record_path, session, sizeof(session));
    snprintf(index, sizeof(index), "%s/index.jsonl", session);
    snprintf(video, sizeof(video), "%s/000001_1fps.mp4.part", session);
    struct stat old_index, old_video;
    assert(!stat(index, &old_index));
    int count = large ? 24 : switching ? 11 : parameters ? 20 : partial ? 35 : error ? 30 : 120;
    if (!strcmp(scenario, "config")) count = 6;
    for (int n = 0; n < count; ++n) {
        if (switching && n == 7) {
            assert(aov_record_pending_frames() == 7);
            assert(!aov_record_set_mode(AOV_RECORD_NORMAL, "button"));
            assert(!aov_record_pending_frames());
        }
        if (switching && n == 8) assert(!aov_record_set_mode(AOV_RECORD_LOW, "no_target"));
        if (!strcmp(scenario, "config") && n == 5)
            assert(!aov_record_set_mode(AOV_RECORD_NORMAL, "button"));
        aov_record_stamp_s stamp = {
            .boottime_ns = UINT64_C(10000000000) + (uint64_t)n * cfg.wakeup_interval_ms * 1000000,
            .realtime_ns = UINT64_C(1607775142000000000) + (uint64_t)n * cfg.wakeup_interval_ms * 1000000,
            .venc_pts = UINT64_C(1000000) + (uint64_t)n * cfg.wakeup_interval_ms * 1000,
            .sequence = 100 + n,
        };
        if (parameters && n >= 10) { data = changed->data; length = changed->size; }
        if (error && n == 29) fail_video_write = 1;
        int ret = aov_record_write_data(data, length, &stamp);
        if (error && n == 29) {
            assert(ret == -1 && !fail_video_write);
            assert(aov_record_close() == -1 && fd_count() == baseline);
            assert(!aov_record_pending_frames());
            assert(!aov_record_init(&cfg));
            assert(!aov_record_set_mode(AOV_RECORD_LOW, "no_target"));
            assert(!aov_record_write_data(data, length, &stamp));
            assert(!aov_record_close() && fd_count() == baseline);
            break;
        }
        assert(ret >= 0 && ret != AOV_RECORD_WAIT_IDR);
        if (large) assert(aov_record_pending_frames() <= 3); /* 8MiB bound includes metadata. */
        if (!strcmp(scenario, "batch") || partial) {
            assert(aov_record_pending_frames() == (unsigned int)(n + 1) % 30);
            if (n < 29) {
                same_file(index, &old_index);
                assert(access(video, F_OK) == -1 && errno == ENOENT);
            } else if (n % 30 == 29) {
                assert(!stat(index, &old_index) && !stat(video, &old_video));
                assert(old_video.st_size > 0);
            } else {
                same_file(index, &old_index);
                same_file(video, &old_video);
            }
        }
    }
    if (partial) _exit(0); /* Last 5 frames must remain absent from disk. */
    assert(!aov_record_close() && !aov_record_pending_frames());
    assert(fd_count() == baseline);
    if (large) free(data);
    av_packet_free(&packet);
    av_packet_free(&changed);
    printf("%s: RAM-only pending frames, forced flush and fd cleanup PASS\n", scenario);
    return 0;
}
