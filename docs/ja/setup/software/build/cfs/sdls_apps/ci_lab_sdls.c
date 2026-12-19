/* SDLS 統合(方式A) — ci_lab 上りTC復号。CryptoLib(NASA) を cFS 内で使用。 */
#include "ci_lab_sdls.h"
#include "cfe.h"
#include "crypto.h"
#include "crypto_error.h"
#include "crypto_structs.h"
#include "sa_interface.h"
#include "key_interface.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

static int g_sdls_ready   = 0;
static int g_sdls_enabled = 0; /* SDLS を使う設定か（CI_SDLS!=0）。init 失敗と "そもそも無効" を区別する */

/* fail-open トグル（VULN-04 デモ用）: 1 で「暗号が壊れたら素通し」の危険挙動を再現。 */
static int CI_LAB_SdlsFailOpen(void)
{
    const char *f = getenv("CI_SDLS_FAILOPEN");
    return (f != NULL && strcmp(f, "1") == 0);
}

/* ---------------------------------------------------------------------------
 * 脆弱設定トグル（デモ用）
 *   CI_SDLS_WEAK=1 → VULN-01/02 を再現:
 *       TM SA を TC と同一鍵(ekid=130)・IV=0 起点にする＝AES-GCM の (鍵,nonce) 再利用。
 *       上りの keystream で下り平文が鍵なしで復元でき、MAC 偽造にも発展しうる。
 *   既定(0) → 安全側: TM は別鍵(ekid=131)、IV 上位4Bを起動毎に一意化。
 * ------------------------------------------------------------------------ */
static int CI_LAB_SdlsWeak(void)
{
    const char *w = getenv("CI_SDLS_WEAK");
    return (w != NULL && strcmp(w, "1") == 0);
}

/* IV 上位4Bを起動毎に一意化（VULN-02 対策）。同一(鍵,nonce)の再出現を防ぐ。 */
static void CI_LAB_SdlsSeedIv(uint8_t *iv, size_t len)
{
    OS_time_t now;

    memset(iv, 0, len);
    if (CI_LAB_SdlsWeak())
    {
        return; /* 脆弱側: IV=0 起点（再起動のたびに同じ nonce 系列） */
    }
    /* 起動時刻(us)を上位4Bへ。CryptoLib は下位側をカウンタとして増分するので、
     * 上位を起動毎に変えれば再起動しても (鍵,nonce) が再出現しない。
     * ★試験用: CI_SDLS_IV_SEED=<hex8> でシードを固定できる（逆行ケースを決定的に再現するため）。 */
    uint32_t    seed;
    const char *sv = getenv("CI_SDLS_IV_SEED");

    if (sv != NULL && *sv != '\0')
    {
        seed = (uint32_t)strtoul(sv, NULL, 16);
        CFE_ES_WriteToSysLog("CI_LAB SDLS: IV seed forced to %08X (test)\n", (unsigned)seed);
    }
    else
    {
        CFE_PSP_GetTime(&now);
        seed = (uint32_t)OS_TimeGetTotalMicroseconds(now);
    }
    iv[0] = (uint8_t)(seed >> 24);
    iv[1] = (uint8_t)(seed >> 16);
    iv[2] = (uint8_t)(seed >> 8);
    iv[3] = (uint8_t)(seed);
}

/* ---------------------------------------------------------------------------
 * 実運用鍵の読み込み（VULN-05 対策）
 *   CryptoLib の内蔵 keyring は**コンパイル埋め込みの公開テスト鍵**（GitHub で誰でも読める）。
 *   起動時に外部ファイル（bind mount）から 32B を読み、`get_key()` の実体を上書きする。
 *   ★イメージに鍵を焼かない＝ビルド成果物が漏れても鍵は漏れない。
 *   env CI_SDLS_TC_KEYFILE / CI_SDLS_TM_KEYFILE。
 *
 *   ★未指定時は fail-CLOSED:
 *     以前は「未指定なら内蔵テスト鍵のまま」で return 1 していた。しかしその場合、
 *     起動ログは `SDLS: enabled ... mode=hardened antireplay=ON` と**完全に正常に見えるのに**、
 *     実際には GitHub で誰でも読める公開テスト鍵で通信することになる（＝VULN-05 の再発）。
 *     `docker run` で -e を付け忘れるだけで起きるため、既定を fail-closed に変更した。
 *     意図的に脆弱構成をデモしたい場合のみ CI_SDLS_ALLOW_TEST_KEYS=1 を明示する
 *     （その場合も CRITICAL ログを出す。VULN_CASES.md の VULN-05 ケース）。
 *
 *   戻り値: 0=失敗（fail-closed で SDLS を起動させない）, 1=成功
 * ------------------------------------------------------------------------ */
