/**
 * cam_checkout.c — standalone CAM_ESP IMU monitor (NO cFS).
 *
 * Receive IMU frames from the camera ESP over raw UDP using
 * the SAME wire-protocol code (cam_device.c) that the cFS app runs at step 2b.
 * If 2a shows valid frames, the framing/CRC that 2b depends on is already proven.
 *
 * Build:
 *   cc -std=c99 -Wall -I../shared cam_checkout.c ../shared/cam_device.c -o cam_checkout
 * Usage:
 *   ./cam_checkout [local_tlm_port]
 *   e.g. ./cam_checkout 8511
 * Run this on the host the ESP targets (cFS host, 192.168.50.10). Stop cFS first
 * if it is already bound to the same port.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#include "cam_device.h"

int main(int argc, char **argv)
{
    uint16_t tlm_port = 8511;

    int                s;
    struct sockaddr_in local;

    if (argc >= 2)
        tlm_port = (uint16_t)atoi(argv[1]);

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

    printf("CAM_ESP IMU monitor: listening on UDP port %u (Ctrl-C to stop)\n", tlm_port);

    for (;;)
    {
        uint8_t             rx[64];
        struct sockaddr_in  from;
        socklen_t           fromlen = sizeof(from);
        ssize_t             r = recvfrom(s, rx, sizeof(rx), 0, (struct sockaddr *)&from, &fromlen);
        CAM_Device_ImuTlm_t t;
        ssize_t             k;

        if (r < 0)
        {
            perror("recvfrom");
            break;
        }
        if (CAM_Device_ParseImuTlm(rx, (size_t)r, &t))
        {
            printf("RX from %s  seq=%u  acc[mg]=(%d,%d,%d)  gyr[0.1dps]=(%d,%d,%d)  temp=%d  state=0x%02X\n",
                   inet_ntoa(from.sin_addr), t.Seq, t.AccelX, t.AccelY, t.AccelZ, t.GyroX, t.GyroY, t.GyroZ,
                   t.Temp, t.State);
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
