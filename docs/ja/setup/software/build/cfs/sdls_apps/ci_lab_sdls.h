/* SDLS 統合(方式A): ci_lab の上りTCフレームを CryptoLib で復号する。
 * gateway コンテナを廃止し、SDLS をフライトソフト(cFS)内に置く。 */
#ifndef CI_LAB_SDLS_H
#define CI_LAB_SDLS_H
#include <stdint.h>

/* CryptoLib を初期化し SA を構成（cFS 起動時に1回）。env CI_SDLS=0 で無効(clear)。 */
void CI_LAB_SdlsInit(void);

/* 受信 secured TC フレームを in-place 復号。成功時 buf/len を復元コマンドに更新し 1 を返す。
 * SDLS 無効時は素通し(1)。MAC 検証失敗等は 0(拒否)。 */
int CI_LAB_SdlsProcess(uint8_t *buf, int *len);

#endif
