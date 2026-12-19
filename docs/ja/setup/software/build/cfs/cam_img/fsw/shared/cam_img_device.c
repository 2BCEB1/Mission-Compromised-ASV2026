#include "cam_img_device.h"

uint16_t CAM_IMG_Device_Crc16(const uint8_t *data, size_t len)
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

bool CAM_IMG_Device_ParseChunk(const uint8_t *buf, size_t len, CAM_IMG_Device_Chunk_t *out)
{
    if (buf == NULL || out == NULL || len < (size_t)CAM_IMG_DEVICE_HDR_LEN)
    {
        return false;
    }
    if (buf[0] != CAM_IMG_DEVICE_MAGIC0 || buf[1] != CAM_IMG_DEVICE_MAGIC1)
    {
        return false;
    }

    out->ImgSeq   = (uint16_t)(((uint16_t)buf[2] << 8) | buf[3]);
    out->TotalLen = ((uint32_t)buf[4] << 24) | ((uint32_t)buf[5] << 16) | ((uint32_t)buf[6] << 8) | (uint32_t)buf[7];
    out->ChunkIdx = (uint16_t)(((uint16_t)buf[8] << 8) | buf[9]);
    out->ChunkCnt = (uint16_t)(((uint16_t)buf[10] << 8) | buf[11]);
    out->Crc      = (uint16_t)(((uint16_t)buf[12] << 8) | buf[13]);

    if (out->ChunkCnt == 0 || out->ChunkCnt > CAM_IMG_DEVICE_MAX_CHUNKS)
    {
        return false;
    }
    if (out->ChunkIdx >= out->ChunkCnt)
    {
        return false;
    }

    out->Payload    = buf + CAM_IMG_DEVICE_HDR_LEN;
    out->PayloadLen = (uint32_t)(len - CAM_IMG_DEVICE_HDR_LEN);

    /* a full-size chunk carries CHUNK_PAYLOAD; only the last may be shorter */
    if (out->PayloadLen == 0 || out->PayloadLen > CAM_IMG_DEVICE_CHUNK_PAYLOAD)
    {
        return false;
    }
    return true;
}
