/* CAM_IMG Platform (internal) configuration. */
#ifndef CAM_IMG_INTERNAL_CFG_H
#define CAM_IMG_INTERNAL_CFG_H

#include "cam_img_internal_cfg_values.h"

#define CAM_IMG_PLATFORM_PIPE_DEPTH         CAM_IMG_PLATFORM_CFGVAL(PIPE_DEPTH)
#define DEFAULT_CAM_IMG_PLATFORM_PIPE_DEPTH 16

#define CAM_IMG_PLATFORM_PIPE_NAME         CAM_IMG_PLATFORM_CFGVAL(PIPE_NAME)
#define DEFAULT_CAM_IMG_PLATFORM_PIPE_NAME "CAM_IMG_CMD_PIPE"

/* ---- CAM_ESP image UDP link (deployment specific) ----
 * Receive-only: CAM_IMG binds this local port; the ESP hard-codes this host
 * (192.168.50.16) : CAM_IMG_LOCAL_IMG_PORT as its image TX target.
 * NOTE: was documented as .10 here, but the actual CAM_ESP firmware
 * (cam_esp/XIAO_ESP32S3_CAM_IMU_udp.ino: CFS_IP(192,168,50,16))
 * targets .16 — same as cam_if. The .10 was a stale pre-move address.
 * Separate port from cam_if's IMU link (8511). */
#define CAM_IMG_LOCAL_IMG_PORT 8512

/* ---- CAM_ESP command / status link ----
 * CAM_IMG drives the camera: it sends 8-byte command frames to the ESP and
 * receives 14-byte status frames back.
 *
 * The status port is deliberately NOT the image port. cam_img counts any
 * datagram it cannot parse as an image chunk into DropCount and raises the
 * device-error bit in HK, so status frames arriving on 8512 would show up on the
 * ground as a stream of dropped frames.
 *
 * The ESP address is learned from the source of the incoming image/status
 * datagrams; this is only the value used before the first one arrives. */
#define CAM_IMG_ESP_DEFAULT_IP "192.168.50.17"
#define CAM_IMG_ESP_CMD_PORT   8513 /* ESP listens here */
#define CAM_IMG_LOCAL_STAT_PORT 8514 /* CAM_IMG binds this for ESP status */

/* Autonomous imaging cadence, owned here rather than on the ESP so the ground
 * can change it. 120 s with ROT_IF_HK_PERIOD_CYCLES=40 puts the 9600-baud
 * downlink at ~66% occupancy; the previous 30 s cadence ran it at 128% of
 * capacity and permanently backed up the housekeeping queue
 * (実機測定). */
#define CAM_IMG_DEFAULT_INTERVAL_SEC 120

/* The pointing angle is pushed to the ESP once per clock second. Loop-iteration
 * counting was wrong here: CFE_SB_ReceiveBuffer returns as soon as a message
 * arrives, so the runloop does not tick at 1/CAM_IMG_SB_TIMEOUT_MS. The cadence
 * is taken from CFE_TIME_GetTime() instead. This traffic never leaves
 * spacecraft-net, so it costs no downlink. */

/* One QVGA JPEG is reassembled from CHUNK datagrams (each <= ~1414 B). RxBuf holds
 * ONE chunk datagram; AsmBuf (CAM_IMG_MAX_FRAME) holds the reassembled JPEG.
 * Larger images: raise CAM_IMG_MAX_FRAME (<= 32 chunks * CHUNK_PAYLOAD). */
#define CAM_IMG_MAX_DGRAM 2048
#define CAM_IMG_MAX_FRAME 32768

/* ---- on-board file staging + CFDP (cf) trigger ----
 * /cf maps to ./cf on the native PSP (i.e. exe/cpu1/cf). CAM_IMG creates
 * CAM_IMG_IMG_DIR at init and writes each JPEG to CAM_IMG_IMG_PATH, then issues
 * CF_TxFileCmd (class 1) to cf. dst is the object name that lands in the Yamcs
 * cfdpDown bucket (kept constant so the .opi Image widget always shows latest). */
#define CAM_IMG_IMG_DIR      "/cf/cam"
#define CAM_IMG_IMG_PATH     "/cf/cam/cam.jpg"
#define CAM_IMG_DST_FILENAME "cam.jpg"
#define CAM_IMG_CF_DEST_ENTITY 23 /* ground (Yamcs) CFDP entity id (matches cf table dest) */
#define CAM_IMG_CF_CHANNEL     0  /* cf channel 0 -> CF_CH0_TX_MID 0x08C2 (APID 194) */

/* ---- runloop ---- */
#define CAM_IMG_SB_TIMEOUT_MS    100
/* Plan A downlink budget: HK slowed 1 Hz -> ~0.1 Hz so image+HK fits the 9600-baud link. */
#define CAM_IMG_HK_PERIOD_CYCLES 100 /* ~0.1 Hz self HK (was 10 = ~1 Hz) */

#endif
