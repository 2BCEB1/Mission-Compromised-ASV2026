/**
 * cam_img_device.h — CAM_ESP image-over-UDP CHUNK protocol (pure C).
 *
 * A QVGA JPEG (~3 KB) exceeds what the ESP WiFiUDP emits in a single datagram
 * (it splits at ~1460 B), so the ESP sends the JPEG as a sequence of chunk
 * datagrams and cam_img reassembles them per image. Each chunk is ONE datagram:
 *
 *   MAGIC(2)=C5 1D | IMG_SEQ(2) | TOTAL_LEN(4) | CHUNK_IDX(2) | CHUNK_CNT(2) | CRC16(2) | payload
 *   (all multi-byte fields big-endian; header = 14 bytes; payload <= CHUNK_PAYLOAD)
 *
 * CRC16 is CRC-16/CCITT-FALSE over the WHOLE reassembled JPEG (identical in every
 * chunk of an image); cam_img verifies it after all chunks arrive. Chunk N's bytes
 * belong at offset N*CHUNK_PAYLOAD in the JPEG (ESP and cam_img share CHUNK_PAYLOAD).
 *
 * No-loss-tolerance policy (current): if a chunk is missing when the next IMG_SEQ
 * begins, the partial image is dropped. IMG_SEQ + a per-image received bitmap are
 * kept so retransmit/NAK can be added later (command-triggered capture).
 */
#ifndef CAM_IMG_DEVICE_H
#define CAM_IMG_DEVICE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define CAM_IMG_DEVICE_MAGIC0   0xC5u
#define CAM_IMG_DEVICE_MAGIC1   0x1Du
#define CAM_IMG_DEVICE_HDR_LEN  14
#define CAM_IMG_DEVICE_CHUNK_PAYLOAD 1400 /* MUST match the ESP; 14+1400 < 1460 = one datagram */
#define CAM_IMG_DEVICE_MAX_CHUNKS    32   /* received bitmap is a uint32 -> <=32 chunks */

typedef struct
{
    uint16_t       ImgSeq;
    uint32_t       TotalLen;   /**< full JPEG length */
    uint16_t       ChunkIdx;   /**< 0-based */
    uint16_t       ChunkCnt;   /**< total chunks for this image */
    uint16_t       Crc;        /**< CRC-16/CCITT-FALSE of the whole JPEG */
    const uint8_t *Payload;    /**< into caller's buffer (buf + HDR_LEN) */
    uint32_t       PayloadLen; /**< bytes of this chunk's slice */
} CAM_IMG_Device_Chunk_t;

/** CRC-16/CCITT-FALSE over data[0..len-1]. */
uint16_t CAM_IMG_Device_Crc16(const uint8_t *data, size_t len);

/** Validate + parse one chunk datagram header. Checks magic, length, and basic
 *  field consistency (ChunkIdx < ChunkCnt <= MAX_CHUNKS). Does NOT verify the
 *  whole-JPEG CRC (the app does that after reassembly). Returns false if invalid. */
bool CAM_IMG_Device_ParseChunk(const uint8_t *buf, size_t len, CAM_IMG_Device_Chunk_t *out);

#endif /* CAM_IMG_DEVICE_H */
