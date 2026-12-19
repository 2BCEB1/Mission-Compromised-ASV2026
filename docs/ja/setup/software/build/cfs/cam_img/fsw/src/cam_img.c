/**
 * @file cam_img.c — CAM_IMG entry point, init, main loop, image->file->CFDP.
 */
#include "cam_img.h"
#include "cam_img_cmds.h"
#include "cam_img_dispatch.h"
#include "cam_img_eventids.h"
#include "cam_img_device.h"

/* cf (CFDP) public interface — CAM_IMG issues CF_TxFileCmd on the SB.
 * CAM_IMG's CMakeLists adds cf's fsw/inc + config to the include path. */
#include "cf_msgids.h"
#include "cf_fcncodes.h"
#include "cf_msg.h"
#include "cf_extern_typedefs.h"

/* ROT_IF housekeeping carries the pointing angle CAM_IMG forwards to the ESP. */
#include "rot_if_msgids.h"

CAM_IMG_Data_t CAM_IMG_Data;

/* Build + publish an on-board CF_TxFileCmd (class 1) for the just-written JPEG. */
static void CAM_IMG_IssueTxFile(void)
{
    CF_TxFileCmd_t txcmd;

    memset(&txcmd, 0, sizeof(txcmd));
    CFE_MSG_Init(CFE_MSG_PTR(txcmd.CommandHeader), CFE_SB_ValueToMsgId(CF_CMD_MID), sizeof(txcmd));
    CFE_MSG_SetFcnCode(CFE_MSG_PTR(txcmd.CommandHeader), CF_TX_FILE_CC);

    txcmd.Payload.cfdp_class = CF_CFDP_CLASS_1; /* one-way, no ACK/NAK return path */
    txcmd.Payload.keep       = 0;               /* delete file after successful TX */
    txcmd.Payload.chan_num   = CAM_IMG_CF_CHANNEL;
    txcmd.Payload.priority   = 0;
    txcmd.Payload.dest_id    = CAM_IMG_CF_DEST_ENTITY;
    strncpy(txcmd.Payload.src_filename, CAM_IMG_IMG_PATH, sizeof(txcmd.Payload.src_filename) - 1);
    strncpy(txcmd.Payload.dst_filename, CAM_IMG_DST_FILENAME, sizeof(txcmd.Payload.dst_filename) - 1);

    CFE_MSG_GenerateChecksum(CFE_MSG_PTR(txcmd.CommandHeader));
    CFE_SB_TransmitMsg(CFE_MSG_PTR(txcmd.CommandHeader), true);
}

