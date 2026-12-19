/** @file cam_img_cmds.h — command handlers + HK reporter. */
#ifndef CAM_IMG_CMDS_H
#define CAM_IMG_CMDS_H

#include "cfe_error.h"
#include "cam_img_msg.h"

CFE_Status_t CAM_IMG_SendHkCmd(const CAM_IMG_SendHkCmd_t *Msg);
CFE_Status_t CAM_IMG_NoopCmd(const CAM_IMG_NoopCmd_t *Msg);
CFE_Status_t CAM_IMG_CaptureCmd(const CAM_IMG_CaptureCmd_t *Msg);
CFE_Status_t CAM_IMG_SetIntervalCmd(const CAM_IMG_SetIntervalCmd_t *Msg);

/* Build + publish HK. Shared by the SEND_HK handler and the runloop self-timer. */
void CAM_IMG_ReportHk(void);

#endif /* CAM_IMG_CMDS_H */
