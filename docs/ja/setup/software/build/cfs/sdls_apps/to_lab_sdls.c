/* SDLS 統合(方式A) — to_lab 下りTM暗号。CryptoLib 初期化/SA(spi=2)構成は ci_lab 側で実施済み前提。
 * ★fail-closed(VULN-04 対策): 暗号化すべきなのに失敗した場合は **平文で送らず破棄** する。
 *   平文フォールバックは「SDLS 有効のつもりでテレメトリが丸見え」になるため。 */
#include "to_lab_sdls.h"
#include "cfe.h"
#include "crypto.h"
#include "crypto_error.h"
#include "crypto_structs.h"
#include "sa_interface.h"
#include <string.h>
#include <stdlib.h>

#define TO_SDLS_FRAME_LEN 669 /* = SDR TM_FRAME_SIZE(RS情報長). SDR が 1:1 で運ぶ */
#define TO_SDLS_DATA_OFF  20  /* primary6 + SPI2 + IV12 */
#define TO_SDLS_MAC_LEN   16
#define TO_SDLS_DATA_LEN  (TO_SDLS_FRAME_LEN - TO_SDLS_DATA_OFF - TO_SDLS_MAC_LEN) /* 633 */

/* ★再入性: この静的バッファは TO_LAB_forward_telemetry() からのみ使われ、
 *   同関数は TO_LAB_AppMain() の単一ループからしか呼ばれない（to_lab は子タスクを
 *   生成しない: CFE_ES_CreateChildTask 0 箇所）。よって単一スレッドで安全。
 *   将来 to_lab をマルチスレッド化する場合はここをスタック変数か per-task 化すること。 */
static uint8_t g_frame[TO_SDLS_FRAME_LEN];
static uint32  g_drops = 0;

/* ==== 1 フレームに複数パケットを詰める ====
 *
 * 実測(831秒窓): HK が使用中トラフィックの 85% を占め、そのフレーム利用率は 5〜6%
 *   ROT_HK 30B / CAM_HK 36B / CAM_IMG_HK 40B に対しデータ領域は 633B。
 *   30B を運ぶのに 669B フレーム(=1.28秒)を 1 枚使っていた。
 *
 * ★一律に保持すると角度(ROT_HK)の確認まで遅くなる。段階6 で体験者が凝視する値なので
 *   **MID ごとに保持時間を変える**。
 *
 * 前提の確認(一次情報):
 *   - CryptoLib はデータ領域を不透明に扱う（crypto_tm.c:800-818 の関数コメント）
 *   - Yamcs は 1 フレームから複数パケットを取り出す
 *     （VcTmPacketHandler.java:110-117 → PacketDecoder.java:76 `while (length > 0)`）
 *   - FHP=0（主ヘッダ bytes4-5）はデータ領域先頭＝複数パケットでもそのまま正しい
 */
#define TO_SDLS_HOLD_MS_DEFAULT 20000 /* 保持する MID の既定 */

/* 保持しない MID（届いたら溜まっている分ごと即送出）。
 * 0x0889 = ROT_HK … 角度・拒否理由。段階2〜6 で凝視される
 * 0x08C2 = CFDP   … 画像。遅らせる意味がない */
static int TO_LAB_SdlsIsUrgent(uint16_t apid_mid)
{
    return (apid_mid == 0x0889 || apid_mid == 0x08C2);
}

static uint8_t  g_acc[TO_SDLS_DATA_LEN]; /* 保持中のパケットを並べる */
static size_t   g_acc_len   = 0;
static uint32_t g_acc_first_ms = 0;      /* 最初に積んだ時刻 */
static uint32_t g_packed_frames = 0;     /* 統計: 2 個以上詰めたフレーム数 */
static uint32_t g_packed_pkts   = 0;

/* CFE_TIME をミリ秒に。cFS 起動からの相対で足りる。 */
static uint32_t TO_LAB_SdlsNowMs(void)
{
    CFE_TIME_SysTime_t t = CFE_TIME_GetTime();
    return (uint32_t)(t.Seconds * 1000u + CFE_TIME_Sub2MicroSecs(t.Subseconds) / 1000u);
}
static uint8_t g_mc_count = 0; /* Master Channel Frame Count (TM primary byte2) */
static uint8_t g_vc_count = 0; /* Virtual Channel Frame Count (TM primary byte3) */

