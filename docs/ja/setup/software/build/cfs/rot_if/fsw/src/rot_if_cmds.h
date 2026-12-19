/** @file rot_if_cmds.h — command handlers + HK reporter. */
#ifndef ROT_IF_CMDS_H
#define ROT_IF_CMDS_H

#include "cfe_error.h"
#include "rot_if_msg.h"

CFE_Status_t ROT_IF_SendHkCmd(const ROT_IF_SendHkCmd_t *Msg);
CFE_Status_t ROT_IF_NoopCmd(const ROT_IF_NoopCmd_t *Msg);
CFE_Status_t ROT_IF_SetAngleCmd(const ROT_IF_SetAngleCmd_t *Msg);
CFE_Status_t ROT_IF_SetModeCmd(const ROT_IF_SetModeCmd_t *Msg);
CFE_Status_t ROT_IF_TrackEnCmd(const ROT_IF_TrackEnCmd_t *Msg);
CFE_Status_t ROT_IF_TrackDisCmd(const ROT_IF_TrackDisCmd_t *Msg);
CFE_Status_t ROT_IF_SafeModeCmd(const ROT_IF_SafeModeCmd_t *Msg);
CFE_Status_t ROT_IF_SetLimitCmd(const ROT_IF_SetLimitCmd_t *Msg);

/* Build + publish HK. Shared by the SEND_HK handler and the runloop self-timer. */
void ROT_IF_ReportHk(void);

#endif /* ROT_IF_CMDS_H */
