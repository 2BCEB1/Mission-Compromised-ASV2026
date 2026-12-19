/** @file rot_if_dispatch.h — SB message / command-code routing. */
#ifndef ROT_IF_DISPATCH_H
#define ROT_IF_DISPATCH_H

#include "cfe.h"
#include "rot_if_msg.h"

bool ROT_IF_VerifyCmdLength(const CFE_MSG_Message_t *MsgPtr, size_t ExpectedLength);
void ROT_IF_ProcessGroundCommand(const CFE_SB_Buffer_t *SBBufPtr);
void ROT_IF_TaskPipe(const CFE_SB_Buffer_t *SBBufPtr);

#endif /* ROT_IF_DISPATCH_H */