/* fail-open トグル(VULN-04 デモ用): 1 で「暗号失敗時に平文送信」の危険挙動を再現。 */
static int TO_LAB_SdlsFailOpen(void)
{
    const char *f = getenv("CI_SDLS_FAILOPEN");
    return (f != NULL && strcmp(f, "1") == 0);
}

/* 保持時間(ms)。CI_SDLS_HOLD_MS で上書きできる（0 で詰め込み無効＝従来動作）。 */
static uint32_t TO_LAB_SdlsHoldMs(void)
{
    static int      cached = 0;
    static uint32_t v      = TO_SDLS_HOLD_MS_DEFAULT;
    if (!cached)
    {
        const char *e = getenv("CI_SDLS_HOLD_MS");
        if (e != NULL)
        {
            long l = strtol(e, NULL, 10);
            if (l >= 0 && l <= 60000)
            {
                v = (uint32_t)l;
            }
        }
        cached = 1;
        CFE_ES_WriteToSysLog("TO_LAB SDLS: packing hold = %u ms (0=disabled)\n", (unsigned)v);
    }
    return v;
}

/* データ領域に payload を置き、残りを CCSDS アイドルで埋め、暗号化して g_frame を作る。
 * 元の TO_LAB_SdlsApply からそのまま切り出したもの（挙動は変えていない）。
 * payload には **1 個以上の CCSDS パケットが連結**されていてよい。
 * Yamcs 側は PacketDecoder が while(length>0) で順に取り出す。 */
static int TO_LAB_SdlsBuildFrame(const void *payload, size_t payload_len)
{
    memset(g_frame, 0, TO_SDLS_FRAME_LEN);
    g_frame[0] = 0x2A;
    g_frame[1] = 0xB0; /* TM primary: scid=0x2AB, vc0, ocf=0 (FHP=0 は主ヘッダ bytes4-5=0) */
    /* M9: MC/VC フレームカウンタ(CCSDS 132.0 §4.1.2)。
     * ★byte2-3 は TM auth mask の対象外なので MAC は壊れない。 */
    g_frame[2] = g_mc_count++;
    g_frame[3] = g_vc_count++;
    memcpy(g_frame + TO_SDLS_DATA_OFF, payload, payload_len);
    {
        int rem = TO_SDLS_DATA_LEN - (int)payload_len;
        if (rem >= 7) /* 残りを CCSDS idle packet(APID 0x7FF)で埋める(Yamcsはスキップ) */
        {
            uint8_t *idle = g_frame + TO_SDLS_DATA_OFF + payload_len;
            int      il   = rem - 7;
            idle[0] = 0x07;
            idle[1] = 0xFF;
            idle[2] = 0xC0;
            idle[3] = 0x00;
            idle[4] = (uint8_t)((il >> 8) & 0xFF);
            idle[5] = (uint8_t)(il & 0xFF);
        }
    }
    return (Crypto_TM_ApplySecurity(g_frame, TO_SDLS_FRAME_LEN) == CRYPTO_LIB_SUCCESS);
}

/* 暗号化できない場合の処理: 既定は DROP、fail-open デモ時のみ CLEAR。 */
static TO_LAB_SdlsResult_t TO_LAB_SdlsFail(const char *why)
{
    if (TO_LAB_SdlsFailOpen())
    {
        CFE_ES_WriteToSysLog("TO_LAB SDLS: FAIL-OPEN(VULN-04) %s -> sending PLAINTEXT telemetry\n", why);
        return TO_LAB_SDLS_CLEAR;
    }
    g_drops++;
    if (g_drops == 1 || (g_drops % 50) == 0)
    {
        CFE_ES_WriteToSysLog("TO_LAB SDLS CRITICAL: %s -> telemetry DROPPED (fail-closed, drops=%u)\n",
                             why, (unsigned)g_drops);
    }
    return TO_LAB_SDLS_DROP;
}

