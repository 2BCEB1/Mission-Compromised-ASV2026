/** @file cam_if_dispatch.h — SB message / command-code routing. */
#ifndef CAM_IF_DISPATCH_H
#define CAM_IF_DISPATCH_H

#include "cfe.h"
#include "cam_if_msg.h"

bool CAM_IF_VerifyCmdLength(const CFE_MSG_Message_t *MsgPtr, size_t ExpectedLength);
void CAM_IF_ProcessGroundCommand(const CFE_SB_Buffer_t *SBBufPtr);
void CAM_IF_TaskPipe(const CFE_SB_Buffer_t *SBBufPtr);

#endif /* CAM_IF_DISPATCH_H */
