/* CAM_IF command/telemetry payloads */
#ifndef DEFAULT_CAM_IF_MSGDEFS_H
#define DEFAULT_CAM_IF_MSGDEFS_H

#include "common_types.h"
#include "cam_if_fcncodes.h"

/* Housekeeping: carries the latest BMI088 sample echoed from the camera ESP.
 * All int16 fields are stored in cFS-native (aarch64 little-endian) order; the
 * matching Yamcs XTCE decodes them as leastSignificantByteFirst twosComplement.
 * Field layout is naturally aligned (no padding): payload is exactly 20 bytes. */
typedef struct CAM_IF_HkTlm_Payload
{
    uint8  CommandCounter;
    uint8  CommandErrorCounter;
    uint16 Seq;    /**< frame SEQ from camera ESP (liveness / loss detect) */
    int16  AccelX; /**< mg (same scale as camera ESP /imu ax) */
    int16  AccelY;
    int16  AccelZ;
    int16  GyroX; /**< 0.1 deg/s (deci-dps) */
    int16  GyroY;
    int16  GyroZ;
    int16  Temp;        /**< degC (BMI088 getTemperature()) */
    uint8  DeviceState; /**< bit0=IMU_OK, bit4=ERROR */
    uint8  Spare;
} CAM_IF_HkTlm_Payload_t;

/* CAM_SET_EXPOSURE(Mode : u8, Value : u16 LE) as defined in the MDB
 * (binaryValue 1893C00000050100 + Mode + one pad byte + Value). CAM_IF only
 * forwards it to CAM_ESP; the ESP refuses it once the sun latch has fired, so a
 * damaged sensor cannot be "repaired" from the ground. */
typedef struct CAM_IF_SetExposure_Payload
{
    uint8  Mode;   /**< 0 = auto (AEC/AGC on), 1 = manual */
    uint8  Spare;
    uint16 Value;  /**< manual exposure, clamped by the sensor driver */
} CAM_IF_SetExposure_Payload_t;

#endif