TO_LAB_SdlsResult_t TO_LAB_SdlsApply(const void *pkt, size_t pkt_len, const void **out, size_t *out_len)
{
    const char *e = getenv("CI_SDLS");

    if (e && strcmp(e, "0") == 0)
    {
        return TO_LAB_SDLS_CLEAR; /* 明示的な平文運用 */
    }
    if (pkt_len == 0)
    {
        return TO_LAB_SDLS_DROP;
    }
    if ((int)pkt_len > TO_SDLS_DATA_LEN)
    {
        /* データ領域(633B)に収まらないパケットは平文で送らず破棄する。 */
        return TO_LAB_SdlsFail("packet too large for SDLS data field");
    }

    /* TM SA(spi=2) が operational か(=ci_lab が SDLS 初期化済み)を確認 */
    SaInterface sa_if = get_sa_interface_inmemory();
    if (sa_if == NULL)
    {
        return TO_LAB_SdlsFail("SA interface unavailable");
    }
    SecurityAssociation_t *sa = NULL;
    if (sa_if->sa_get_from_spi(2, &sa) != CRYPTO_LIB_SUCCESS || sa == NULL || sa->sa_state != SA_OPERATIONAL)
    {
        return TO_LAB_SdlsFail("TM SA not operational");
    }

    /* ==== 帯域改善②: 累積バッファへ積む ====
     * ここまでで SA の健全性は確認済み。
     *
     * urgent(ROT_HK / CFDP) が来たら「溜まっている分 + 自分」を 1 フレームで送る。
     * それ以外(CAM_HK / CAM_IMG_HK)は保持し、次の urgent に**相乗り**して出る。
     * ROT_HK は約 4.5 秒ごとに来るので、保持側の遅延は実質その程度に収まる。
     * hold は「urgent が途絶えたとき」の安全網（既定 20 秒）。 */
    {
        const uint8_t *p   = (const uint8_t *)pkt;
        uint16_t       mid = (uint16_t)((p[0] << 8) | p[1]); /* CCSDS 主ヘッダ先頭2バイト */
        uint32_t       hold   = TO_LAB_SdlsHoldMs();
        int            urgent = (hold == 0) || TO_LAB_SdlsIsUrgent(mid);
        int            stale  = (g_acc_len > 0) && ((TO_LAB_SdlsNowMs() - g_acc_first_ms) >= hold);
        int            nofit  = (g_acc_len + pkt_len > (size_t)TO_SDLS_DATA_LEN);

        /* 溜まっている分を先に出す必要がある場合（入らない／保持時間超過）。
         * 1 回の呼び出しで送れるフレームは 1 枚なので、今回のパケットは保持へ回す。 */
        if (g_acc_len > 0 && (nofit || (stale && !urgent)))
        {
            if (!TO_LAB_SdlsBuildFrame(g_acc, g_acc_len))
            {
                g_acc_len = 0;
                return TO_LAB_SdlsFail("Crypto_TM_ApplySecurity failed");
            }
            g_acc_len      = 0;
            g_acc_first_ms = TO_LAB_SdlsNowMs();
            memcpy(g_acc, pkt, pkt_len);
            g_acc_len = pkt_len;
            *out      = g_frame;
            *out_len  = TO_SDLS_FRAME_LEN;
            return TO_LAB_SDLS_ENCRYPTED;
        }

        if (g_acc_len == 0)
        {
            g_acc_first_ms = TO_LAB_SdlsNowMs();
        }
        memcpy(g_acc + g_acc_len, pkt, pkt_len);
        g_acc_len += pkt_len;

        if (!urgent)
        {
            return TO_LAB_SDLS_HELD; /* 保持。次の urgent に相乗りする */
        }

        /* urgent: 溜まっている分ごと送出 */
        if (g_acc_len > pkt_len)
        {
            g_packed_frames++;
        }
        g_packed_pkts++;
        if ((g_packed_frames > 0) && (g_packed_frames % 100) == 0)
        {
            CFE_ES_WriteToSysLog("TO_LAB SDLS: packed frames=%u\n", (unsigned)g_packed_frames);
        }
        if (!TO_LAB_SdlsBuildFrame(g_acc, g_acc_len))
        {
            g_acc_len = 0;
            return TO_LAB_SdlsFail("Crypto_TM_ApplySecurity failed");
        }
        g_acc_len = 0;
        *out      = g_frame;
        *out_len  = TO_SDLS_FRAME_LEN;
        return TO_LAB_SDLS_ENCRYPTED;
    }
}
