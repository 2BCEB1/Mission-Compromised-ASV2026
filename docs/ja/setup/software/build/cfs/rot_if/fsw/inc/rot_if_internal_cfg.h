/* ROT_IF Platform (internal) configuration. */
#ifndef ROT_IF_INTERNAL_CFG_H
#define ROT_IF_INTERNAL_CFG_H

#include "rot_if_internal_cfg_values.h"

#define ROT_IF_PLATFORM_PIPE_DEPTH         ROT_IF_PLATFORM_CFGVAL(PIPE_DEPTH)
#define DEFAULT_ROT_IF_PLATFORM_PIPE_DEPTH 32

#define ROT_IF_PLATFORM_PIPE_NAME         ROT_IF_PLATFORM_CFGVAL(PIPE_NAME)
#define DEFAULT_ROT_IF_PLATFORM_PIPE_NAME "ROT_IF_CMD_PIPE"

/* ---- ESP (ROT_ESP) UDP link — deployment specific ---- */
#define ROT_IF_ESP_IP            "192.168.50.18" /* ROT_ESP(ADCS_ESP) address on spacecraft-net */
#define ROT_IF_ESP_CMD_PORT      8500            /* ROT_IF -> ESP (command) */
#define ROT_IF_LOCAL_TLM_PORT    8501            /* ESP -> ROT_IF (telemetry), bound locally */

/* ---- runloop / behaviour ---- */
#define ROT_IF_SB_TIMEOUT_MS     100 /* CFE_SB_ReceiveBuffer timeout: wake ~10 Hz to poll ESP */
#define ROT_IF_CMD_RETRANSMIT    3   /* idempotent SET_ANGLE resend count (fire-and-forget) */
/* Downlink budget: 0.25 Hz keeps ROT housekeeping, camera telemetry and
 * 120 s imaging within the 9600-baud link capacity. */
#define ROT_IF_HK_PERIOD_CYCLES  40 /* ~0.25 Hz self HK */

#endif
