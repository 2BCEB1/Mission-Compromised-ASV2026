/* CAM_IF command and telemetry message structures */
#ifndef DEFAULT_CAM_IF_MSGSTRUCT_H
#define DEFAULT_CAM_IF_MSGSTRUCT_H

#include "cam_if_mission_cfg.h"
#include "cam_if_msgdefs.h"
#include "cfe_msg_hdr.h"

typedef struct
{
    CFE_MSG_CommandHeader_t CommandHeader;
} CAM_IF_NoopCmd_t;

typedef struct
{
    CFE_MSG_CommandHeader_t CommandHeader;
} CAM_IF_SendHkCmd_t;

typedef struct
{
    CFE_MSG_CommandHeader_t      CommandHeader;
    CAM_IF_SetExposure_Payload_t Payload;
} CAM_IF_SetExposureCmd_t;

typedef struct
{
    CFE_MSG_TelemetryHeader_t TelemetryHeader;
    CAM_IF_HkTlm_Payload_t    Payload;
} CAM_IF_HkTlm_t;

#endif
