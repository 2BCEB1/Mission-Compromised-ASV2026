/** @file cam_img_dispatch.c — route SB packets by MID, then by function code. */
#include "cam_img.h"
#include "cam_img_dispatch.h"
#include "cam_img_cmds.h"
#include "cam_img_eventids.h"
#include "cam_img_msgids.h"
#include "cam_img_msg.h"

/* CAM_IMG subscribes to ROT_IF housekeeping to learn the pointing angle.
 * cam_img's CMakeLists puts rot_if's fsw/inc + config on the include path, the
 * same way it already does for cf. */
#include "rot_if_msgids.h"
#include "rot_if_msg.h"

bool CAM_IMG_VerifyCmdLength(const CFE_MSG_Message_t *MsgPtr, size_t ExpectedLength)
{
    bool              result       = true;
    size_t            ActualLength = 0;
    CFE_SB_MsgId_t    MsgId        = CFE_SB_INVALID_MSG_ID;
    CFE_MSG_FcnCode_t FcnCode      = 0;

    CFE_MSG_GetSize(MsgPtr, &ActualLength);

    if (ExpectedLength != ActualLength)
    {
        CFE_MSG_GetMsgId(MsgPtr, &MsgId);
        CFE_MSG_GetFcnCode(MsgPtr, &FcnCode);

        CFE_EVS_SendEvent(CAM_IMG_CMD_LEN_ERR_EID, CFE_EVS_EventType_ERROR,
                          "Invalid Msg length: ID = 0x%X,  CC = %u, Len = %u, Expected = %u",
                          (unsigned int)CFE_SB_MsgIdToValue(MsgId), (unsigned int)FcnCode,
                          (unsigned int)ActualLength, (unsigned int)ExpectedLength);

        result = false;
        CAM_IMG_Data.CommandErrorCounter++;
    }

    return result;
}

void CAM_IMG_ProcessGroundCommand(const CFE_SB_Buffer_t *SBBufPtr)
{
    CFE_MSG_FcnCode_t CommandCode = 0;

    CFE_MSG_GetFcnCode(&SBBufPtr->Msg, &CommandCode);

    /* Commands with CC != 0 were not reaching this
     * function at all -- no handler event, no length error, and no default-case
     * "Invalid ground command code". Log every arrival so the boundary can be
     * located instead of guessed at. Remove once the cause is known. */
    CFE_EVS_SendEvent(CAM_IMG_NOOP_INF_EID, CFE_EVS_EventType_INFORMATION,
                      "CAM_IMG: DISPATCH cc=%d", (int)CommandCode);

    switch (CommandCode)
    {
        case CAM_IMG_NOOP_CC:
            if (CAM_IMG_VerifyCmdLength(&SBBufPtr->Msg, sizeof(CAM_IMG_NoopCmd_t)))
            {
                CAM_IMG_NoopCmd((const CAM_IMG_NoopCmd_t *)SBBufPtr);
            }
            break;

        case CAM_IMG_CAPTURE_CC:
            if (CAM_IMG_VerifyCmdLength(&SBBufPtr->Msg, sizeof(CAM_IMG_CaptureCmd_t)))
            {
                CAM_IMG_CaptureCmd((const CAM_IMG_CaptureCmd_t *)SBBufPtr);
            }
            break;

        case CAM_IMG_SET_INTERVAL_CC:
            if (CAM_IMG_VerifyCmdLength(&SBBufPtr->Msg, sizeof(CAM_IMG_SetIntervalCmd_t)))
            {
                CAM_IMG_SetIntervalCmd((const CAM_IMG_SetIntervalCmd_t *)SBBufPtr);
            }
            break;

        default:
            CFE_EVS_SendEvent(CAM_IMG_CC_ERR_EID, CFE_EVS_EventType_ERROR,
                              "Invalid ground command code: CC = %d", CommandCode);
            break;
    }
}

void CAM_IMG_TaskPipe(const CFE_SB_Buffer_t *SBBufPtr)
{
    static CFE_SB_MsgId_t CMD_MID     = CFE_SB_MSGID_RESERVED;
    static CFE_SB_MsgId_t SEND_HK_MID = CFE_SB_MSGID_RESERVED;
    static CFE_SB_MsgId_t ROT_HK_MID  = CFE_SB_MSGID_RESERVED;

    CFE_SB_MsgId_t MsgId = CFE_SB_INVALID_MSG_ID;

    if (!CFE_SB_IsValidMsgId(CMD_MID))
    {
        CMD_MID     = CFE_SB_ValueToMsgId(CAM_IMG_CMD_MID);
        SEND_HK_MID = CFE_SB_ValueToMsgId(CAM_IMG_SEND_HK_MID);
        ROT_HK_MID  = CFE_SB_ValueToMsgId(ROT_IF_HK_TLM_MID);
    }

    CFE_MSG_GetMsgId(&SBBufPtr->Msg, &MsgId);

    if (CFE_SB_MsgId_Equal(MsgId, SEND_HK_MID))
    {
        CAM_IMG_SendHkCmd((const CAM_IMG_SendHkCmd_t *)SBBufPtr);
    }
    else if (CFE_SB_MsgId_Equal(MsgId, CMD_MID))
    {
        CAM_IMG_ProcessGroundCommand(SBBufPtr);
    }
    else if (CFE_SB_MsgId_Equal(MsgId, ROT_HK_MID))
    {
        /* Cache the pointing angle for the 1 Hz STATE push to the ESP.
         * CurAngleDeci is what the servo reports back, not the commanded value.
         * This app only forwards it -- the latch decision lives on the ESP. */
        const ROT_IF_HkTlm_t *rot = (const ROT_IF_HkTlm_t *)SBBufPtr;

        CAM_IMG_Data.CurAngleDeci = rot->Payload.CurAngleDeci;
        CAM_IMG_Data.AngleKnown   = true;
    }
    else
    {
        CFE_EVS_SendEvent(CAM_IMG_MID_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IMG: invalid command packet, MID = 0x%x",
                          (unsigned int)CFE_SB_MsgIdToValue(MsgId));
    }
}
