/**
 * cam_device.h — CAM_ESP (XIAO ESP32-S3 Sense: BMI088 IMU) wire protocol.
 *
 * Pure C (stdint only): NO cFS, NO OSAL, NO POSIX. Shared by the cFS app
 * (OSAL sockets) and the standalone checkout (POSIX sockets) so that the
 * exact framing/CRC tested at step 2a is the code that runs at step 2b.
 *
 * This layer parses the ESP->cFS IMU frame. The command path is implemented
 * in cam_if.c and mirrors the CAM_ESP command frame.
 *
 * Frame layout is fixed-length big-endian (see cam_esp/README.md).
 *   IMU telemetry (ESP->cFS, 22B):
 *     SYNC(2) SEQ(2) AX(2) AY(2) AZ(2) GX(2) GY(2) GZ(2) TEMP(2) STATE(1) RSV(1) CRC16(2)
 *   AX/AY/AZ  : int16 milli-g (mg)          — same values as camera ESP /imu ax/ay/az
 *   GX/GY/GZ  : int16 deci-deg/s (0.1 deg/s) — /imu gx/gy/gz (dps) x10, preserves 1 decimal
 *   TEMP      : int16 degC                   — /imu temp (BMI088 getTemperature())
 * CRC-16/CCITT-FALSE: init 0xFFFF, poly 0x1021, no reflection (matches ESP fw
 * and ROT_IF's rot_device.c, so both device links share one CRC implementation).
 */
#ifndef CAM_DEVICE_H
#define CAM_DEVICE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define CAM_DEVICE_SYNC0         0xAAu
#define CAM_DEVICE_SYNC1         0x55u
#define CAM_DEVICE_IMU_FRAME_LEN 22

/* ESP STATE bitfield */
#define CAM_DEVICE_STATE_IMU_OK 0x01u
#define CAM_DEVICE_STATE_ERROR  0x10u

typedef struct
{
    uint16_t Seq;    /**< per-frame counter from the ESP (liveness / loss detect) */
    int16_t  AccelX; /**< mg */
    int16_t  AccelY;
    int16_t  AccelZ;
    int16_t  GyroX; /**< 0.1 deg/s */
    int16_t  GyroY;
    int16_t  GyroZ;
    int16_t  Temp;  /**< degC */
    uint8_t  State;
} CAM_Device_ImuTlm_t;

/** CRC-16/CCITT-FALSE over data[0..len-1]. */
uint16_t CAM_Device_Crc16(const uint8_t *data, size_t len);

/** Validate + parse a 22-byte IMU telemetry frame (SYNC + length + CRC).
 *  All multi-byte fields are big-endian on the wire.
 *  Returns true on a good frame (out populated), false otherwise. */
bool CAM_Device_ParseImuTlm(const uint8_t *buf, size_t len, CAM_Device_ImuTlm_t *out);

#endif /* CAM_DEVICE_H */
