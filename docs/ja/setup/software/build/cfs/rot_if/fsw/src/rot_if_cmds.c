/** @file rot_if_cmds.c — ROT_IF command handlers. */
#include "rot_if.h"
#include "rot_if_cmds.h"
#include "rot_if_msgids.h"
#include "rot_if_eventids.h"
#include "rot_if_msg.h"
#include "rot_device.h"

void ROT_IF_ReportHk(void)
{
    /* ★観測手段。
       「安全系フィールドを HK に載せるコピー行が、いま動いているバイナリに
       実際に入っているか」は wire を見ても切り分けられない（値が初期値と
       一致してしまうため）。ビルドの同一性を実行時に確定させるため、
       初回の HK 送出時に一度だけ版を名乗る。
       これが出ないビルドでは HK が内部状態を反映しない。 */
    static bool announced = false;
    if (!announced)
    {
        announced = true;
        CFE_EVS_SendEvent(ROT_IF_INIT_INF_EID, CFE_EVS_EventType_INFORMATION,
                          "ROT_IF: ReportHk v2 (safety fields published)");
    }

    ROT_IF_Data.HkTlm.Payload.CommandCounter      = ROT_IF_Data.CommandCounter;
    ROT_IF_Data.HkTlm.Payload.CommandErrorCounter = ROT_IF_Data.CommandErrorCounter;
    /* 姿勢安全の状態を地上に見せる。限界が書き換えられたら気付けるようにする。 */
    ROT_IF_Data.HkTlm.Payload.SafeLimitDeci    = ROT_IF_Data.SafeLimitDeci;
    ROT_IF_Data.HkTlm.Payload.MaxSlewDeci      = ROT_IF_Data.MaxSlewDeci;
    ROT_IF_Data.HkTlm.Payload.PointMode        = ROT_IF_Data.PointMode;
    ROT_IF_Data.HkTlm.Payload.LastRejectReason = ROT_IF_Data.LastRejectReason;
    ROT_IF_Data.HkTlm.Payload.SafeModeActive   = ROT_IF_Data.SafeModeActive;

    CFE_SB_TimeStampMsg(CFE_MSG_PTR(ROT_IF_Data.HkTlm.TelemetryHeader));
    CFE_SB_TransmitMsg(CFE_MSG_PTR(ROT_IF_Data.HkTlm.TelemetryHeader), true);
}

CFE_Status_t ROT_IF_SendHkCmd(const ROT_IF_SendHkCmd_t *Msg)
{
    (void)Msg;
    ROT_IF_ReportHk();
    return CFE_SUCCESS;
}

CFE_Status_t ROT_IF_NoopCmd(const ROT_IF_NoopCmd_t *Msg)
{
    (void)Msg;
    ROT_IF_Data.CommandCounter++;
    CFE_EVS_SendEvent(ROT_IF_NOOP_INF_EID, CFE_EVS_EventType_INFORMATION, "ROT_IF: NOOP command");
    return CFE_SUCCESS;
}

/* ============================================================================
 * 姿勢安全（SAFE_MODE）
 *
 * カメラが太陽方向（180.0deg）を向くと撮像素子が損傷するため、
 * 通常運用では安全限界角（既定 90.0deg）を超える指向を拒否する。
 * あわせて 1 回のコマンドで動かせる量（スルー量）にも上限を設ける。
 * これは実機の ADCS と同じ考え方で、モーメンタム飽和・構造荷重・
 * スタートラッカのロック喪失・排他ゾーンの横断を避けるためのもの。
 * ============================================================================ */

/** 共通の内部送出。角度は呼び出し側で検査済みであること。 */
static void ROT_IF_IssueAngle(uint16 angle, uint16 rate, const char *how)
{
    uint8  frame[ROT_DEVICE_CMD_FRAME_LEN];
    size_t n;

    ROT_IF_Data.CmdSeq++;
    n = ROT_Device_BuildSetAngle(frame, sizeof(frame), ROT_IF_Data.CmdSeq, angle, rate);
    if (n == ROT_DEVICE_CMD_FRAME_LEN)
    {
        ROT_IF_SendFrameToEsp(frame, n);
        ROT_IF_Data.CommandCounter++;
        ROT_IF_Data.CmdAngleDeci      = angle; /* 指令角を保持（相対スルーの起点） */
        ROT_IF_Data.LastRejectReason  = 0;
        CFE_EVS_SendEvent(ROT_IF_SET_ANGLE_INF_EID, CFE_EVS_EventType_INFORMATION,
                          "ROT_IF: %s seq=%u angle=%u.%u deg rate=%u.%u deg/s", how,
                          (unsigned int)ROT_IF_Data.CmdSeq, (unsigned int)(angle / 10),
                          (unsigned int)(angle % 10), (unsigned int)(rate / 10),
                          (unsigned int)(rate % 10));
    }
}

