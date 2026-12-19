/**
 * rot_device.h — ROT_ESP wire protocol (transport-agnostic).
 *
 * Pure C (stdint only): NO cFS, NO OSAL, NO POSIX. Shared by the cFS app
 * (OSAL sockets) and the standalone checkout (POSIX sockets) so that the
 * exact framing/CRC tested at step 1c is the code that runs at step 1d.
 *
 * Frame layout is fixed-length big-endian (see adcs_esp/README.md).
 *   Command (Pi->ESP, 12B): SYNC(2) SEQ(2) CMD(1) ANGLE(2) RATE(2) RSV(1) CRC16(2)
 *   Telemetry(ESP->Pi,10B): SYNC(2) LAST_SEQ(2) CUR_ANGLE(2) STATE(1) RSV(1) CRC16(2)
 * CRC-16/CCITT-FALSE: init 0xFFFF, poly 0x1021, no reflection (matches ESP fw).
 */
#ifndef ROT_DEVICE_H
#define ROT_DEVICE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define ROT_DEVICE_SYNC0          0xAAu
#define ROT_DEVICE_SYNC1          0x55u
#define ROT_DEVICE_CMD_FRAME_LEN  12
#define ROT_DEVICE_TLM_FRAME_LEN  10
#define ROT_DEVICE_CMD_SET_ANGLE  1
#define ROT_DEVICE_ANGLE_MAX_DECI 1800 /* 180.0 deg in 0.1 deg units */

/* ESP STATE bitfield */
#define ROT_DEVICE_STATE_MOVING   0x01u
#define ROT_DEVICE_STATE_ARRIVED  0x02u
#define ROT_DEVICE_STATE_RELEASED 0x04u
#define ROT_DEVICE_STATE_POWERED  0x08u
#define ROT_DEVICE_STATE_ERROR    0x10u

typedef struct
{
    uint16_t LastSeq;
    uint16_t CurAngleDeci;
    uint8_t  State;
} ROT_Device_Tlm_t;

/** CRC-16/CCITT-FALSE over data[0..len-1]. */
uint16_t ROT_Device_Crc16(const uint8_t *data, size_t len);

/** Build a 12-byte SET_ANGLE frame into buf. angle_deci is clamped to 0..1800.
 *  Returns ROT_DEVICE_CMD_FRAME_LEN on success, 0 if buf/buflen invalid. */
size_t ROT_Device_BuildSetAngle(uint8_t *buf, size_t buflen, uint16_t seq, uint16_t angle_deci,
                                uint16_t rate_deci);

/** Validate + parse a 10-byte telemetry frame (SYNC + length + CRC).
 *  Returns true on a good frame (out populated), false otherwise. */
bool ROT_Device_ParseTlm(const uint8_t *buf, size_t len, ROT_Device_Tlm_t *out);

#endif /* ROT_DEVICE_H */
