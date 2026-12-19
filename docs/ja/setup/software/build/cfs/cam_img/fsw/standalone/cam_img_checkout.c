/**
 * cam_img_checkout.c — standalone CAM_ESP image receiver (NO cFS), chunk protocol.
 *
 * Step "3a": receive chunk datagrams from the camera ESP using the SAME wire code
 * (cam_img_device.c), reassemble per IMG_SEQ, and write each completed JPEG to disk.
 * No-loss-tolerance (matches cam_img): an incomplete image is dropped when a new
 * IMG_SEQ starts.
 *
 * Build:
 *   cc -std=c99 -Wall -I../shared cam_img_checkout.c ../shared/cam_img_device.c -o cam_img_checkout
 * Usage:
 *   ./cam_img_checkout [local_img_port] [out_dir]   (e.g. ./cam_img_checkout 8512 /tmp)
 * Writes /tmp/cam_rx_<seq>.jpg per completed image. Stop cFS first if it binds 8512.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#include "cam_img_device.h"

#define ASM_MAX 65536

int main(int argc, char **argv)
{
    uint16_t     img_port = 8512;
    const char  *out_dir  = "/tmp";
    int          s;
    struct sockaddr_in local;
    static uint8_t rx[2048];
    static uint8_t asmbuf[ASM_MAX];

    int      asm_active = 0;
    uint16_t asm_seq = 0, asm_cnt = 0, asm_crc = 0;
    uint32_t asm_total = 0, asm_recv_mask = 0, asm_recv_count = 0;

    if (argc >= 2) img_port = (uint16_t)atoi(argv[1]);
    if (argc >= 3) out_dir = argv[2];

    s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) { perror("socket"); return 1; }
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons(img_port);
    if (bind(s, (struct sockaddr *)&local, sizeof(local)) < 0) { perror("bind"); return 1; }

    printf("CAM_ESP image monitor (chunked): UDP %u -> %s/cam_rx_<seq>.jpg (Ctrl-C to stop)\n", img_port, out_dir);

    for (;;)
    {
        struct sockaddr_in     from;
        socklen_t              fromlen = sizeof(from);
        ssize_t                r = recvfrom(s, rx, sizeof(rx), 0, (struct sockaddr *)&from, &fromlen);
        CAM_IMG_Device_Chunk_t ck;
        uint32_t               off;

        if (r < 0) { perror("recvfrom"); break; }
        if (!CAM_IMG_Device_ParseChunk(rx, (size_t)r, &ck)) { printf("drop: bad chunk (%ld bytes)\n", (long)r); continue; }

        if (!asm_active || ck.ImgSeq != asm_seq)
        {
            if (asm_active) printf("drop: seq %u incomplete (%u/%u)\n", asm_seq, asm_recv_count, asm_cnt);
            if (ck.TotalLen == 0 || ck.TotalLen > ASM_MAX || ck.ChunkCnt > 32) { printf("drop: bad geometry\n"); asm_active = 0; continue; }
            asm_active = 1; asm_seq = ck.ImgSeq; asm_total = ck.TotalLen; asm_cnt = ck.ChunkCnt;
            asm_crc = ck.Crc; asm_recv_mask = 0; asm_recv_count = 0;
        }

        off = (uint32_t)ck.ChunkIdx * (uint32_t)CAM_IMG_DEVICE_CHUNK_PAYLOAD;
        if (off + ck.PayloadLen > asm_total) { printf("drop: geometry overflow\n"); asm_active = 0; continue; }
        memcpy(asmbuf + off, ck.Payload, ck.PayloadLen);
        if ((asm_recv_mask & (1u << ck.ChunkIdx)) == 0) { asm_recv_mask |= (1u << ck.ChunkIdx); asm_recv_count++; }

        if (asm_recv_count == asm_cnt)
        {
            uint16_t crc = CAM_IMG_Device_Crc16(asmbuf, asm_total);
            if (crc == asm_crc)
            {
                char path[512]; FILE *fp;
                snprintf(path, sizeof(path), "%s/cam_rx_%u.jpg", out_dir, asm_seq);
                fp = fopen(path, "wb");
                if (fp) { fwrite(asmbuf, 1, asm_total, fp); fclose(fp);
                    printf("RX from %s  seq=%u  jpeg=%u bytes  chunks=%u  -> %s\n",
                           inet_ntoa(from.sin_addr), asm_seq, asm_total, asm_cnt, path); }
                else perror("fopen");
            }
            else printf("drop: seq %u CRC mismatch (got %04X exp %04X)\n", asm_seq, crc, asm_crc);
            asm_active = 0;
        }
    }
    close(s);
    return 0;
}
