#ifndef AOV_OSD_H
#define AOV_OSD_H

#include "aov_config.h"
#include "aov_detect.h"

int aov_osd_init(const AOV_CONFIG_S *cfg, int vpss_group, int vpss_channel);
/* Call with stream workers paused and VPSS jobs stopped. Restart VPSS after
 * the bitmap update so its prepared jobs use the new canvas. */
int aov_osd_set_mode(int low_fps);
/* Called by the state thread while awake, independently of AI. Uses the
 * board's local wall clock and commits only when the displayed second changes. */
int aov_osd_update_time(void);
/* Main stream only. Latest AI boxes, asynchronous to encoder frames. */
int aov_osd_update_detection(const aov_detect_result_s *result);
int aov_osd_clear_detection(void);
void aov_osd_deinit(void);

#endif