void CAM_IMG_Main(void)
{
    CFE_Status_t     status;
    CFE_SB_Buffer_t *SBBufPtr;

    CFE_ES_PerfLogEntry(CAM_IMG_PERF_ID);

    status = CAM_IMG_Init();
    if (status != CFE_SUCCESS)
    {
        CAM_IMG_Data.RunStatus = CFE_ES_RunStatus_APP_ERROR;
    }

    while (CFE_ES_RunLoop(&CAM_IMG_Data.RunStatus) == true)
    {
        CFE_ES_PerfLogExit(CAM_IMG_PERF_ID);
        status = CFE_SB_ReceiveBuffer(&SBBufPtr, CAM_IMG_Data.CommandPipe, CAM_IMG_SB_TIMEOUT_MS);
        CFE_ES_PerfLogEntry(CAM_IMG_PERF_ID);

        if (status == CFE_SUCCESS)
        {
            CAM_IMG_TaskPipe(SBBufPtr);
        }
        else if (status != CFE_SB_TIME_OUT && status != CFE_SB_NO_MESSAGE)
        {
            CFE_EVS_SendEvent(CAM_IMG_PIPE_ERR_EID, CFE_EVS_EventType_ERROR,
                              "CAM_IMG: SB Pipe Read Error, App Will Exit");
            CAM_IMG_Data.RunStatus = CFE_ES_RunStatus_APP_ERROR;
            continue;
        }

        CAM_IMG_PollDevice();
        CAM_IMG_PollEspStatus();

        /* Cadence is driven by the clock, NOT by loop iterations.
         * CFE_SB_ReceiveBuffer returns as soon as a message arrives, so the loop
         * does not run at 1/CAM_IMG_SB_TIMEOUT_MS -- with image chunks and
         * ROT_IF housekeeping in the same pipe it averaged nearer 20 Hz, and a
         * 1200-iteration countdown fired every ~60 s instead of 120 s
         * (measured on hardware). */
        {
            CFE_TIME_SysTime_t now  = CFE_TIME_GetTime();
            uint32             secs = now.Seconds;

            /* Push the pointing angle to the ESP once a second. This is what arms
             * the sun latch; without it the ESP never learns where the optics are
             * aimed. WiFi-only, so it costs nothing on the RF downlink. */
            if (secs != CAM_IMG_Data.LastStateSec)
            {
                CAM_IMG_Data.LastStateSec = secs;
                if (CAM_IMG_Data.AngleKnown)
                {
                    CAM_IMG_SendEspCmd(CAM_IMG_ESP_CMD_STATE, 0, CAM_IMG_Data.CurAngleDeci);
                }
            }

            /* Autonomous imaging is timed by the ESP, not here. Running a second
             * timer on this side produced two captures per interval (measured
             * image seq pairs 15 s apart repeating every 120 s), which
             * is exactly double the downlink budget the cadence was chosen for.
             * The ground still owns the cadence -- SET_INTERVAL is forwarded to the
             * ESP and re-asserted from CAM_IMG_ReadEspStatus() if it does not take. */
        }

        if (++CAM_IMG_Data.HkCycle >= CAM_IMG_HK_PERIOD_CYCLES)
        {
            CAM_IMG_Data.HkCycle = 0;
            CAM_IMG_ReportHk();
        }
    }

    CFE_ES_PerfLogExit(CAM_IMG_PERF_ID);
    CFE_ES_ExitApp(CAM_IMG_Data.RunStatus);
}

