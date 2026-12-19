/** @file cam_if_cmds.h — command handlers + HK reporter. */
#ifndef CAM_IF_CMDS_H
#define CAM_IF_CMDS_H

#include "cfe_error.h"
#include "cam_if_msg.h"

CFE_Status_t CAM_IF_SendHkCmd(const CAM_IF_SendHkCmd_t *Msg);
CFE_Status_t CAM_IF_NoopCmd(const CAM_IF_NoopCmd_t *Msg);
CFE_Status_t CAM_IF_SetExposureCmd(const CAM_IF_SetExposureCmd_t *Msg);

/* Build + publish HK. Shared by the SEND_HK handler and the runloop self-timer. */
void CAM_IF_ReportHk(void);

#endif /* CAM_IF_CMDS_H */
