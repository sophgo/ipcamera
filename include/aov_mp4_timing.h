#ifndef AOV_MP4_TIMING_H
#define AOV_MP4_TIMING_H
#include <stdint.h>

/* Locate the last sample's duration in one FFmpeg video-only moof. No box
 * sizes, payload, data offsets or muxer-private structures are modified. */
int aov_mp4_tail_duration(int fd, int64_t begin, int64_t end,
                         uint32_t samples, int64_t *offset);
int aov_mp4_set_duration(int fd, int64_t offset, uint32_t duration);
#endif
