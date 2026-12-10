#ifndef __AOV_RECORD_H__
#define __AOV_RECORD_H__

#include <stddef.h>
#include <stdint.h>
#include "aov_config.h"
#include "cvi_comm_venc.h"

typedef enum {
    AOV_RECORD_NORMAL = 0,
    AOV_RECORD_LOW = 1,
} aov_record_mode_e;

/* Positive results request an IDR; only WAIT_IDR means no picture was accepted.
 * LOW may retain an accepted picture in RAM. */
#define AOV_RECORD_WAIT_IDR 1
#define AOV_RECORD_REQUEST_IDR 2
#define AOV_RECORD_MAX_FRAME_BYTES (2u * 1024u * 1024u)

typedef struct {
    uint64_t boottime_ns; /* Timestamp at GetStream completion, includes STR. */
    uint64_t realtime_ns;
    uint64_t venc_pts;
    uint32_t sequence;
} aov_record_stamp_s;

int aov_record_init(const AOV_CONFIG_S *cfg);
/* Workers must be paused and their queued frames drained before changing mode. */
int aov_record_set_mode(aov_record_mode_e mode, const char *reason);
int aov_record_get_stamp(VENC_STREAM_S *stream, aov_record_stamp_s *stamp);
/* The current SDK uses MONOTONIC_RAW microseconds; ARM32 may truncate PTS.
 * cutoff_us must use the same clock as VENC. Only compare at a mode boundary,
 * within half of the 32-bit counter's wrap period. */
int aov_record_pts_before(uint64_t venc_pts, uint64_t cutoff_us);
/* Zero-byte packs need no address. An empty stream has length=0, ret=0. */
int aov_record_stream_size(const VENC_STREAM_S *stream, size_t *length);
int aov_record_copy_stream(const VENC_STREAM_S *stream, uint8_t *data,
                           size_t capacity, size_t *length);
int aov_record_is_idr(const uint8_t *data, size_t length);
int aov_record_prime_stream(const VENC_STREAM_S *stream);
/* Cache parameter sets from discarded boundary frames, before any fresh
 * frame is queued. No concurrent recording call may be active. */
int aov_record_prime_data(const uint8_t *data, size_t length);
int aov_record_write_data(const uint8_t *data, size_t length,
                          const aov_record_stamp_s *stamp);
int aov_record_write_frame(VENC_STREAM_S *stream);
/* LOW pending compressed frames own their memory across STR. */
unsigned int aov_record_pending_frames(void);
/* Force pending frames to SD; also used by mode changes and normal exit. */
int aov_record_flush(void);
int aov_record_close(void);

#endif
