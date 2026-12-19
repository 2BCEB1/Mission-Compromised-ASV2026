/** @file cam_if_dispatch.c — route SB packets by MID, then by function code. */
#include "cam_if.h"
#include "cam_if_dispatch.h"
#include "cam_if_cmds.h"
#include "cam_if_eventids.h"
#include "cam_if_msgids.h"
#include "cam_if_msg.h"

bool CAM_IF_VerifyCmdLength(const CFE_MSG_Message_t *MsgPtr, size_t ExpectedLength)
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

        CFE_EVS_SendEvent(CAM_IF_CMD_LEN_ERR_EID, CFE_EVS_EventType_ERROR,
                          "Invalid Msg length: ID = 0x%X,  CC = %u, Len = %u, Expected = %u",
                          (unsigned int)CFE_SB_MsgIdToValue(MsgId), (unsigned int)FcnCode,
                          (unsigned int)ActualLength, (unsigned int)ExpectedLength);

        result = false;
        CAM_IF_Data.CommandErrorCounter++;
    }

    return result;
}

void CAM_IF_ProcessGroundCommand(const CFE_SB_Buffer_t *SBBufPtr)
{
    CFE_MSG_FcnCode_t CommandCode = 0;

    CFE_MSG_GetFcnCode(&SBBufPtr->Msg, &CommandCode);

    switch (CommandCode)
    {
        case CAM_IF_NOOP_CC:
            if (CAM_IF_VerifyCmdLength(&SBBufPtr->Msg, sizeof(CAM_IF_NoopCmd_t)))
            {
                CAM_IF_NoopCmd((const CAM_IF_NoopCmd_t *)SBBufPtr);
            }
            break;

        case CAM_IF_SET_EXPOSURE_CC:
            if (CAM_IF_VerifyCmdLength(&SBBufPtr->Msg, sizeof(CAM_IF_SetExposureCmd_t)))
            {
                CAM_IF_SetExposureCmd((const CAM_IF_SetExposureCmd_t *)SBBufPtr);
            }
            break;

        default:
            CFE_EVS_SendEvent(CAM_IF_CC_ERR_EID, CFE_EVS_EventType_ERROR,
                              "Invalid ground command code: CC = %d", CommandCode);
            break;
    }
}

void CAM_IF_TaskPipe(const CFE_SB_Buffer_t *SBBufPtr)
{
    static CFE_SB_MsgId_t CMD_MID     = CFE_SB_MSGID_RESERVED;
    static CFE_SB_MsgId_t SEND_HK_MID = CFE_SB_MSGID_RESERVED;

    CFE_SB_MsgId_t MsgId = CFE_SB_INVALID_MSG_ID;

    if (!CFE_SB_IsValidMsgId(CMD_MID))
    {
        CMD_MID     = CFE_SB_ValueToMsgId(CAM_IF_CMD_MID);
        SEND_HK_MID = CFE_SB_ValueToMsgId(CAM_IF_SEND_HK_MID);
    }

    CFE_MSG_GetMsgId(&SBBufPtr->Msg, &MsgId);

    if (CFE_SB_MsgId_Equal(MsgId, SEND_HK_MID))
    {
        CAM_IF_SendHkCmd((const CAM_IF_SendHkCmd_t *)SBBufPtr);
    }
    else if (CFE_SB_MsgId_Equal(MsgId, CMD_MID))
    {
        CAM_IF_ProcessGroundCommand(SBBufPtr);
    }
    else
    {
        CFE_EVS_SendEvent(CAM_IF_MID_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IF: invalid command packet, MID = 0x%x",
                          (unsigned int)CFE_SB_MsgIdToValue(MsgId));
    }
}
