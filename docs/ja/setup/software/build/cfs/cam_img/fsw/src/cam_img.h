/**
 * @file cam_img.h — CAM_IMG application main header.
 *
 * CAM_IMG receives one QVGA JPEG per UDP datagram from CAM_ESP, writes it to a
 * file under /cf, and issues an on-board CF_TxFileCmd (class 1) so the cf app
 * CFDP-downlinks it to the Yamcs cfdpDown bucket.
 *
 * CAM_IMG drives the camera instead of
 * watching a self-triggering device:
 *   - it owns the imaging cadence (CAM_SET_INTERVAL, 0 = off) and takes single
 *     frames on CAM_CAPTURE, which is what keeps the 9600-baud downlink inside
 *     its budget;
 *   - it pushes the current pointing angle to the ESP at 1 Hz, taken from
 *     ROT_IF housekeeping on the software bus. The ESP uses it for nothing but
 *     the sun-damage latch, and the traffic never leaves spacecraft-net;
 *   - it receives ESP status frames on a separate port and republishes the
 *     latch state in its own housekeeping.
 */
#ifndef CAM_IMG_H
#define CAM_IMG_H

#include "cfe.h"

#include "cam_img_mission_cfg.h"
#include "cam_img_platform_cfg.h"
#include "cam_img_perfids.h"
#include "cam_img_msgids.h"
#include "cam_img_msg.h"

typedef struct
{
    uint8 CommandCounter;
    uint8 CommandErrorCounter;

    CAM_IMG_HkTlm_t HkTlm;

    uint32 RunStatus;

    CFE_SB_PipeId_t CommandPipe;

    osal_id_t Socket;      /* image RX, bound to CAM_IMG_LOCAL_IMG_PORT.
                              Also used to send command frames to the ESP. */
    osal_id_t StatSocket;  /* ESP status RX, bound to CAM_IMG_LOCAL_STAT_PORT */
    uint32    HkCycle;

    /* ---- camera control ---- */
    OS_SockAddr_t EspAddr;        /* ESP command endpoint; learned from RX */
    bool          EspAddrKnown;   /* false until a datagram has been seen */
    uint32        LastStateSec;   /* clock second of the last STATE push */
    uint32        IntervalSec;    /* cadence we want; 0 = autonomous imaging off */
    uint32        EspIntervalSec; /* cadence the ESP last reported running at */
    uint16        CmdSeq;         /* sequence put in outgoing command frames */
    uint16        CurAngleDeci;   /* cached from ROT_IF housekeeping */
    bool          AngleKnown;     /* false until the first ROT_IF HK arrives */
    uint8         StatBuf[64];    /* one ESP status datagram */

    /* one chunk datagram lands here */
    uint8 RxBuf[CAM_IMG_MAX_DGRAM];

    /* per-image reassembly (no-loss-tolerance; hooks for future retransmit) */
    uint16 AsmSeq;       /* IMG_SEQ being assembled; 0xFFFF = idle */
    uint32 AsmTotalLen;  /* expected full JPEG length */
    uint16 AsmChunkCnt;  /* expected chunk count */
    uint16 AsmExpCrc;    /* expected whole-JPEG CRC */
    uint32 AsmRecvMask;  /* bit i set = chunk i received (<=32 chunks) */
    uint32 AsmRecvCount; /* number of distinct chunks received */
    uint8  AsmBuf[CAM_IMG_MAX_FRAME]; /* reassembled JPEG */
} CAM_IMG_Data_t;

extern CAM_IMG_Data_t CAM_IMG_Data;

/* Command frame to CAM_ESP: MAGIC 43 4D | CMD | ARG8 | ARG16 | SEQ (8 bytes).
 * Mirrors cam_esp/XIAO_ESP32S3_CAM_IMU_udp.ino. */
#define CAM_IMG_ESP_CMD_STATE        0x01 /* ARG16 = pointing angle, deci-degrees */
#define CAM_IMG_ESP_CMD_CAPTURE      0x02 /* ARG16 = pointing angle */
#define CAM_IMG_ESP_CMD_SET_INTERVAL 0x03 /* ARG16 = seconds, 0 = off */
#define CAM_IMG_ESP_CMD_SET_EXPOSURE 0x04 /* ARG8 = mode, ARG16 = value (cam_if) */

void         CAM_IMG_Main(void);
CFE_Status_t CAM_IMG_Init(void);
void         CAM_IMG_PollDevice(void);
void         CAM_IMG_PollEspStatus(void);
void         CAM_IMG_SendEspCmd(uint8 cmd, uint8 arg8, uint16 arg16);

#endif /* CAM_IMG_H */
