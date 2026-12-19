/** @file cam_img_dispatch.h — SB message / command-code routing. */
#ifndef CAM_IMG_DISPATCH_H
#define CAM_IMG_DISPATCH_H

#include "cfe.h"
#include "cam_img_msg.h"

bool CAM_IMG_VerifyCmdLength(const CFE_MSG_Message_t *MsgPtr, size_t ExpectedLength);
void CAM_IMG_ProcessGroundCommand(const CFE_SB_Buffer_t *SBBufPtr);
void CAM_IMG_TaskPipe(const CFE_SB_Buffer_t *SBBufPtr);

#endif /* CAM_IMG_DISPATCH_H */
