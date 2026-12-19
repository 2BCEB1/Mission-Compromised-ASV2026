/** @file cam_img_cmds.c — CAM_IMG command handlers + HK reporter. */
#include "cam_img.h"
#include "cam_img_cmds.h"
#include "cam_img_msgids.h"
#include "cam_img_eventids.h"
#include "cam_img_msg.h"

void CAM_IMG_ReportHk(void)
{
    CAM_IMG_Data.HkTlm.Payload.CommandCounter      = CAM_IMG_Data.CommandCounter;
    CAM_IMG_Data.HkTlm.Payload.CommandErrorCounter = CAM_IMG_Data.CommandErrorCounter;

    /* Image counters (ImgRxCount/LastImgLen/LastImgSeq/TxTrigCount/DropCount/
     * DeviceState) are maintained by CAM_IMG_PollDevice(); here we only stamp
     * command counters + time and transmit. */
    CFE_SB_TimeStampMsg(CFE_MSG_PTR(CAM_IMG_Data.HkTlm.TelemetryHeader));
    CFE_SB_TransmitMsg(CFE_MSG_PTR(CAM_IMG_Data.HkTlm.TelemetryHeader), true);
}

CFE_Status_t CAM_IMG_SendHkCmd(const CAM_IMG_SendHkCmd_t *Msg)
{
    (void)Msg;
    CAM_IMG_ReportHk();
    return CFE_SUCCESS;
}

CFE_Status_t CAM_IMG_NoopCmd(const CAM_IMG_NoopCmd_t *Msg)
{
    (void)Msg;
    CAM_IMG_Data.CommandCounter++;
    CFE_EVS_SendEvent(CAM_IMG_NOOP_INF_EID, CFE_EVS_EventType_INFORMATION, "CAM_IMG: NOOP command");
    return CFE_SUCCESS;
}

CFE_Status_t CAM_IMG_CaptureCmd(const CAM_IMG_CaptureCmd_t *Msg)
{
    (void)Msg;
    CAM_IMG_Data.CommandCounter++;

    /* One extra frame on top of whatever cadence the ESP is running. The ESP owns
     * the countdown, so this cannot be rephased from here. */
    CAM_IMG_SendEspCmd(CAM_IMG_ESP_CMD_CAPTURE, 0, CAM_IMG_Data.CurAngleDeci);

    CFE_EVS_SendEvent(CAM_IMG_NOOP_INF_EID, CFE_EVS_EventType_INFORMATION,
                      "CAM_IMG: CAPTURE at %u.%u deg%s",
                      (unsigned int)(CAM_IMG_Data.CurAngleDeci / 10),
                      (unsigned int)(CAM_IMG_Data.CurAngleDeci % 10),
                      CAM_IMG_Data.AngleKnown ? "" : " (angle not yet known)");
    return CFE_SUCCESS;
}

CFE_Status_t CAM_IMG_SetIntervalCmd(const CAM_IMG_SetIntervalCmd_t *Msg)
{
    uint16 secs = Msg->Payload.Seconds;

    CAM_IMG_Data.CommandCounter++;
    CAM_IMG_Data.IntervalSec = secs;

    /* The ESP runs the only imaging timer, so this command is the whole mechanism.
     * If the datagram is dropped, CAM_IMG_ReadEspStatus() sees the mismatch in the
     * next status frame and sends it again. */
    CAM_IMG_SendEspCmd(CAM_IMG_ESP_CMD_SET_INTERVAL, 0, secs);

    CFE_EVS_SendEvent(CAM_IMG_NOOP_INF_EID, CFE_EVS_EventType_INFORMATION,
                      "CAM_IMG: imaging interval = %u s%s", (unsigned int)secs,
                      secs ? "" : " (autonomous imaging off)");
    return CFE_SUCCESS;
}