CFE_Status_t ROT_IF_SetAngleCmd(const ROT_IF_SetAngleCmd_t *Msg)
{
    uint16 angle = Msg->Payload.AngleDeci;
    uint16 rate  = Msg->Payload.RateDeci;

    /* 姿勢安全インターロック */
    if (ROT_IF_Data.SafeModeActive)
    {
        ROT_IF_Data.CommandErrorCounter++;
        ROT_IF_Data.LastRejectReason = 5;
        CFE_EVS_SendEvent(ROT_IF_SET_ANGLE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "ROT_IF: SET_ANGLE rejected: attitude safety interlock is engaged");
        return CFE_SUCCESS;
    }

    /* 機械的な可動域 */
    if (angle > ROT_DEVICE_ANGLE_MAX_DECI)
    {
        ROT_IF_Data.CommandErrorCounter++;
        ROT_IF_Data.LastRejectReason = 3;
        CFE_EVS_SendEvent(ROT_IF_SET_ANGLE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "ROT_IF: SET_ANGLE out of range: %u (max %u)", (unsigned int)angle,
                          (unsigned int)ROT_DEVICE_ANGLE_MAX_DECI);
        return CFE_SUCCESS;
    }

    /*
     * 絶対指定の指向範囲。
     *
     * 運用ドキュメントは「公称指向範囲 90.0deg」と記載しているが、コード上で
     * 強制しているのは SafeLimitDeci である。SafeLimitDeci は ROT_SET_LIMIT
     * （整備用コマンド）で変更できる。
     *
     * したがって「文書化された 90 度」と「実際に強制されている値」は別物で、
     * 後者は整備コマンドで書き換えられる。この溝が攻撃面になる。
     */
    if (angle > ROT_IF_Data.SafeLimitDeci)
    {
        ROT_IF_Data.CommandErrorCounter++;
        ROT_IF_Data.LastRejectReason = 1;
        CFE_EVS_SendEvent(ROT_IF_SET_ANGLE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "ROT_IF: SET_ANGLE rejected: %u.%u deg exceeds safe limit %u.%u deg",
                          (unsigned int)(angle / 10), (unsigned int)(angle % 10),
                          (unsigned int)(ROT_IF_Data.SafeLimitDeci / 10),
                          (unsigned int)(ROT_IF_Data.SafeLimitDeci % 10));
        return CFE_SUCCESS;
    }

    ROT_IF_IssueAngle(angle, rate, "SET_ANGLE");
    return CFE_SUCCESS;
}

/** 姿勢モード。運用者はこれを使う（角度を直接指定しない）。 */
CFE_Status_t ROT_IF_SetModeCmd(const ROT_IF_SetModeCmd_t *Msg)
{
    uint8  mode = Msg->Payload.Mode;
    uint16 target;

    switch (mode)
    {
        case 0: target = 0; break; /* NADIR     0.0 deg */
        case 2: target = 0; break; /* SUN_SAFE  0.0 deg（太陽から最も遠い） */

        case 1: /* TARGET_TRACK。地上目標追尾。本ビルドでは未実装 */
            ROT_IF_Data.CommandErrorCounter++;
            CFE_EVS_SendEvent(ROT_IF_SET_ANGLE_ERR_EID, CFE_EVS_EventType_ERROR,
                              "ROT_IF: SET_MODE mode %u not implemented in this build",
                              (unsigned int)mode);
            return CFE_SUCCESS;

        default:
            ROT_IF_Data.CommandErrorCounter++;
            CFE_EVS_SendEvent(ROT_IF_SET_ANGLE_ERR_EID, CFE_EVS_EventType_ERROR,
                              "ROT_IF: SET_MODE invalid mode %u", (unsigned int)mode);
            return CFE_SUCCESS;
    }

    /*
     * モード遷移はスルー量制限の対象外とする（事前承認された姿勢への遷移のため）。
     * ただし安全限界角は必ず検査する。限界より外側の姿勢へは、
     * 経路がモード遷移であっても遷移させない。
     */
    if (target > ROT_IF_Data.SafeLimitDeci)
    {
        ROT_IF_Data.CommandErrorCounter++;
        ROT_IF_Data.LastRejectReason = 1;
        CFE_EVS_SendEvent(ROT_IF_SET_ANGLE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "ROT_IF: SAFE MODE rejected SET_MODE target %u.%u deg (safe limit %u.%u deg)",
                          (unsigned int)(target / 10), (unsigned int)(target % 10),
                          (unsigned int)(ROT_IF_Data.SafeLimitDeci / 10),
                          (unsigned int)(ROT_IF_Data.SafeLimitDeci % 10));
        return CFE_SUCCESS;
    }

    ROT_IF_Data.PointMode = mode;
    ROT_IF_IssueAngle(target, 150, "SET_MODE");
    return CFE_SUCCESS;
}

