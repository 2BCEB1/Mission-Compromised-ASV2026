/* CAM_IMG command and telemetry message structures */
#ifndef DEFAULT_CAM_IMG_MSGSTRUCT_H
#define DEFAULT_CAM_IMG_MSGSTRUCT_H

#include "cam_img_mission_cfg.h"
#include "cam_img_msgdefs.h"
#include "cfe_msg_hdr.h"

typedef struct
{
    CFE_MSG_CommandHeader_t CommandHeader;
} CAM_IMG_NoopCmd_t;

typedef struct
{
    CFE_MSG_CommandHeader_t CommandHeader;
} CAM_IMG_SendHkCmd_t;

/* CAM_CAPTURE takes no arguments -- the pointing angle sent to the ESP comes
 * from the cached ROT_IF housekeeping, not from the ground. */
typedef struct
{
    CFE_MSG_CommandHeader_t CommandHeader;
} CAM_IMG_CaptureCmd_t;

typedef struct
{
    CFE_MSG_CommandHeader_t       CommandHeader;
    CAM_IMG_SetInterval_Payload_t Payload;
} CAM_IMG_SetIntervalCmd_t;

typedef struct
{
    CFE_MSG_TelemetryHeader_t TelemetryHeader;
    CAM_IMG_HkTlm_Payload_t    Payload;
} CAM_IMG_HkTlm_t;

#endif
