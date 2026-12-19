/**
 * @file cam_if.h — CAM_IF application main header.
 *
 * CAM_IF bridges the cFS Software Bus and the physical CAM_ESP (XIAO ESP32-S3
 * Sense: BMI088 IMU) over WiFi/UDP. IMU-first scope is telemetry only:
 * CAM_ESP -> UDP -> CAM_IF -> SB -> to_lab -> ground. Ground TC to CAM_IF is
 * limited to NOOP/SEND_HK; the camera command path (exposure/gain) is a later
 * phase and would add an outbound socket send here, mirroring ROT_IF.
 */
#ifndef CAM_IF_H
#define CAM_IF_H

#include "cfe.h" /* brings osapi.h (OS_Socket*) — see cfe.h */

#include "cam_if_mission_cfg.h"
#include "cam_if_platform_cfg.h"
#include "cam_if_perfids.h"
#include "cam_if_msgids.h"
#include "cam_if_msg.h"

typedef struct
{
    uint8 CommandCounter;
    uint8 CommandErrorCounter;

    CAM_IF_HkTlm_t HkTlm;

    uint32 RunStatus;

    CFE_SB_PipeId_t CommandPipe;

    /* CAM_ESP UDP link (operational data, not reported in HK).
     * IMU-first: RX-only socket bound to CAM_IF_LOCAL_TLM_PORT. */
    osal_id_t Socket;
    uint32    HkCycle; /* self-HK cycle counter */

    /* Outbound command endpoint. Seeded from CAM_IF_ESP_IP and then
     * replaced by the source address of the incoming IMU stream. */
    OS_SockAddr_t EspAddr;
    uint16        CmdSeq;
} CAM_IF_Data_t;

extern CAM_IF_Data_t CAM_IF_Data;

void         CAM_IF_Main(void);
CFE_Status_t CAM_IF_Init(void);

/* Service the ESP link: drain RX socket (non-blocking), update HK from device tlm. */
void CAM_IF_PollDevice(void);

/* Send one 8-byte command frame to CAM_ESP (MAGIC 43 4D | CMD | ARG8 | ARG16 | SEQ). */
void CAM_IF_SendEspCmd(uint8 cmd, uint8 arg8, uint16 arg16);
#define CAM_IF_ESP_CMD_SET_EXPOSURE 0x04

#endif /* CAM_IF_H */
