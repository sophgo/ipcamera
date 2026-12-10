#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include "aov_mp4_timing.h"

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
           (uint32_t)p[2] << 8 | p[3];
}

static int read_at(int fd, int64_t at, uint8_t *data, size_t bytes)
{
    while (bytes) {
        ssize_t n = pread(fd, data, bytes, (off_t)at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        at += n; data += n; bytes -= n;
    }
    return 0;
}

static int atom(int fd, int64_t at, int64_t limit, uint8_t header[8], int64_t *end)
{
    if (at < 0 || limit - at < 8 || read_at(fd, at, header, 8) != 0) return -1;
    uint32_t size = be32(header);
    /* FFmpeg's bounded video fragments use ordinary 32-bit box sizes. */
    if (size < 8 || size > (uint64_t)(limit - at)) return -1;
    *end = at + size;
    return 0;
}

int aov_mp4_tail_duration(int fd, int64_t begin, int64_t end,
                         uint32_t samples, int64_t *offset)
{
    int64_t moof = -1, moof_end = 0, traf = -1, traf_end = 0;
    int64_t default_offset = -1, tail = -1;
    uint32_t count = 0;
    uint8_t h[8], f[8];
    if (!samples || !offset || begin < 0 || end <= begin) return -1;
    for (int64_t at = begin, next; at < end; at = next) {
        if (atom(fd, at, end, h, &next) != 0) return -1;
        if (!memcmp(h + 4, "moof", 4)) {
            if (moof >= 0) return -1;
            moof = at; moof_end = next;
        }
    }
    if (moof < 0) return -1;
    for (int64_t at = moof + 8, next; at < moof_end; at = next) {
        if (atom(fd, at, moof_end, h, &next) != 0) return -1;
        if (!memcmp(h + 4, "traf", 4)) {
            if (traf >= 0) return -1; /* This writer has exactly one track. */
            traf = at; traf_end = next;
        }
    }
    if (traf < 0) return -1;
    for (int64_t at = traf + 8, next; at < traf_end; at = next) {
        if (atom(fd, at, traf_end, h, &next) != 0) return -1;
        if (memcmp(h + 4, "tfhd", 4) && memcmp(h + 4, "trun", 4)) continue;
        if (next - at < 16 || read_at(fd, at + 8, f, 8) != 0) return -1;
        uint32_t flags = be32(f) & 0xffffff;
        if (!memcmp(h + 4, "tfhd", 4)) {
            if (default_offset >= 0 || (flags & ~UINT32_C(0x03003b))) return -1;
            int64_t p = at + 16 + ((flags & 1) ? 8 : 0) + ((flags & 2) ? 4 : 0);
            if (flags & 8) {
                if (next - p < 4) return -1;
                default_offset = p;
            }
        } else {
            if (flags & ~UINT32_C(0x000f05)) return -1;
            uint32_t n = be32(f + 4);
            if (!n || n > samples - count) return -1;
            int64_t p = at + 16 + ((flags & 1) ? 4 : 0) + ((flags & 4) ? 4 : 0);
            uint32_t stride = ((flags & 0x100) ? 4 : 0) + ((flags & 0x200) ? 4 : 0) +
                              ((flags & 0x400) ? 4 : 0) + ((flags & 0x800) ? 4 : 0);
            if (p > next || (uint64_t)n * stride != (uint64_t)(next - p)) return -1;
            tail = flags & 0x100 ? p + (int64_t)(n - 1) * stride : -1;
            count += n;
        }
    }
    if (count != samples) return -1;
    if (tail < 0) {
        /* A shared default is safe to update only in a one-sample fragment.
         * The caller splits 1ms intervals to keep this invariant. */
        if (samples != 1 || default_offset < 0) return -1;
        tail = default_offset;
    }
    *offset = tail;
    return 0;
}

int aov_mp4_set_duration(int fd, int64_t offset, uint32_t duration)
{
    if (offset < 0 || !duration || duration > INT_MAX) return -1;
    uint8_t data[4] = {duration >> 24, duration >> 16, duration >> 8, duration};
    size_t bytes = 0;
    while (bytes < sizeof(data)) {
        ssize_t n = pwrite(fd, data + bytes, sizeof(data) - bytes, (off_t)(offset + bytes));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        bytes += n;
    }
    return 0;
}
