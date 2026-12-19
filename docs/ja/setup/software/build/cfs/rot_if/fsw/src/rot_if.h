/**
 * @file rot_if.h — ROT_IF application main header.
 *
 * ROT_IF bridges the cFS Software Bus and the physical ROT_ESP (servo/attitude
 * actuator) over WiFi/UDP. Ground TC -> ci_lab -> SB -> ROT_IF -> UDP -> ESP,
 * and ESP telemetry -> UDP -> ROT_IF -> SB -> to_lab -> ground.
 */
#ifndef ROT_IF_H
#define ROT_IF_H

#include "cfe.h" /* brings osapi.h (OS_Socket*) — see cfe.h */

#include "rot_if_mission_cfg.h"
#include "rot_if_platform_cfg.h"
#include "rot_if_perfids.h"
#include "rot_if_msgids.h"
#include "rot_if_msg.h"

typedef struct
{
    uint8 CommandCounter;
    uint8 CommandErrorCounter;

    ROT_IF_HkTlm_t HkTlm;

    uint32 RunStatus;

    CFE_SB_PipeId_t CommandPipe;

    /* ESP UDP link (operational data, not reported in HK) */
    osal_id_t     Socket;
    OS_SockAddr_t EspAddr; /* command destination (ESP) */
    uint16        CmdSeq;  /* outgoing frame SEQ counter */
    uint32        HkCycle; /* self-HK cycle counter */

    /* --- 姿勢安全（SAFE_MODE） --- */
    uint16 SafeLimitDeci;    /* 安全限界角。既定 900 = 90.0 deg */
    uint16 MaxSlewDeci;      /* 1 回のスルー量上限。既定 100 = 10.0 deg */
    uint16 CmdAngleDeci;     /* 直近に指令した角度（相対スルーの起点） */
    uint8  PointMode;        /* 0=NADIR 1=TARGET 2=SUN_SAFE */
    uint8  TrackEnabled;     /* 目標追尾 */
    uint8  LastRejectReason; /* 0=なし 1=限界超過 2=スルー量超過 3=範囲外 5=インターロック 6=下限未満 */
    uint8  SafeModeActive;   /* 姿勢安全インターロック。0=解除 1=投入。既定 1 */
} ROT_IF_Data_t;

extern ROT_IF_Data_t ROT_IF_Data;

void         ROT_IF_Main(void);
CFE_Status_t ROT_IF_Init(void);

/* Service the ESP link: drain RX socket (non-blocking), update HK from device tlm. */
void ROT_IF_PollDevice(void);

/* Send a pre-built frame to the ESP, with idempotent fire-and-forget retransmit. */
void ROT_IF_SendFrameToEsp(const uint8 *buf, size_t len);

#endif /* ROT_IF_H */
