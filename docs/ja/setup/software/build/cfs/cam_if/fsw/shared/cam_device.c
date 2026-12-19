#include "cam_device.h"

uint16_t CAM_Device_Crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFu;
    size_t   i;
    int      b;

    for (i = 0; i < len; i++)
    {
        crc ^= (uint16_t)data[i] << 8;
        for (b = 0; b < 8; b++)
        {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

bool CAM_Device_ParseImuTlm(const uint8_t *buf, size_t len, CAM_Device_ImuTlm_t *out)
{
    uint16_t rx_crc;

    if (buf == NULL || out == NULL || len < CAM_DEVICE_IMU_FRAME_LEN)
    {
        return false;
    }
    if (buf[0] != CAM_DEVICE_SYNC0 || buf[1] != CAM_DEVICE_SYNC1)
    {
        return false;
    }

    /* CRC covers bytes 0..19; the 2 CRC bytes are at 20,21 (big-endian). */
    rx_crc = (uint16_t)(((uint16_t)buf[20] << 8) | buf[21]);
    if (rx_crc != CAM_Device_Crc16(buf, 20))
    {
        return false;
    }

    out->Seq    = (uint16_t)(((uint16_t)buf[2] << 8) | buf[3]);
    out->AccelX = (int16_t)(((uint16_t)buf[4] << 8) | buf[5]);
    out->AccelY = (int16_t)(((uint16_t)buf[6] << 8) | buf[7]);
    out->AccelZ = (int16_t)(((uint16_t)buf[8] << 8) | buf[9]);
    out->GyroX  = (int16_t)(((uint16_t)buf[10] << 8) | buf[11]);
    out->GyroY  = (int16_t)(((uint16_t)buf[12] << 8) | buf[13]);
    out->GyroZ  = (int16_t)(((uint16_t)buf[14] << 8) | buf[15]);
    out->Temp   = (int16_t)(((uint16_t)buf[16] << 8) | buf[17]);
    out->State  = buf[18];
    return true;
}
