/** @file rot_if_dispatch.c — route SB packets by MID, then by function code. */
#include "rot_if.h"
#include "rot_if_dispatch.h"
#include "rot_if_cmds.h"
#include "rot_if_eventids.h"
#include "rot_if_msgids.h"
#include "rot_if_msg.h"

bool ROT_IF_VerifyCmdLength(const CFE_MSG_Message_t *MsgPtr, size_t ExpectedLength)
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

        CFE_EVS_SendEvent(ROT_IF_CMD_LEN_ERR_EID, CFE_EVS_EventType_ERROR,
                          "Invalid Msg length: ID = 0x%X,  CC = %u, Len = %u, Expected = %u",
                          (unsigned int)CFE_SB_MsgIdToValue(MsgId), (unsigned int)FcnCode,
                          (unsigned int)ActualLength, (unsigned int)ExpectedLength);

        result = false;
        ROT_IF_Data.CommandErrorCounter++;
    }

    return result;
}

void ROT_IF_ProcessGroundCommand(const CFE_SB_Buffer_t *SBBufPtr)
{
    CFE_MSG_FcnCode_t CommandCode = 0;

    CFE_MSG_GetFcnCode(&SBBufPtr->Msg, &CommandCode);

    switch (CommandCode)
    {
        case ROT_IF_NOOP_CC:
            if (ROT_IF_VerifyCmdLength(&SBBufPtr->Msg, sizeof(ROT_IF_NoopCmd_t)))
            {
                ROT_IF_NoopCmd((const ROT_IF_NoopCmd_t *)SBBufPtr);
            }
            break;

        case ROT_IF_SET_ANGLE_CC:
            if (ROT_IF_VerifyCmdLength(&SBBufPtr->Msg, sizeof(ROT_IF_SetAngleCmd_t)))
            {
                ROT_IF_SetAngleCmd((const ROT_IF_SetAngleCmd_t *)SBBufPtr);
            }
            break;

        case ROT_IF_SET_MODE_CC:
            if (ROT_IF_VerifyCmdLength(&SBBufPtr->Msg, sizeof(ROT_IF_SetModeCmd_t)))
            {
                ROT_IF_SetModeCmd((const ROT_IF_SetModeCmd_t *)SBBufPtr);
            }
            break;

        case ROT_IF_TRACK_EN_CC:
            if (ROT_IF_VerifyCmdLength(&SBBufPtr->Msg, sizeof(ROT_IF_TrackEnCmd_t)))
            {
                ROT_IF_TrackEnCmd((const ROT_IF_TrackEnCmd_t *)SBBufPtr);
            }
            break;

        case ROT_IF_TRACK_DIS_CC:
            if (ROT_IF_VerifyCmdLength(&SBBufPtr->Msg, sizeof(ROT_IF_TrackDisCmd_t)))
            {
                ROT_IF_TrackDisCmd((const ROT_IF_TrackDisCmd_t *)SBBufPtr);
            }
            break;

        case ROT_IF_SAFE_MODE_CC:
            if (ROT_IF_VerifyCmdLength(&SBBufPtr->Msg, sizeof(ROT_IF_SafeModeCmd_t)))
            {
                ROT_IF_SafeModeCmd((const ROT_IF_SafeModeCmd_t *)SBBufPtr);
            }
            break;

        case ROT_IF_SET_LIMIT_CC:
            if (ROT_IF_VerifyCmdLength(&SBBufPtr->Msg, sizeof(ROT_IF_SetLimitCmd_t)))
            {
                ROT_IF_SetLimitCmd((const ROT_IF_SetLimitCmd_t *)SBBufPtr);
            }
            break;

        default:
            CFE_EVS_SendEvent(ROT_IF_CC_ERR_EID, CFE_EVS_EventType_ERROR,
                              "Invalid ground command code: CC = %d", CommandCode);
            break;
    }
}

void ROT_IF_TaskPipe(const CFE_SB_Buffer_t *SBBufPtr)
{
    static CFE_SB_MsgId_t CMD_MID     = CFE_SB_MSGID_RESERVED;
    static CFE_SB_MsgId_t SEND_HK_MID = CFE_SB_MSGID_RESERVED;

    CFE_SB_MsgId_t MsgId = CFE_SB_INVALID_MSG_ID;

    if (!CFE_SB_IsValidMsgId(CMD_MID))
    {
        CMD_MID     = CFE_SB_ValueToMsgId(ROT_IF_CMD_MID);
        SEND_HK_MID = CFE_SB_ValueToMsgId(ROT_IF_SEND_HK_MID);
    }

    CFE_MSG_GetMsgId(&SBBufPtr->Msg, &MsgId);

    if (CFE_SB_MsgId_Equal(MsgId, SEND_HK_MID))
    {
        ROT_IF_SendHkCmd((const ROT_IF_SendHkCmd_t *)SBBufPtr);
    }
    else if (CFE_SB_MsgId_Equal(MsgId, CMD_MID))
    {
        ROT_IF_ProcessGroundCommand(SBBufPtr);
    }
    else
    {
        CFE_EVS_SendEvent(ROT_IF_MID_ERR_EID, CFE_EVS_EventType_ERROR,
                          "ROT_IF: invalid command packet, MID = 0x%x",
                          (unsigned int)CFE_SB_MsgIdToValue(MsgId));
    }
}
