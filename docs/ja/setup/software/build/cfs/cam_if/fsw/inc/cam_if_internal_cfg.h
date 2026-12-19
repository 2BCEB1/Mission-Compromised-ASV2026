/* CAM_IF Platform (internal) configuration. */
#ifndef CAM_IF_INTERNAL_CFG_H
#define CAM_IF_INTERNAL_CFG_H

#include "cam_if_internal_cfg_values.h"

#define CAM_IF_PLATFORM_PIPE_DEPTH         CAM_IF_PLATFORM_CFGVAL(PIPE_DEPTH)
#define DEFAULT_CAM_IF_PLATFORM_PIPE_DEPTH 32

#define CAM_IF_PLATFORM_PIPE_NAME         CAM_IF_PLATFORM_CFGVAL(PIPE_NAME)
#define DEFAULT_CAM_IF_PLATFORM_PIPE_NAME "CAM_IF_CMD_PIPE"

/* ---- Camera ESP (CAM_ESP) UDP link ----
 * CAM_IF validates inbound IMU frames by SYNC+CRC. The ESP targets this host
 * (192.168.50.16) : CAM_IF_LOCAL_TLM_PORT. */
#define CAM_IF_ESP_IP         "192.168.50.17" /* CAM_ESP address on spacecraft-net */
#define CAM_IF_LOCAL_TLM_PORT 8511            /* CAM_ESP -> CAM_IF (IMU telemetry), bound locally */

/* CAM_SET_EXPOSURE is forwarded to the ESP as an 8-byte frame on this port.
 * The ESP ignores frames from any source other than this host. */
#define CAM_IF_ESP_CMD_PORT   8513

/* ---- runloop / behaviour ---- */
#define CAM_IF_SB_TIMEOUT_MS    100 /* CFE_SB_ReceiveBuffer timeout: wake ~10 Hz to poll ESP */
/* Plan A downlink budget: HK slowed 1 Hz -> ~0.1 Hz to fit the 9600-baud link. */
#define CAM_IF_HK_PERIOD_CYCLES 100 /* ~0.1 Hz self HK (was 10 = ~1 Hz) */

#endif
