/* ROT_IF command and telemetry message structures */
#ifndef DEFAULT_ROT_IF_MSGSTRUCT_H
#define DEFAULT_ROT_IF_MSGSTRUCT_H

#include "rot_if_mission_cfg.h"
#include "rot_if_msgdefs.h"
#include "cfe_msg_hdr.h"

typedef struct
{
    CFE_MSG_CommandHeader_t CommandHeader;
} ROT_IF_NoopCmd_t;

typedef struct
{
    CFE_MSG_CommandHeader_t   CommandHeader;
    ROT_IF_SetAngle_Payload_t Payload;
} ROT_IF_SetAngleCmd_t;

typedef struct
{
    CFE_MSG_CommandHeader_t  CommandHeader;
    ROT_IF_SetMode_Payload_t Payload;
} ROT_IF_SetModeCmd_t;

typedef struct
{
    CFE_MSG_CommandHeader_t CommandHeader;
} ROT_IF_TrackEnCmd_t;

typedef struct
{
    CFE_MSG_CommandHeader_t CommandHeader;
} ROT_IF_TrackDisCmd_t;

typedef struct
{
    CFE_MSG_CommandHeader_t   CommandHeader;
    ROT_IF_SetLimit_Payload_t Payload;
} ROT_IF_SetLimitCmd_t;

typedef struct ROT_IF_SafeModeCmd
{
    CFE_MSG_CommandHeader_t  CommandHeader;
    ROT_IF_SafeMode_Payload_t Payload;
} ROT_IF_SafeModeCmd_t;

typedef struct
{
    CFE_MSG_CommandHeader_t CommandHeader;
} ROT_IF_SendHkCmd_t;

typedef struct
{
    CFE_MSG_TelemetryHeader_t TelemetryHeader;
    ROT_IF_HkTlm_Payload_t    Payload;
} ROT_IF_HkTlm_t;

#endif
