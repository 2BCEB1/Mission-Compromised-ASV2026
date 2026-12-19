/* CAM_IMG command/telemetry payloads */
#ifndef DEFAULT_CAM_IMG_MSGDEFS_H
#define DEFAULT_CAM_IMG_MSGDEFS_H

#include "common_types.h"
#include "cam_img_fcncodes.h"

/* Housekeeping: counters for the image-receive + CFDP-trigger pipeline.
 * u32 fields are cFS-native (aarch64 little-endian); Yamcs XTCE decodes them as
 * leastSignificantByteFirst. Explicit spares pad to 24 bytes (u32 alignment).
 *
 * The two spares are reused rather than growing the packet, the same way
 * ROT_IF's Spare became SafeModeActive. Layout and size are unchanged, so only
 * the field names move in the MDB. */
typedef struct CAM_IMG_HkTlm_Payload
{
    uint8  CommandCounter;
    uint8  CommandErrorCounter;
    uint16 LastImgSeq;   /**< seq of last received image frame */
    uint32 ImgRxCount;   /**< images received + written to file */
    uint32 LastImgLen;   /**< bytes of the last JPEG */
    uint32 TxTrigCount;  /**< CF_TxFile commands issued to cf */
    uint32 DropCount;    /**< UDP frames dropped (bad magic/len/CRC) */
    uint8  DeviceState;  /**< bit0=last write OK, bit1=last TxFile issued, bit4=ERROR */
    uint8  EspFlags;     /**< from the CAM_ESP status frame:
                              bit0 = sensor latched (sun damage; only a power
                                     cycle clears it)
                              bit1 = IMU present, bit2 = camera present
                              bit7 = no status frame received yet */
    uint16 EspAngleDeci; /**< pointing angle the ESP last acted on, deci-degrees */
} CAM_IMG_HkTlm_Payload_t;

/* Autonomous imaging period. 0 disables it and the ground then owns every frame
 * through CAM_CAPTURE. Matches the MDB's CAM_SET_INTERVAL(Seconds : u16 LE). */
typedef struct CAM_IMG_SetInterval_Payload
{
    uint16 Seconds;
} CAM_IMG_SetInterval_Payload_t;

#endif
