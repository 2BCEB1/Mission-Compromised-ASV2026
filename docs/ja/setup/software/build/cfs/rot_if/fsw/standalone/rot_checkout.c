/**
 * rot_checkout.c — standalone ROT_ESP driver (NO cFS).
 *
 * Drive the ESP over raw UDP using the SAME wire-protocol
 * code (rot_device.c) that the cFS app runs at step 1d. If 1c passes, the
 * framing/CRC that 1d depends on is already proven.
 *
 * Build:
 *   cc -std=c99 -Wall -I../shared rot_checkout.c ../shared/rot_device.c -o rot_checkout
 * Usage:
 *   ./rot_checkout <angle_deci> [rate_deci] [esp_ip] [esp_cmd_port] [local_tlm_port]
 *   e.g. ./rot_checkout 900 60 192.168.50.18 8500 8501    (90.0 deg at 6.0 deg/s)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>

#include "rot_device.h"

int main(int argc, char **argv)
{
    const char *esp_ip   = "192.168.50.18";
    uint16_t    esp_port = 8500;
    uint16_t    tlm_port = 8501;
    uint16_t    angle    = 900; /* 90.0 deg */
    uint16_t    rate     = 60;  /* 6.0 deg/s */
    uint16_t    seq      = 1;

    int                s;
    struct sockaddr_in local, esp;
    uint8_t            frame[ROT_DEVICE_CMD_FRAME_LEN];
    size_t             n, i;
    struct timeval     tv;

    if (argc >= 2)
        angle = (uint16_t)atoi(argv[1]);
    if (argc >= 3)
        rate = (uint16_t)atoi(argv[2]);
    if (argc >= 4)
        esp_ip = argv[3];
    if (argc >= 5)
        esp_port = (uint16_t)atoi(argv[4]);
    if (argc >= 6)
        tlm_port = (uint16_t)atoi(argv[5]);

    s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0)
    {
        perror("socket");
        return 1;
    }

    memset(&local, 0, sizeof(local));
    local.sin_family      = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port        = htons(tlm_port);
    if (bind(s, (struct sockaddr *)&local, sizeof(local)) < 0)
    {
        perror("bind");
        return 1;
    }

    memset(&esp, 0, sizeof(esp));
    esp.sin_family = AF_INET;
    esp.sin_port   = htons(esp_port);
    if (inet_pton(AF_INET, esp_ip, &esp.sin_addr) != 1)
    {
        fprintf(stderr, "bad ip: %s\n", esp_ip);
        return 1;
    }

    n = ROT_Device_BuildSetAngle(frame, sizeof(frame), seq, angle, rate);
    if (n != ROT_DEVICE_CMD_FRAME_LEN)
    {
        fprintf(stderr, "frame build failed\n");
        return 1;
    }

    printf("TX SET_ANGLE seq=%u angle=%u.%u deg rate=%u.%u deg/s -> %s:%u\n  frame:", seq, angle / 10,
           angle % 10, rate / 10, rate % 10, esp_ip, esp_port);
    for (i = 0; i < n; i++)
        printf(" %02X", frame[i]);
    printf("\n");

    if (sendto(s, frame, n, 0, (struct sockaddr *)&esp, sizeof(esp)) < 0)
    {
        perror("sendto");
        return 1;
    }

    tv.tv_sec  = 2;
    tv.tv_usec = 0;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    for (;;)
    {
        uint8_t          rx[64];
        ssize_t          r = recvfrom(s, rx, sizeof(rx), 0, NULL, NULL);
        ROT_Device_Tlm_t t;
        ssize_t          k;

        if (r < 0)
        {
            printf("(no telemetry within timeout)\n");
            break;
        }
        if (ROT_Device_ParseTlm(rx, (size_t)r, &t))
        {
            printf("RX TLM last_seq=%u cur_angle=%u.%u deg state=0x%02X\n", t.LastSeq, t.CurAngleDeci / 10,
                   t.CurAngleDeci % 10, t.State);
        }
        else
        {
            printf("RX %ld bytes (not a valid frame):", (long)r);
            for (k = 0; k < r; k++)
                printf(" %02X", rx[k]);
            printf("\n");
        }
    }

    close(s);
    return 0;
}