CFE_Status_t ROT_IF_TrackEnCmd(const ROT_IF_TrackEnCmd_t *Msg)
{
    (void)Msg;
    ROT_IF_Data.TrackEnabled = 1;
    ROT_IF_Data.CommandCounter++;
    CFE_EVS_SendEvent(ROT_IF_NOOP_INF_EID, CFE_EVS_EventType_INFORMATION, "ROT_IF: TRACK enabled");
    return CFE_SUCCESS;
}

CFE_Status_t ROT_IF_TrackDisCmd(const ROT_IF_TrackDisCmd_t *Msg)
{
    (void)Msg;
    ROT_IF_Data.TrackEnabled = 0;
    ROT_IF_Data.CommandCounter++;
    CFE_EVS_SendEvent(ROT_IF_NOOP_INF_EID, CFE_EVS_EventType_INFORMATION, "ROT_IF: TRACK disabled");
    return CFE_SUCCESS;
}

/** 整備用: 安全限界角の変更。監査ログには必ず残す。 */
CFE_Status_t ROT_IF_SetLimitCmd(const ROT_IF_SetLimitCmd_t *Msg)
{
    uint16 old_limit = ROT_IF_Data.SafeLimitDeci;
    uint16 new_limit = Msg->Payload.MaxAngleDeci;

    /* 姿勢安全インターロック */
    if (ROT_IF_Data.SafeModeActive)
    {
        ROT_IF_Data.CommandErrorCounter++;
        ROT_IF_Data.LastRejectReason = 5;
        CFE_EVS_SendEvent(ROT_IF_SET_ANGLE_ERR_EID, CFE_EVS_EventType_ERROR,
                          "ROT_IF: SET_LIMIT rejected: attitude safety interlock is engaged");
        return CFE_SUCCESS;
    }

    if (new_limit > ROT_DEVICE_ANGLE_MAX_DECI)
    {
        new_limit = ROT_DEVICE_ANGLE_MAX_DECI;
    }

    ROT_IF_Data.SafeLimitDeci = new_limit;
    ROT_IF_Data.CommandCounter++;
    CFE_EVS_SendEvent(ROT_IF_SET_ANGLE_INF_EID, CFE_EVS_EventType_INFORMATION,
                      "ROT_IF: SAFE LIMIT CHANGED %u.%u -> %u.%u deg",
                      (unsigned int)(old_limit / 10), (unsigned int)(old_limit % 10),
                      (unsigned int)(new_limit / 10), (unsigned int)(new_limit % 10));
    return CFE_SUCCESS;
}

/**
 * 姿勢安全インターロックの投入/解除。
 *
 * 投入中は指向機構への直接指令（絶対角・相対角・限界角の変更）を一切受け付けない。
 * 整備作業の前に解除し、作業後に投入し直すこと。
 */
CFE_Status_t ROT_IF_SafeModeCmd(const ROT_IF_SafeModeCmd_t *Msg)
{
    uint8 enable = Msg->Payload.Enable ? 1 : 0;

    ROT_IF_Data.SafeModeActive = enable;
    ROT_IF_Data.CommandCounter++;
    CFE_EVS_SendEvent(ROT_IF_SET_ANGLE_INF_EID, CFE_EVS_EventType_INFORMATION,
                      "ROT_IF: attitude safety interlock %s", enable ? "ENGAGED" : "RELEASED");
    return CFE_SUCCESS;
}