static int CI_LAB_SdlsLoadKey(uint16_t kid, const char *envname, const char *label)
{
    const char *path = getenv(envname);
    if (path == NULL || *path == '\0')
    {
        const char *allow = getenv("CI_SDLS_ALLOW_TEST_KEYS");
        if (allow != NULL && allow[0] == '1')
        {
            CFE_ES_WriteToSysLog(
                "CI_LAB SDLS CRITICAL: %s key NOT provided -- using CryptoLib PUBLIC TEST KEY "
                "(CI_SDLS_ALLOW_TEST_KEYS=1). Traffic is NOT protected. [VULN-05 demo mode]\n",
                label);
            return 1;
        }
        CFE_ES_WriteToSysLog(
            "CI_LAB SDLS CRITICAL: %s keyfile env '%s' not set -> SDLS DISABLED (fail-closed). "
            "Pass -e %s=/keys/....key, or set CI_SDLS_ALLOW_TEST_KEYS=1 to run with the public test key.\n",
            label, envname, envname);
        return 0;
    }

    FILE *f = fopen(path, "rb");
    if (f == NULL)
    {
        CFE_ES_WriteToSysLog("CI_LAB SDLS CRITICAL: %s keyfile '%s' not readable -> SDLS DISABLED\n", label, path);
        return 0;
    }

    uint8_t buf[32];
    size_t  n = fread(buf, 1, sizeof(buf), f);
    /* 32B ちょうどであること（多くても少なくても不可） */
    int extra = fgetc(f) != EOF;
    fclose(f);
    if (n != sizeof(buf) || extra)
    {
        CFE_ES_WriteToSysLog("CI_LAB SDLS CRITICAL: %s keyfile must be exactly 32 bytes -> SDLS DISABLED\n", label);
        return 0;
    }

    KeyInterface ki = get_key_interface_internal();
    if (ki == NULL)
    {
        CFE_ES_WriteToSysLog("CI_LAB SDLS CRITICAL: key interface unavailable -> SDLS DISABLED\n");
        return 0;
    }
    crypto_key_t *k = ki->get_key(kid);
    if (k == NULL)
    {
        CFE_ES_WriteToSysLog("CI_LAB SDLS CRITICAL: key id %u not found -> SDLS DISABLED\n", (unsigned)kid);
        return 0;
    }
    memcpy(k->value, buf, sizeof(buf));
    k->key_len   = sizeof(buf);
    k->key_state = KEY_ACTIVE;
    CFE_ES_WriteToSysLog("CI_LAB SDLS: %s key loaded from file (ekid=%u, 32B)\n", label, (unsigned)kid);
    return 1;
}

