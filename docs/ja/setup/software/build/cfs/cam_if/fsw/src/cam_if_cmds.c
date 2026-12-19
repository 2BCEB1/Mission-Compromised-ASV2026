/** @file cam_if_cmds.c — CAM_IF command handlers. */
#include "cam_if.h"
#include "cam_if_cmds.h"
#include "cam_if_msgids.h"
#include "cam_if_eventids.h"
#include "cam_if_msg.h"
#include "cam_device.h"

void CAM_IF_ReportHk(void)
{
    CAM_IF_Data.HkTlm.Payload.CommandCounter      = CAM_IF_Data.CommandCounter;
    CAM_IF_Data.HkTlm.Payload.CommandErrorCounter = CAM_IF_Data.CommandErrorCounter;

    /* IMU fields (Seq, Accel XYZ, Gyro XYZ, Temp, DeviceState) are refreshed
     * by CAM_IF_PollDevice(); here we only stamp counters + time and transmit. */
    CFE_SB_TimeStampMsg(CFE_MSG_PTR(CAM_IF_Data.HkTlm.TelemetryHeader));
    CFE_SB_TransmitMsg(CFE_MSG_PTR(CAM_IF_Data.HkTlm.TelemetryHeader), true);
}

CFE_Status_t CAM_IF_SendHkCmd(const CAM_IF_SendHkCmd_t *Msg)
{
    (void)Msg;
    CAM_IF_ReportHk();
    return CFE_SUCCESS;
}

CFE_Status_t CAM_IF_NoopCmd(const CAM_IF_NoopCmd_t *Msg)
{
    (void)Msg;
    CAM_IF_Data.CommandCounter++;
    CFE_EVS_SendEvent(CAM_IF_NOOP_INF_EID, CFE_EVS_EventType_INFORMATION, "CAM_IF: NOOP command");
    return CFE_SUCCESS;
}

CFE_Status_t CAM_IF_SetExposureCmd(const CAM_IF_SetExposureCmd_t *Msg)
{
    CAM_IF_Data.CommandCounter++;
    CAM_IF_SendEspCmd(CAM_IF_ESP_CMD_SET_EXPOSURE, Msg->Payload.Mode, Msg->Payload.Value);

    CFE_EVS_SendEvent(CAM_IF_NOOP_INF_EID, CFE_EVS_EventType_INFORMATION,
                      "CAM_IF: SET_EXPOSURE mode=%u value=%u",
                      (unsigned int)Msg->Payload.Mode, (unsigned int)Msg->Payload.Value);
    return CFE_SUCCESS;
}
