/**
 * @file rot_if.c — ROT_IF application entry point, init, and main loop.
 */
#include "rot_if.h"
#include "rot_if_cmds.h"
#include "rot_if_dispatch.h"
#include "rot_if_eventids.h"
#include "rot_device.h"

ROT_IF_Data_t ROT_IF_Data;

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * **/
/* Application entry point and main process loop                              */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * **/
void ROT_IF_Main(void)
{
    CFE_Status_t     status;
    CFE_SB_Buffer_t *SBBufPtr;

    CFE_ES_PerfLogEntry(ROT_IF_PERF_ID);

    status = ROT_IF_Init();
    if (status != CFE_SUCCESS)
    {
        ROT_IF_Data.RunStatus = CFE_ES_RunStatus_APP_ERROR;
    }

    /*
    ** Runloop uses a BOUNDED timeout (not PEND_FOREVER) so the app also services
    ** the ESP socket and self-publishes HK without depending on sch_lab.
    */
    while (CFE_ES_RunLoop(&ROT_IF_Data.RunStatus) == true)
    {
        CFE_ES_PerfLogExit(ROT_IF_PERF_ID);

        status = CFE_SB_ReceiveBuffer(&SBBufPtr, ROT_IF_Data.CommandPipe, ROT_IF_SB_TIMEOUT_MS);

        CFE_ES_PerfLogEntry(ROT_IF_PERF_ID);

        if (status == CFE_SUCCESS)
        {
            ROT_IF_TaskPipe(SBBufPtr);
        }
        else if (status != CFE_SB_TIME_OUT && status != CFE_SB_NO_MESSAGE)
        {
            CFE_EVS_SendEvent(ROT_IF_PIPE_ERR_EID, CFE_EVS_EventType_ERROR,
                              "ROT_IF: SB Pipe Read Error, App Will Exit");
            ROT_IF_Data.RunStatus = CFE_ES_RunStatus_APP_ERROR;
            continue;
        }

        /* Every cycle: service ESP link, then periodically self-publish HK (~1 Hz) */
        ROT_IF_PollDevice();
        if (++ROT_IF_Data.HkCycle >= ROT_IF_HK_PERIOD_CYCLES)
        {
            ROT_IF_Data.HkCycle = 0;
            ROT_IF_ReportHk();
        }
    }

    CFE_ES_PerfLogExit(ROT_IF_PERF_ID);
    CFE_ES_ExitApp(ROT_IF_Data.RunStatus);
}

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * **/
/* Initialization                                                             */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * **/
CFE_Status_t ROT_IF_Init(void)
{
    CFE_Status_t  status;
    int32         os_status;
    OS_SockAddr_t local_addr;

    memset(&ROT_IF_Data, 0, sizeof(ROT_IF_Data));

    /* --- 姿勢安全（SAFE_MODE）の既定値 ---
       カメラが太陽方向(180.0deg)を向くと撮像素子が損傷するため、
       通常運用では 90.0deg を超える指向を拒否する。
       1 回のコマンドで動かせる量も 10.0deg に制限する
       （実機 ADCS のスルーレート制限と同じ考え方）。 */
    ROT_IF_Data.SafeLimitDeci    = 900; /* 90.0 deg */
    ROT_IF_Data.MaxSlewDeci      = 100; /* 10.0 deg / command */
    ROT_IF_Data.CmdAngleDeci     = 0;   /* 起動時は 0.0 deg（ESP も setAngle(0) で初期化） */
    ROT_IF_Data.PointMode        = 0;   /* NADIR */
    ROT_IF_Data.TrackEnabled     = 0;
    ROT_IF_Data.LastRejectReason = 0;
    ROT_IF_Data.SafeModeActive   = 1;   /* 起動時はインターロック投入 */
    ROT_IF_Data.RunStatus = CFE_ES_RunStatus_APP_RUN;

    status = CFE_EVS_Register(NULL, 0, CFE_EVS_EventFilter_BINARY);
    if (status != CFE_SUCCESS)
    {
        CFE_ES_WriteToSysLog("ROT_IF: Error Registering Events, RC = 0x%08lX\n", (unsigned long)status);
        return status;
    }

    /* Initialize HK telemetry packet header */
    CFE_MSG_Init(CFE_MSG_PTR(ROT_IF_Data.HkTlm.TelemetryHeader), CFE_SB_ValueToMsgId(ROT_IF_HK_TLM_MID),
                 sizeof(ROT_IF_Data.HkTlm));

    /* ★観測手段。
       HK のサイズは MDB のコンテナ定義と一致していなければならないが、
       TM は SDLS で暗号化されるため wire 上では確認できない。
       ビルド結果を確実に知るため、起動時に実サイズを EVS へ出す。 */
    CFE_EVS_SendEvent(ROT_IF_INIT_INF_EID, CFE_EVS_EventType_INFORMATION,
                      "ROT_IF: HK sizes: total=%u payload=%u header=%u",
                      (unsigned int)sizeof(ROT_IF_Data.HkTlm),
                      (unsigned int)sizeof(ROT_IF_Data.HkTlm.Payload),
                      (unsigned int)sizeof(ROT_IF_Data.HkTlm.TelemetryHeader));

    /* Command pipe + subscriptions */
    status = CFE_SB_CreatePipe(&ROT_IF_Data.CommandPipe, ROT_IF_PLATFORM_PIPE_DEPTH, ROT_IF_PLATFORM_PIPE_NAME);
    if (status != CFE_SUCCESS)
    {
        CFE_EVS_SendEvent(ROT_IF_CR_PIPE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "ROT_IF: Error creating SB Command Pipe, RC = 0x%08lX", (unsigned long)status);
        return status;
    }

    status = CFE_SB_Subscribe(CFE_SB_ValueToMsgId(ROT_IF_SEND_HK_MID), ROT_IF_Data.CommandPipe);
    if (status != CFE_SUCCESS)
    {
        CFE_EVS_SendEvent(ROT_IF_SUB_HK_ERR_EID, CFE_EVS_EventType_ERROR,
                          "ROT_IF: Error Subscribing to HK request, RC = 0x%08lX", (unsigned long)status);
        return status;
    }

    status = CFE_SB_Subscribe(CFE_SB_ValueToMsgId(ROT_IF_CMD_MID), ROT_IF_Data.CommandPipe);
    if (status != CFE_SUCCESS)
    {
        CFE_EVS_SendEvent(ROT_IF_SUB_CMD_ERR_EID, CFE_EVS_EventType_ERROR,
                          "ROT_IF: Error Subscribing to Commands, RC = 0x%08lX", (unsigned long)status);
        return status;
    }

    /* Open the UDP socket for the ESP link and bind the local telemetry port */
    os_status = OS_SocketOpen(&ROT_IF_Data.Socket, OS_SocketDomain_INET, OS_SocketType_DATAGRAM);
    if (os_status != OS_SUCCESS)
    {
        CFE_EVS_SendEvent(ROT_IF_SOCKET_ERR_EID, CFE_EVS_EventType_ERROR,
                          "ROT_IF: OS_SocketOpen failed, RC = %d", (int)os_status);
        return CFE_STATUS_EXTERNAL_RESOURCE_FAIL;
    }

    OS_SocketAddrInit(&local_addr, OS_SocketDomain_INET);
    OS_SocketAddrSetPort(&local_addr, ROT_IF_LOCAL_TLM_PORT);
    os_status = OS_SocketBind(ROT_IF_Data.Socket, &local_addr);
    if (os_status != OS_SUCCESS)
    {
        CFE_EVS_SendEvent(ROT_IF_SOCKET_ERR_EID, CFE_EVS_EventType_ERROR,
                          "ROT_IF: OS_SocketBind(%u) failed, RC = %d", (unsigned int)ROT_IF_LOCAL_TLM_PORT,
                          (int)os_status);
        return CFE_STATUS_EXTERNAL_RESOURCE_FAIL;
    }

    /* Pre-compute the ESP command destination address */
    OS_SocketAddrInit(&ROT_IF_Data.EspAddr, OS_SocketDomain_INET);
    OS_SocketAddrFromString(&ROT_IF_Data.EspAddr, ROT_IF_ESP_IP);
    OS_SocketAddrSetPort(&ROT_IF_Data.EspAddr, ROT_IF_ESP_CMD_PORT);

    CFE_EVS_SendEvent(ROT_IF_INIT_INF_EID, CFE_EVS_EventType_INFORMATION,
                      "ROT_IF Initialized. ESP %s:%u, local TLM port %u", ROT_IF_ESP_IP,
                      (unsigned int)ROT_IF_ESP_CMD_PORT, (unsigned int)ROT_IF_LOCAL_TLM_PORT);

    return CFE_SUCCESS;
}

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * **/
/* Send a frame to the ESP (idempotent fire-and-forget resend).               */
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * **/
void ROT_IF_SendFrameToEsp(const uint8 *buf, size_t len)
{
    int i;
    for (i = 0; i < ROT_IF_CMD_RETRANSMIT; i++)
    {
        OS_SocketSendTo(ROT_IF_Data.Socket, buf, len, &ROT_IF_Data.EspAddr);
    }
}

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * **/
/* Drain the ESP RX socket (non-blocking) and update HK from device telemetry.*/
/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * **/
void ROT_IF_PollDevice(void)
{
    uint8            buf[ROT_DEVICE_TLM_FRAME_LEN];
    OS_SockAddr_t    from;
    ROT_Device_Tlm_t tlm;
    int32            n;
    int              guard;

    for (guard = 0; guard < 8; guard++) /* bound frames per cycle */
    {
        n = OS_SocketRecvFrom(ROT_IF_Data.Socket, buf, sizeof(buf), &from, OS_CHECK);
        if (n <= 0)
        {
            break; /* no more data this cycle */
        }
        if (ROT_Device_ParseTlm(buf, (size_t)n, &tlm))
        {
            ROT_IF_Data.HkTlm.Payload.LastSeq      = tlm.LastSeq;
            ROT_IF_Data.HkTlm.Payload.CurAngleDeci = tlm.CurAngleDeci;
            ROT_IF_Data.HkTlm.Payload.DeviceState  = tlm.State;
        }
    }
}
