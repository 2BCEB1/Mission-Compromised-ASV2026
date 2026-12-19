#include "rot_device.h"

uint16_t ROT_Device_Crc16(const uint8_t *data, size_t len)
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

size_t ROT_Device_BuildSetAngle(uint8_t *buf, size_t buflen, uint16_t seq, uint16_t angle_deci,
                                uint16_t rate_deci)
{
    uint16_t crc;

    if (buf == NULL || buflen < ROT_DEVICE_CMD_FRAME_LEN)
    {
        return 0;
    }
    if (angle_deci > ROT_DEVICE_ANGLE_MAX_DECI)
    {
        angle_deci = ROT_DEVICE_ANGLE_MAX_DECI;
    }

    buf[0] = ROT_DEVICE_SYNC0;
    buf[1] = ROT_DEVICE_SYNC1;
    buf[2] = (uint8_t)(seq >> 8);
    buf[3] = (uint8_t)(seq & 0xFF);
    buf[4] = ROT_DEVICE_CMD_SET_ANGLE;
    buf[5] = (uint8_t)(angle_deci >> 8);
    buf[6] = (uint8_t)(angle_deci & 0xFF);
    buf[7] = (uint8_t)(rate_deci >> 8);
    buf[8] = (uint8_t)(rate_deci & 0xFF);
    buf[9] = 0x00;

    crc     = ROT_Device_Crc16(buf, 10);
    buf[10] = (uint8_t)(crc >> 8);
    buf[11] = (uint8_t)(crc & 0xFF);

    return ROT_DEVICE_CMD_FRAME_LEN;
}

bool ROT_Device_ParseTlm(const uint8_t *buf, size_t len, ROT_Device_Tlm_t *out)
{
    uint16_t rx_crc;

    if (buf == NULL || out == NULL || len < ROT_DEVICE_TLM_FRAME_LEN)
    {
        return false;
    }
    if (buf[0] != ROT_DEVICE_SYNC0 || buf[1] != ROT_DEVICE_SYNC1)
    {
        return false;
    }

    rx_crc = (uint16_t)(((uint16_t)buf[8] << 8) | buf[9]);
    if (rx_crc != ROT_Device_Crc16(buf, 8))
    {
        return false;
    }

    out->LastSeq      = (uint16_t)(((uint16_t)buf[2] << 8) | buf[3]);
    out->CurAngleDeci = (uint16_t)(((uint16_t)buf[4] << 8) | buf[5]);
    out->State        = buf[6];
    return true;
}
