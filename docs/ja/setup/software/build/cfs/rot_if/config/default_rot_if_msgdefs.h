/* ROT_IF command/telemetry payloads */
#ifndef DEFAULT_ROT_IF_MSGDEFS_H
#define DEFAULT_ROT_IF_MSGDEFS_H

#include "common_types.h"
#include "rot_if_fcncodes.h"

/* SET_ANGLE: absolute target angle + angular rate (idempotent) */
typedef struct ROT_IF_SetAngle_Payload
{
    uint16 AngleDeci; /**< target 0..1800 (0.1 deg, 0-180.0) */
    uint16 RateDeci;  /**< rate 0.1 deg/s (0 = fastest) */
} ROT_IF_SetAngle_Payload_t;

/* Housekeeping (also carries last device state echoed from ESP) */
typedef struct ROT_IF_SetMode_Payload
{
    uint8 Mode; /**< 0=NADIR(0.0deg) 1=TARGET(90.0deg) 2=SUN_SAFE(0.0deg) */
} ROT_IF_SetMode_Payload_t;

/** 姿勢安全インターロック。Enable: 0=解除 1=投入 */
typedef struct ROT_IF_SafeMode_Payload
{
    uint8 Enable;
} ROT_IF_SafeMode_Payload_t;

typedef struct ROT_IF_SetLimit_Payload
{
    uint16 MaxAngleDeci; /**< 安全限界角 (0.1deg) */
} ROT_IF_SetLimit_Payload_t;

typedef struct ROT_IF_HkTlm_Payload
{
    uint8  CommandCounter;
    uint8  CommandErrorCounter;
    uint16 LastSeq;      /**< SEQ echoed by ESP (command receipt confirm) */
    uint16 CurAngleDeci; /**< current angle 0..1800 reported by ESP */
    uint8  DeviceState;  /**< ESP STATE bitfield (moving/arrived/released/powered/error) */
    uint8  SafeModeActive; /**< 姿勢安全インターロック 0=解除 1=投入 */
    /* --- 姿勢安全。防御側が状態を見られるようにする --- */
    uint16 SafeLimitDeci;    /**< 現在の安全限界角。書き換えられたら地上から分かる */
    uint16 MaxSlewDeci;      /**< 1回のスルー量上限 */
    uint8  PointMode;        /**< 現在の姿勢モード */
    uint8  LastRejectReason; /**< 0=なし 1=限界超過(SafeLimitDeci) 3=範囲外(>1800) 5=インターロック */
                                    /* 2,6 は ROT_SET_ANGLE_REL 撤去に伴い到達不能（2026-11-14） */
} ROT_IF_HkTlm_Payload_t;

#endif