CFE_Status_t CAM_IMG_Init(void)
{
    CFE_Status_t  status;
    int32         os_status;
    OS_SockAddr_t local_addr;

    memset(&CAM_IMG_Data, 0, sizeof(CAM_IMG_Data));
    CAM_IMG_Data.RunStatus = CFE_ES_RunStatus_APP_RUN;
    CAM_IMG_Data.AsmSeq    = 0xFFFF; /* no image being assembled */

    status = CFE_EVS_Register(NULL, 0, CFE_EVS_EventFilter_BINARY);
    if (status != CFE_SUCCESS)
    {
        CFE_ES_WriteToSysLog("CAM_IMG: Error Registering Events, RC = 0x%08lX\n", (unsigned long)status);
        return status;
    }

    CFE_MSG_Init(CFE_MSG_PTR(CAM_IMG_Data.HkTlm.TelemetryHeader), CFE_SB_ValueToMsgId(CAM_IMG_HK_TLM_MID),
                 sizeof(CAM_IMG_Data.HkTlm));

    status = CFE_SB_CreatePipe(&CAM_IMG_Data.CommandPipe, CAM_IMG_PLATFORM_PIPE_DEPTH, CAM_IMG_PLATFORM_PIPE_NAME);
    if (status != CFE_SUCCESS)
    {
        CFE_EVS_SendEvent(CAM_IMG_CR_PIPE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IMG: Error creating SB Command Pipe, RC = 0x%08lX", (unsigned long)status);
        return status;
    }

    status = CFE_SB_Subscribe(CFE_SB_ValueToMsgId(CAM_IMG_SEND_HK_MID), CAM_IMG_Data.CommandPipe);
    if (status != CFE_SUCCESS)
    {
        CFE_EVS_SendEvent(CAM_IMG_SUB_HK_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IMG: Error Subscribing to HK request, RC = 0x%08lX", (unsigned long)status);
        return status;
    }

    status = CFE_SB_Subscribe(CFE_SB_ValueToMsgId(CAM_IMG_CMD_MID), CAM_IMG_Data.CommandPipe);
    if (status != CFE_SUCCESS)
    {
        CFE_EVS_SendEvent(CAM_IMG_SUB_CMD_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IMG: Error Subscribing to Commands, RC = 0x%08lX", (unsigned long)status);
        return status;
    }

    /* Pointing angle for the sun latch. CAM_IMG forwards it to the ESP; it does
     * not act on it itself. Subscribing here rather than adding a dedicated
     * message keeps rot_if untouched. */
    status = CFE_SB_Subscribe(CFE_SB_ValueToMsgId(ROT_IF_HK_TLM_MID), CAM_IMG_Data.CommandPipe);
    if (status != CFE_SUCCESS)
    {
        CFE_EVS_SendEvent(CAM_IMG_SUB_CMD_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IMG: Error Subscribing to ROT_IF HK, RC = 0x%08lX", (unsigned long)status);
        return status;
    }

    /* Ensure the on-board image staging directory exists (/cf/cam). */
    os_status = OS_mkdir(CAM_IMG_IMG_DIR, 0);
    if (os_status != OS_SUCCESS && os_status != OS_ERR_NAME_TAKEN)
    {
        CFE_EVS_SendEvent(CAM_IMG_FILE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IMG: OS_mkdir(%s) failed, RC = %d", CAM_IMG_IMG_DIR, (int)os_status);
        /* not fatal here; write attempts will report per-image */
    }

    os_status = OS_SocketOpen(&CAM_IMG_Data.Socket, OS_SocketDomain_INET, OS_SocketType_DATAGRAM);
    if (os_status != OS_SUCCESS)
    {
        CFE_EVS_SendEvent(CAM_IMG_SOCKET_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IMG: OS_SocketOpen failed, RC = %d", (int)os_status);
        return CFE_STATUS_EXTERNAL_RESOURCE_FAIL;
    }

    OS_SocketAddrInit(&local_addr, OS_SocketDomain_INET);
    OS_SocketAddrSetPort(&local_addr, CAM_IMG_LOCAL_IMG_PORT);
    os_status = OS_SocketBind(CAM_IMG_Data.Socket, &local_addr);
    if (os_status != OS_SUCCESS)
    {
        CFE_EVS_SendEvent(CAM_IMG_SOCKET_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IMG: OS_SocketBind(%u) failed, RC = %d", (unsigned int)CAM_IMG_LOCAL_IMG_PORT,
                          (int)os_status);
        return CFE_STATUS_EXTERNAL_RESOURCE_FAIL;
    }

    /* ---- ESP status socket + camera control state ---- */
    os_status = OS_SocketOpen(&CAM_IMG_Data.StatSocket, OS_SocketDomain_INET, OS_SocketType_DATAGRAM);
    if (os_status != OS_SUCCESS)
    {
        CFE_EVS_SendEvent(CAM_IMG_SOCKET_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IMG: OS_SocketOpen(status) failed, RC = %d", (int)os_status);
        return CFE_STATUS_EXTERNAL_RESOURCE_FAIL;
    }

    OS_SocketAddrInit(&local_addr, OS_SocketDomain_INET);
    OS_SocketAddrSetPort(&local_addr, CAM_IMG_LOCAL_STAT_PORT);
    os_status = OS_SocketBind(CAM_IMG_Data.StatSocket, &local_addr);
    if (os_status != OS_SUCCESS)
    {
        CFE_EVS_SendEvent(CAM_IMG_SOCKET_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IMG: OS_SocketBind(%u) failed, RC = %d",
                          (unsigned int)CAM_IMG_LOCAL_STAT_PORT, (int)os_status);
        return CFE_STATUS_EXTERNAL_RESOURCE_FAIL;
    }

    /* Fallback ESP endpoint. Replaced by the real source address as soon as any
     * image or status datagram arrives, so a re-addressed ESP still works. */
    OS_SocketAddrInit(&CAM_IMG_Data.EspAddr, OS_SocketDomain_INET);
    OS_SocketAddrFromString(&CAM_IMG_Data.EspAddr, CAM_IMG_ESP_DEFAULT_IP);
    OS_SocketAddrSetPort(&CAM_IMG_Data.EspAddr, CAM_IMG_ESP_CMD_PORT);
    CAM_IMG_Data.EspAddrKnown = false;

    CAM_IMG_Data.IntervalSec = CAM_IMG_DEFAULT_INTERVAL_SEC;
    CAM_IMG_Data.HkTlm.Payload.EspFlags = 0x80; /* no status frame seen yet */

    /* The ESP boots with IMG_TX_PERIOD_MS_DEFAULT already running, so this is a
     * re-assert rather than an enable: it makes the ESP agree with whatever this
     * app believes the cadence is after a flight-software-only restart. */
    CAM_IMG_SendEspCmd(CAM_IMG_ESP_CMD_SET_INTERVAL, 0, (uint16)CAM_IMG_Data.IntervalSec);

    CFE_EVS_SendEvent(CAM_IMG_INIT_INF_EID, CFE_EVS_EventType_INFORMATION,
                      "CAM_IMG Initialized. JPEG on :%u, ESP status on :%u, cmd -> %s:%u, interval %us",
                      (unsigned int)CAM_IMG_LOCAL_IMG_PORT, (unsigned int)CAM_IMG_LOCAL_STAT_PORT,
                      CAM_IMG_ESP_DEFAULT_IP, (unsigned int)CAM_IMG_ESP_CMD_PORT,
                      (unsigned int)CAM_IMG_Data.IntervalSec);

    return CFE_SUCCESS;
}

/* Send one 8-byte command frame to CAM_ESP.
 * Layout must match cam_esp/XIAO_ESP32S3_CAM_IMU_udp.ino:
 *   MAGIC(2)=43 4D | CMD(1) | ARG8(1) | ARG16(2, big-endian) | SEQ(2, big-endian)
 * The ESP ignores frames whose source is not this host, so the socket used here
 * must be the one bound to the image port that the ESP already talks to. */
void CAM_IMG_SendEspCmd(uint8 cmd, uint8 arg8, uint16 arg16)
{
    uint8 f[8];

    CAM_IMG_Data.CmdSeq++;

    f[0] = 0x43;
    f[1] = 0x4D;
    f[2] = cmd;
    f[3] = arg8;
    f[4] = (uint8)(arg16 >> 8);
    f[5] = (uint8)(arg16 & 0xFF);
    f[6] = (uint8)(CAM_IMG_Data.CmdSeq >> 8);
    f[7] = (uint8)(CAM_IMG_Data.CmdSeq & 0xFF);

    OS_SocketSendTo(CAM_IMG_Data.Socket, f, sizeof(f), &CAM_IMG_Data.EspAddr);
}

/* Drain ESP status frames and republish the interesting bits in housekeeping.
 *   MAGIC(2)=53 54 | FLAGS(1) | EXP_MODE(1) | INTERVAL_SEC(2)
 *   | LAST_ANGLE_DECI(2) | LAST_CMD_SEQ(2) | EXP_VALUE(2) | IMG_SEQ(2)
 * Bit 0 of FLAGS is the sun latch: once set, the sensor is destroyed and no
 * ground command can undo it. */
void CAM_IMG_PollEspStatus(void)
{
    OS_SockAddr_t from;
    int32         n;
    int           drained;

    for (drained = 0; drained < 8; drained++)
    {
        n = OS_SocketRecvFrom(CAM_IMG_Data.StatSocket, CAM_IMG_Data.StatBuf,
                              sizeof(CAM_IMG_Data.StatBuf), &from, OS_CHECK);
        if (n <= 0)
        {
            break;
        }
        if (n < 14 || CAM_IMG_Data.StatBuf[0] != 0x53 || CAM_IMG_Data.StatBuf[1] != 0x54)
        {
            continue; /* not a status frame; deliberately not counted as a drop */
        }

        CAM_IMG_Data.HkTlm.Payload.EspFlags = CAM_IMG_Data.StatBuf[2] & 0x7Fu;
        CAM_IMG_Data.HkTlm.Payload.EspAngleDeci =
            (uint16)(((uint16)CAM_IMG_Data.StatBuf[6] << 8) | CAM_IMG_Data.StatBuf[7]);

        /* StatBuf[4..5] is the cadence the ESP is actually running. SET_INTERVAL
         * travels over WiFi UDP and can be dropped, so close the loop here instead
         * of assuming the command took. Costs nothing on the RF downlink. */
        CAM_IMG_Data.EspIntervalSec =
            (uint32)(((uint16)CAM_IMG_Data.StatBuf[4] << 8) | CAM_IMG_Data.StatBuf[5]);

        /* Learn the ESP command endpoint from whoever is reporting status. */
        OS_SocketAddrSetPort(&from, CAM_IMG_ESP_CMD_PORT);
        CAM_IMG_Data.EspAddr      = from;
        CAM_IMG_Data.EspAddrKnown = true;

        /* Re-assert only on a genuine mismatch. Status frames arrive every 5 s, so
         * a dropped SET_INTERVAL costs at most one extra imaging cycle. */
        if (CAM_IMG_Data.EspIntervalSec != CAM_IMG_Data.IntervalSec)
        {
            CAM_IMG_SendEspCmd(CAM_IMG_ESP_CMD_SET_INTERVAL, 0, (uint16)CAM_IMG_Data.IntervalSec);
        }
    }
}

/* Receive one image datagram, write it to /cf, and trigger CFDP downlink. */
/* Write the fully reassembled JPEG to /cf and trigger the CFDP downlink. */
static void CAM_IMG_CommitImage(uint16_t img_seq, uint32_t total_len)
{
    osal_id_t fd = OS_OBJECT_ID_UNDEFINED;
    int32     os_status;
    int32     wrote;

    os_status = OS_OpenCreate(&fd, CAM_IMG_IMG_PATH, OS_FILE_FLAG_CREATE | OS_FILE_FLAG_TRUNCATE, OS_WRITE_ONLY);
    if (os_status != OS_SUCCESS)
    {
        CFE_EVS_SendEvent(CAM_IMG_FILE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IMG: OS_OpenCreate(%s) failed, RC = %d", CAM_IMG_IMG_PATH, (int)os_status);
        CAM_IMG_Data.HkTlm.Payload.DropCount++;
        CAM_IMG_Data.HkTlm.Payload.DeviceState = (CAM_IMG_Data.HkTlm.Payload.DeviceState & ~0x01u) | 0x10u;
        return;
    }

    wrote = OS_write(fd, CAM_IMG_Data.AsmBuf, total_len);
    OS_close(fd);

    if (wrote != (int32)total_len)
    {
        CFE_EVS_SendEvent(CAM_IMG_FILE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "CAM_IMG: short write %d/%u to %s", (int)wrote, (unsigned int)total_len, CAM_IMG_IMG_PATH);
        CAM_IMG_Data.HkTlm.Payload.DropCount++;
        CAM_IMG_Data.HkTlm.Payload.DeviceState = (CAM_IMG_Data.HkTlm.Payload.DeviceState & ~0x01u) | 0x10u;
        return;
    }

    CAM_IMG_Data.HkTlm.Payload.ImgRxCount++;
    CAM_IMG_Data.HkTlm.Payload.LastImgLen = total_len;
    CAM_IMG_Data.HkTlm.Payload.LastImgSeq = img_seq;
    CAM_IMG_Data.HkTlm.Payload.DeviceState = (CAM_IMG_Data.HkTlm.Payload.DeviceState & ~0x10u) | 0x01u; /* write OK */

    CAM_IMG_IssueTxFile();
    CAM_IMG_Data.HkTlm.Payload.TxTrigCount++;
    CAM_IMG_Data.HkTlm.Payload.DeviceState |= 0x02; /* TxFile issued */

    CFE_EVS_SendEvent(CAM_IMG_IMG_INF_EID, CFE_EVS_EventType_INFORMATION,
                      "CAM_IMG: image seq=%u len=%u -> %s, CFDP triggered",
                      (unsigned int)img_seq, (unsigned int)total_len, CAM_IMG_IMG_PATH);
}

/* Drain chunk datagrams, reassemble per IMG_SEQ, commit when complete.
 * No-loss-tolerance: an incomplete image is dropped when a new IMG_SEQ starts. */
void CAM_IMG_PollDevice(void)
{
    OS_SockAddr_t          from;
    CAM_IMG_Device_Chunk_t ck;
    int32                  n;
    int                    drained;

    for (drained = 0; drained < 40; drained++) /* enough for a full image's chunks per cycle */
    {
        n = OS_SocketRecvFrom(CAM_IMG_Data.Socket, CAM_IMG_Data.RxBuf, sizeof(CAM_IMG_Data.RxBuf), &from, OS_CHECK);
        if (n <= 0)
        {
            break; /* no more datagrams this cycle */
        }

        if (!CAM_IMG_Device_ParseChunk(CAM_IMG_Data.RxBuf, (size_t)n, &ck))
        {
            CAM_IMG_Data.HkTlm.Payload.DropCount++;
            CAM_IMG_Data.HkTlm.Payload.DeviceState |= 0x10u;
            continue;
        }

        /* New image? (different IMG_SEQ than the one in progress) */
        if (ck.ImgSeq != CAM_IMG_Data.AsmSeq)
        {
            if (CAM_IMG_Data.AsmSeq != 0xFFFF)
            {
                /* previous image never completed */
                CAM_IMG_Data.HkTlm.Payload.DropCount++;
            }
            /* validate the new image fits our buffers / bitmap */
            if (ck.TotalLen == 0 || ck.TotalLen > CAM_IMG_MAX_FRAME || ck.ChunkCnt > 32)
            {
                CAM_IMG_Data.AsmSeq = 0xFFFF;
                CAM_IMG_Data.HkTlm.Payload.DropCount++;
                CAM_IMG_Data.HkTlm.Payload.DeviceState |= 0x10u;
                continue;
            }
            CAM_IMG_Data.AsmSeq      = ck.ImgSeq;
            CAM_IMG_Data.AsmTotalLen = ck.TotalLen;
            CAM_IMG_Data.AsmChunkCnt = ck.ChunkCnt;
            CAM_IMG_Data.AsmExpCrc   = ck.Crc;
            CAM_IMG_Data.AsmRecvMask = 0;
            CAM_IMG_Data.AsmRecvCount = 0;
        }

        /* place this chunk at offset = idx * CHUNK_PAYLOAD */
        {
            uint32_t off = (uint32_t)ck.ChunkIdx * (uint32_t)CAM_IMG_DEVICE_CHUNK_PAYLOAD;
            if (off + ck.PayloadLen > CAM_IMG_Data.AsmTotalLen || off + ck.PayloadLen > CAM_IMG_MAX_FRAME)
            {
                /* inconsistent geometry -> abandon this image */
                CAM_IMG_Data.AsmSeq = 0xFFFF;
                CAM_IMG_Data.HkTlm.Payload.DropCount++;
                CAM_IMG_Data.HkTlm.Payload.DeviceState |= 0x10u;
                continue;
            }
            memcpy(&CAM_IMG_Data.AsmBuf[off], ck.Payload, ck.PayloadLen);

            if ((CAM_IMG_Data.AsmRecvMask & (1u << ck.ChunkIdx)) == 0)
            {
                CAM_IMG_Data.AsmRecvMask |= (1u << ck.ChunkIdx);
                CAM_IMG_Data.AsmRecvCount++;
            }
        }

        /* all chunks present? verify whole-JPEG CRC, then commit */
        if (CAM_IMG_Data.AsmRecvCount == CAM_IMG_Data.AsmChunkCnt)
        {
            uint16_t crc = CAM_IMG_Device_Crc16(CAM_IMG_Data.AsmBuf, CAM_IMG_Data.AsmTotalLen);
            if (crc == CAM_IMG_Data.AsmExpCrc)
            {
                CAM_IMG_CommitImage(CAM_IMG_Data.AsmSeq, CAM_IMG_Data.AsmTotalLen);
            }
            else
            {
                CFE_EVS_SendEvent(CAM_IMG_FILE_ERR_EID, CFE_EVS_EventType_ERROR,
                                  "CAM_IMG: seq=%u CRC mismatch (got %04X exp %04X)",
                                  (unsigned int)CAM_IMG_Data.AsmSeq, (unsigned int)crc,
                                  (unsigned int)CAM_IMG_Data.AsmExpCrc);
                CAM_IMG_Data.HkTlm.Payload.DropCount++;
                CAM_IMG_Data.HkTlm.Payload.DeviceState |= 0x10u;
            }
            CAM_IMG_Data.AsmSeq = 0xFFFF; /* ready for next image */
        }
    }
}
