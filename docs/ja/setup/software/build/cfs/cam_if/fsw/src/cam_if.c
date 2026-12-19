/**
 * @file cam_if.c — CAM_IF application entry point, init, and main loop.
 */
#include "cam_if.h"
#include "cam_if_cmds.h"
#include "cam_if_dispatch.h"
#include "cam_if_eventids.h"
#include "cam_device.h"

CAM_IF_Data_t CAM_IF_Data;

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * **/
/* Application entry point and main process loop                              */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * **/
void CAM_IF_Main(void)
{
    CFE_Status_t     status;
    CFE_SB_Buffer_t *SBBufPtr;

    CFE_ES_PerfLogEntry(CAM_IF_PERF_ID);

    status = CAM_IF_Init();
    if (status != CFE_SUCCESS)
    {
        CAM_IF_Data.RunStatus = CFE_ES_RunStatus_APP_ERROR;
    }

    /*
    ** Runloop uses a BOUNDED timeout (not PEND_FOREVER) so the app also services
    ** the ESP socket and self-publishes HK without depending on sch_lab.
    */
    while (CFE_ES_RunLoop(&CAM_IF_Data.RunStatus) == true)
    {
        CFE_ES_PerfLogExit(CAM_IF_PERF_ID);

        status = CFE_SB_ReceiveBuffer(&SBBufPtr, CAM_IF_Data.CommandPipe, CAM_IF_SB_TIMEOUT_MS);

        CFE_ES_PerfLogEntry(CAM_IF_PERF_ID);

        if (status == CFE_SUCCESS)
        {
            CAM_IF_TaskPipe(SBBufPtr);
        }
        else if (status != CFE_SB_TIME_OUT && status != CFE_SB_NO_MESSAGE)
        {
            CFE_EVS_SendEvent(CAM_IF_PIPE_ERR_EID, CFE_EVS_EventType_ERROR,
                              "CAM_IF: SB Pipe Read Error, App Will Exit");
            CAM_IF_Data.RunStatus = CFE_ES_RunStatus_APP_ERROR;
            continue;
        }

        /* Every cycle: service ESP link, then periodically self-publish HK (~1 Hz) */
        CAM_IF_PollDevice();
        if (++CAM_IF_Data.HkCycle >= CAM_IF_HK_PERIOD_CYCLES)
        {
            CAM_IF_Data.HkCycle = 0;
            CAM_IF_ReportHk();
        }
    }

    CFE_ES_PerfLogExit(CAM_IF_PERF_ID);
    CFE_ES_ExitApp(CAM_IF_Data.RunStatus);
}

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * **/
/* Initialization                                                             */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * **/
CFE_Status_t CAM_IF_Init(void)
{
    CFE_Status_t  status;
    int32         os_status;
    OS_SockAddr_t local_addr;

    memset(&CAM_IF_Data, 0, sizeof(CAM_IF_Data));
    CAM_IF_Data.RunStatus = CFE_ES_RunStatus_APP_RUN;

    status = CFE_EVS_Register(NULL, 0, CFE_EVS_EventFilter_BINARY);
    if (status != CFE_SUCCESS)
    {
        CFE_ES_WriteToSysLog("CAM_IF: Error Registering Events, RC = 0x%08lX\n", (unsigned long)status);
        return status;
    }

    /* Initialize HK telemetry packet header */
    CFE_MSG_Init(CFE_MSG_PTR(CAM_IF_Data.HkTlm.TelemetryHeader), CFE_SB_ValueToMsgId(CAM_IF_HK_TLM_MID),
                 sizeof(CAM_IF_Data.HkTlm));

    /* Command pipe + subscriptions */
    status = CFE_SB_CreatePipe(&CAM_IF_Data.CommandPipe, CAM_IF_PLATFORM_PIPE_DEPTH, CAM_IF_PLATFORM_PIPE_NAME);
    if (status != CFE_SUCCESS)
    {
        CFE_EVS_SendEvent(CAM_IF_CR_PIPE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IF: Error creating SB Command Pipe, RC = 0x%08lX", (unsigned long)status);
        return status;
    }

    status = CFE_SB_Subscribe(CFE_SB_ValueToMsgId(CAM_IF_SEND_HK_MID), CAM_IF_Data.CommandPipe);
    if (status != CFE_SUCCESS)
    {
        CFE_EVS_SendEvent(CAM_IF_SUB_HK_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IF: Error Subscribing to HK request, RC = 0x%08lX", (unsigned long)status);
        return status;
    }

    status = CFE_SB_Subscribe(CFE_SB_ValueToMsgId(CAM_IF_CMD_MID), CAM_IF_Data.CommandPipe);
    if (status != CFE_SUCCESS)
    {
        CFE_EVS_SendEvent(CAM_IF_SUB_CMD_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IF: Error Subscribing to Commands, RC = 0x%08lX", (unsigned long)status);
        return status;
    }

    /* Open the UDP socket for the ESP link and bind the local telemetry RX port.
     * IMU-first is receive-only: no destination address is pre-computed. */
    os_status = OS_SocketOpen(&CAM_IF_Data.Socket, OS_SocketDomain_INET, OS_SocketType_DATAGRAM);
    if (os_status != OS_SUCCESS)
    {
        CFE_EVS_SendEvent(CAM_IF_SOCKET_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IF: OS_SocketOpen failed, RC = %d", (int)os_status);
        return CFE_STATUS_EXTERNAL_RESOURCE_FAIL;
    }

    OS_SocketAddrInit(&local_addr, OS_SocketDomain_INET);
    OS_SocketAddrSetPort(&local_addr, CAM_IF_LOCAL_TLM_PORT);
    os_status = OS_SocketBind(CAM_IF_Data.Socket, &local_addr);
    if (os_status != OS_SUCCESS)
    {
        CFE_EVS_SendEvent(CAM_IF_SOCKET_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IF: OS_SocketBind(%u) failed, RC = %d", (unsigned int)CAM_IF_LOCAL_TLM_PORT,
                          (int)os_status);
        return CFE_STATUS_EXTERNAL_RESOURCE_FAIL;
    }

    /* Seed the outbound command endpoint. Replaced by the real source
     * address as soon as an IMU frame arrives. */
    OS_SocketAddrInit(&CAM_IF_Data.EspAddr, OS_SocketDomain_INET);
    OS_SocketAddrFromString(&CAM_IF_Data.EspAddr, CAM_IF_ESP_IP);
    OS_SocketAddrSetPort(&CAM_IF_Data.EspAddr, CAM_IF_ESP_CMD_PORT);

    CFE_EVS_SendEvent(CAM_IF_INIT_INF_EID, CFE_EVS_EventType_INFORMATION,
                      "CAM_IF Initialized. IMU on local port %u, cmd -> %s:%u",
                      (unsigned int)CAM_IF_LOCAL_TLM_PORT, CAM_IF_ESP_IP,
                      (unsigned int)CAM_IF_ESP_CMD_PORT);

    return CFE_SUCCESS;
}

/* Send one 8-byte command frame to CAM_ESP. Layout must match
 * cam_esp/XIAO_ESP32S3_CAM_IMU_udp.ino:
 *   MAGIC(2)=43 4D | CMD(1) | ARG8(1) | ARG16(2, big-endian) | SEQ(2, big-endian)
 * Sent from the IMU socket so the source address is the one the ESP accepts. */
void CAM_IF_SendEspCmd(uint8 cmd, uint8 arg8, uint16 arg16)
{
    uint8 f[8];

    CAM_IF_Data.CmdSeq++;

    f[0] = 0x43;
    f[1] = 0x4D;
    f[2] = cmd;
    f[3] = arg8;
    f[4] = (uint8)(arg16 >> 8);
    f[5] = (uint8)(arg16 & 0xFF);
    f[6] = (uint8)(CAM_IF_Data.CmdSeq >> 8);
    f[7] = (uint8)(CAM_IF_Data.CmdSeq & 0xFF);

    OS_SocketSendTo(CAM_IF_Data.Socket, f, sizeof(f), &CAM_IF_Data.EspAddr);
}

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * **/
/* Drain the ESP RX socket (non-blocking) and update HK from device telemetry.*/
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * **/
void CAM_IF_PollDevice(void)
{
    uint8               buf[CAM_DEVICE_IMU_FRAME_LEN];
    OS_SockAddr_t       from;
    CAM_Device_ImuTlm_t tlm;
    int32               n;
    int                 guard;

    for (guard = 0; guard < 8; guard++) /* bound frames per cycle */
    {
        n = OS_SocketRecvFrom(CAM_IF_Data.Socket, buf, sizeof(buf), &from, OS_CHECK);
        if (n <= 0)
        {
            break; /* no more data this cycle */
        }
        if (CAM_Device_ParseImuTlm(buf, (size_t)n, &tlm))
        {
            /* Learn where to send commands from whoever is sending IMU frames. */
            OS_SocketAddrSetPort(&from, CAM_IF_ESP_CMD_PORT);
            CAM_IF_Data.EspAddr = from;

            CAM_IF_Data.HkTlm.Payload.Seq         = tlm.Seq;
            CAM_IF_Data.HkTlm.Payload.AccelX      = tlm.AccelX;
            CAM_IF_Data.HkTlm.Payload.AccelY      = tlm.AccelY;
            CAM_IF_Data.HkTlm.Payload.AccelZ      = tlm.AccelZ;
            CAM_IF_Data.HkTlm.Payload.GyroX       = tlm.GyroX;
            CAM_IF_Data.HkTlm.Payload.GyroY       = tlm.GyroY;
            CAM_IF_Data.HkTlm.Payload.GyroZ       = tlm.GyroZ;
            CAM_IF_Data.HkTlm.Payload.Temp        = tlm.Temp;
            CAM_IF_Data.HkTlm.Payload.DeviceState = tlm.State;
        }
    }
}
