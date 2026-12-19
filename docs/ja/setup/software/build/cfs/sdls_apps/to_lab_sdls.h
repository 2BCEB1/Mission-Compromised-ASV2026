/* SDLS 統合(方式A): to_lab の下りTMパケットを固定長TM転送フレーム化し CryptoLib で暗号化。
 * CryptoLib の初期化と SA(spi=2) 構成は ci_lab 側(CI_LAB_SdlsInit)で実施済み前提。 */
#ifndef TO_LAB_SDLS_H
#define TO_LAB_SDLS_H
#include <stddef.h>

/* 戻り値: 呼び出し側(to_lab)がどうすべきかを示す。
 *   TO_LAB_SDLS_ENCRYPTED : out/out_len に secured フレームが入る。これを送る。
 *   TO_LAB_SDLS_CLEAR     : SDLS 無効(CI_SDLS=0)。素のパケットを送ってよい。
 *   TO_LAB_SDLS_DROP      : 暗号化すべきなのに失敗。送信してはいけない(fail-closed)。
 */
typedef enum
{
    TO_LAB_SDLS_ENCRYPTED = 0,
    TO_LAB_SDLS_CLEAR     = 1,
    TO_LAB_SDLS_DROP      = 2,
    /* パケットを保持バッファに積んだ。今は何も送らない。
     * 呼び出し側は次のパケットへ進み、ドレインループを抜けたら TO_LAB_SdlsFlush() を呼ぶ。 */
    TO_LAB_SDLS_HELD      = 3,
    /* Flush する対象が無い。 */
    TO_LAB_SDLS_NOTHING   = 4
} TO_LAB_SdlsResult_t;

TO_LAB_SdlsResult_t TO_LAB_SdlsApply(const void *pkt, size_t pkt_len, const void **out, size_t *out_len);

/* ★フラッシュ関数は持たない。
 * ROT_HK(0x0889) が約4.5秒ごとに来て「溜まっている分ごと送出」するため、
 * 保持された CAM_HK / CAM_IMG_HK は次の ROT_HK に**相乗り**して出る。
 * 呼び出し側(to_lab_app.c)に定期フラッシュ点を追加する必要がない
 * ＝ パッチのハンクが 1 つで済む。 */

#endif