void CI_LAB_SdlsInit(void)
{
    const char *e = getenv("CI_SDLS");
    if (e && strcmp(e, "0") == 0)
    {
        CFE_ES_WriteToSysLog("CI_LAB SDLS: disabled (CI_SDLS=0, clear mode)\n");
        return; /* 明示的な平文運用。g_sdls_enabled=0 のままなので素通しでよい */
    }
    g_sdls_enabled = 1; /* 以降 init が失敗しても「素通し」にはしない(fail-closed) */

    /* 故障注入フック(試験用): SDLS を使う設定のまま初期化を失敗させ、
     * fail-closed 経路（g_sdls_enabled=1 かつ g_sdls_ready=0）を実際に通す。
     * ci_lab 自体は正常に動き続けるので「受信はするが全て破棄する」状態を作れる。 */
    const char *fi = getenv("CI_SDLS_FORCE_INIT_FAIL");
    if (fi != NULL && strcmp(fi, "1") == 0)
    {
        CFE_ES_WriteToSysLog("CI_LAB SDLS CRITICAL: forced init failure (test) -> uplink will be DISCARDED\n");
        return;
    }

    /* アンチリプレイ(VULN-03 対策): 既定=有効。CI_SDLS_NO_ARSN=1 で無効化し
     * 「捕獲フレームの再送で衛星が動く」脆弱デモを再現する。 */
    const char *na       = getenv("CI_SDLS_NO_ARSN");
    int         no_arsn  = (na != NULL && strcmp(na, "1") == 0);
    uint8_t     tc_ignore = no_arsn ? TC_IGNORE_ANTI_REPLAY_TRUE : TC_IGNORE_ANTI_REPLAY_FALSE;
    uint8_t     tm_ignore = no_arsn ? TM_IGNORE_ANTI_REPLAY_TRUE : TM_IGNORE_ANTI_REPLAY_FALSE;

    Crypto_Config_CryptoLib(KEY_TYPE_INTERNAL, MC_TYPE_INTERNAL, SA_TYPE_INMEMORY,
                            CRYPTOGRAPHY_TYPE_LIBGCRYPT, IV_INTERNAL);
    Crypto_Config_TC(CRYPTO_TC_CREATE_FECF_FALSE, TC_PROCESS_SDLS_PDUS_FALSE, TC_NO_PUS_HDR,
                     tc_ignore, TC_IGNORE_SA_STATE_FALSE, TC_UNIQUE_SA_PER_MAP_ID_FALSE,
                     TC_CHECK_FECF_FALSE, 0x3F, SA_INCREMENT_NONTRANSMITTED_IV_TRUE);
    TCGvcidManagedParameters_t mp = {0, 0x02AB, 1, TC_NO_FECF, TC_NO_SEGMENT_HDRS, 1024, 1};
    Crypto_Config_Add_TC_Gvcid_Managed_Parameters(mp);

    /* TM(下り)も同一 CryptoLib で構成（to_lab が spi=2 で使用）。frameLength=669 固定(=SDR TM_FRAME_SIZE)。 */
    Crypto_Config_TM(CRYPTO_TM_CREATE_FECF_FALSE, tm_ignore, TM_CHECK_FECF_FALSE,
                     0x3F, SA_INCREMENT_NONTRANSMITTED_IV_TRUE);
    TMGvcidManagedParameters_t tmp = {0, 0x02AB, 0, TM_NO_FECF, 669, TM_NO_OCF, 1};
    Crypto_Config_Add_TM_Gvcid_Managed_Parameters(tmp);

    if (Crypto_Init() != CRYPTO_LIB_SUCCESS)
    {
        /* fail-closed: g_sdls_ready は 0 のまま → 以降の受信は全て破棄される */
        CFE_ES_WriteToSysLog("CI_LAB SDLS CRITICAL: Crypto_Init FAILED -> uplink will be DISCARDED (fail-closed)\n");
        return;
    }

    /* VULN-05 対策: 実運用鍵をファイルから読み込んで内蔵テスト鍵を上書きする。
     * 失敗したら g_sdls_ready を立てずに戻る＝fail-closed（公開鍵のまま動かさない）。 */
    uint16_t tm_kid = CI_LAB_SdlsWeak() ? 130 : 131;
    if (!CI_LAB_SdlsLoadKey(130, "CI_SDLS_TC_KEYFILE", "TC") ||
        !CI_LAB_SdlsLoadKey(tm_kid, "CI_SDLS_TM_KEYFILE", "TM"))
    {
        return; /* fail-closed */
    }

    SaInterface            sa_if = get_sa_interface_inmemory();
    SecurityAssociation_t *sa;
    sa_if->sa_get_from_spi(1, &sa);
    sa->sa_state = SA_OPERATIONAL;
    sa->est = 1; sa->ast = 1;
    sa->ecs = CRYPTO_CIPHER_AES256_GCM; sa->ecs_len = 1;
    sa->acs = CRYPTO_MAC_NONE;          sa->acs_len = 0;
    sa->ekid = 130; sa->akid = 130;                 /* TC 上り鍵 */
    sa->shivf_len = 12; sa->iv_len = 12;
    /* ★TC は「受信(復号)」方向: IV は地上(送信側)が決める。ここの iv は
     *   アンチリプレイの基準値なので 0 から始める。
     *   ここに起動毎の乱数を入れると地上の IV が常に窓外になり、
     *   正当なコマンドまで拒否される（実測で確認: M3 正対照が 0 件になった）。
     *   nonce 一意性を担保すべきは「暗号化する側」＝下り TM(下記 sat) と地上の TC 送信側。 */
    memset(sa->iv, 0, sizeof(sa->iv));
    /* 窓幅(arsnw): 「連続損失 N 発まで上りが生き残る」を決める運用パラメータ。
     * 実測(D4): 窓=64 では **63発まで可・64発以上で恒久ロックアウト**（IV_OUTSIDE_WINDOW）。
     * 実 RF ではフェードで数十〜百発の連続損失が起こりうるため既定を広げる。
     * ★窓を広げてもリプレイ耐性は落ちない（前進方向のみ許容・同一値は常に拒否）。
     * env CI_SDLS_ARSNW で現地調整可能。 */
    const char *wv = getenv("CI_SDLS_ARSNW");
    uint16_t    arsnw = (wv && *wv) ? (uint16_t)strtoul(wv, NULL, 10) : 1024;
    sa->shsnf_len = 0; sa->arsn_len = 0; sa->arsnw = arsnw; sa->arsnw_len = 1;
    sa->shplf_len = 0; sa->stmacf_len = 16;
    uint8_t abm[19] = {0x00, 0x00, 0xFC, 0x00, 0x00, 0xFF, 0xFF, 0,0,0,0,0,0,0,0,0,0,0,0};
    sa->abm_len = 19; memset(sa->abm, 0, sizeof(sa->abm)); memcpy(sa->abm, abm, 19);
    sa->gvcid_blk.tfvn = 0; sa->gvcid_blk.scid = 0x02AB; sa->gvcid_blk.vcid = 1; sa->gvcid_blk.mapid = 0;

    /* TM SA (spi=2, scid=0x2AB vc0) — to_lab 下り暗号用。abm=StandardAuthMask.TM(20B)。 */
    SecurityAssociation_t *sat;
    sa_if->sa_get_from_spi(2, &sat);
    sat->sa_state = SA_OPERATIONAL; sat->est = 1; sat->ast = 1;
    sat->ecs = CRYPTO_CIPHER_AES256_GCM; sat->ecs_len = 1; sat->acs = CRYPTO_MAC_NONE; sat->acs_len = 0;
    /* ★鍵分離(VULN-01対策): TM は TC と別鍵。同一鍵だと上りの keystream で下りが復元できる。
     *   CI_SDLS_WEAK=1 のときだけ同一鍵(130)に戻し、脆弱デモを再現する。 */
    sat->ekid = CI_LAB_SdlsWeak() ? 130 : 131;
    sat->akid = sat->ekid;
    sat->shivf_len = 12; sat->iv_len = 12;
    CI_LAB_SdlsSeedIv(sat->iv, sizeof(sat->iv));    /* IV 起動毎一意化(VULN-02対策) */
    sat->shsnf_len = 0; sat->arsn_len = 0; sat->arsnw = arsnw; sat->arsnw_len = 1; sat->shplf_len = 0; sat->stmacf_len = 16;
    uint8_t abmt[20] = {0x00, 0x0e, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0,0,0,0,0,0,0,0,0,0,0,0};
    sat->abm_len = 20; memset(sat->abm, 0, sizeof(sat->abm)); memcpy(sat->abm, abmt, 20);
    sat->gvcid_blk.tfvn = 0; sat->gvcid_blk.scid = 0x02AB; sat->gvcid_blk.vcid = 0; sat->gvcid_blk.mapid = 0;

    g_sdls_ready = 1;
    CFE_ES_WriteToSysLog("CI_LAB SDLS: enabled (AES-256-GCM, TC spi1/ekid130, TM spi2/ekid%u) mode=%s antireplay=%s\n",
                         (unsigned)sat->ekid,
                         CI_LAB_SdlsWeak() ? "WEAK(VULN-01/02: shared key + IV=0)" : "hardened",
                         no_arsn ? "OFF(VULN-03: replayable)" : "ON");
    CFE_ES_WriteToSysLog("CI_LAB SDLS: anti-replay window (arsnw) = %u\n", (unsigned)arsnw);
}

