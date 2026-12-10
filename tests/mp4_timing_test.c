#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "aov_mp4_timing.h"

static uint32_t be32(const uint8_t *p)
{ return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

int main(int argc, char **argv)
{
    assert(argc == 3);
    int fd = open(argv[1], O_RDWR);
    assert(fd >= 0);
    uint32_t samples = strtoul(argv[2], NULL, 10);
    int64_t begin = -1, end = 0;
    uint8_t header[8];
    for (int64_t at = 0; ; ) {
        assert(pread(fd, header, 8, at) == 8);
        uint32_t size = be32(header);
        assert(size >= 8);
        if (!memcmp(header + 4, "moof", 4)) { begin = at; end = at + size; break; }
        at += size;
    }
    int64_t offset = -1;
    assert(aov_mp4_tail_duration(fd, begin, end, samples, &offset) == 0);
    uint8_t saved[4], value[4];
    assert(pread(fd, saved, 4, offset) == 4);
    assert(aov_mp4_set_duration(fd, offset, 4321) == 0);
    assert(pread(fd, value, 4, offset) == 4 && be32(value) == 4321);
    assert(aov_mp4_set_duration(fd, offset, 0) == -1);
    assert(aov_mp4_set_duration(fd, -1, 1) == -1);
    assert(aov_mp4_tail_duration(fd, begin, end - 1, samples, &offset) == -1);
    assert(aov_mp4_tail_duration(fd, begin, end, samples + 1, &offset) == -1);
    assert(aov_mp4_tail_duration(fd, begin, end, 0, &offset) == -1);
    assert(aov_mp4_tail_duration(fd, -1, end, samples, &offset) == -1);
    /* Malformed parent length must be rejected before reading its children. */
    assert(pread(fd, header, 8, begin) == 8);
    const uint8_t invalid[4] = {0xff, 0xff, 0xff, 0xff};
    assert(pwrite(fd, invalid, 4, begin) == 4);
    assert(aov_mp4_tail_duration(fd, begin, end, samples, &offset) == -1);
    assert(pwrite(fd, header, 4, begin) == 4);
    assert(aov_mp4_tail_duration(fd, begin, end, samples, &offset) == 0);
    assert(pwrite(fd, saved, 4, offset) == 4);
    close(fd);
    return 0;
}