int CI_LAB_SdlsProcess(uint8_t *buf, int *len)
{
    if (!g_sdls_ready)
    {
        /* ★fail-closed(VULN-04 対策):
         *   SDLS を使う設定なのに init に失敗している場合、素通しすると
         *   「SDLS 有効のつもりで平文コマンドを全受理」＝誰でも衛星を操作できる。
         *   よって **常に破棄** する。CI_SDLS=0 の明示的な平文運用のみ素通し。 */
        if (g_sdls_enabled && !CI_LAB_SdlsFailOpen())
        {
            CFE_ES_WriteToSysLog("CI_LAB SDLS CRITICAL: not initialized -> command DISCARDED (fail-closed)\n");
            return 0;
        }
        if (g_sdls_enabled)
        {
            CFE_ES_WriteToSysLog("CI_LAB SDLS: FAIL-OPEN(VULN-04) -> plaintext command ACCEPTED\n");
        }
        return 1; /* CI_SDLS=0 の平文運用、または fail-open デモ時のみ */
    }

    TC_t tc;
    memset(&tc, 0, sizeof(tc));
    int l = *len;
    int32_t rc = Crypto_TC_ProcessSecurity(buf, &l, &tc);
    if (rc != CRYPTO_LIB_SUCCESS)
    {
        CFE_ES_WriteToSysLog("CI_LAB SDLS: reject frame (%s)\n", Crypto_Get_Error_Code_Enum_String(rc));
        return 0;
    }
    memcpy(buf, tc.tc_pdu, tc.tc_pdu_len);
    *len = tc.tc_pdu_len;
    return 1;
}
