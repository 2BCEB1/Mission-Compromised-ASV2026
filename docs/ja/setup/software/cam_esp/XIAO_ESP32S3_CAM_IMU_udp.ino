/*
 * XIAO ESP32-S3 Sense — CAM_ESP firmware (IMU + Image over UDP)
 *
 * Two one-way UDP emitters to cFS on spacecraft-net, one command socket from
 * cFS, plus an optional HTTP live view for debugging:
 *   - IMU   : 22B frame, 10 Hz          -> cFS :8511 (CAM_IF)   [magic AA 55]
 *   - Image : QVGA JPEG, on command or
 *             on the autonomous timer   -> cFS :8512 (CAM_IMG)  [magic C5 1D]
 *   - Status: 14B frame, 5 s + on cmd   -> cFS :8514 (CAM_IMG)  [magic 53 54]
 *   - Command: 8B frame                 <- cFS, bound on :8513  [magic 43 4D]
 *
 * ---- IMU frame (22B, big-endian) -------------------------------------------
 *   MAGIC(2)=AA 55 | IMU_SEQ(2) | AX(2) AY(2) AZ(2) | GX(2) GY(2) GZ(2)
 *   | TEMP(2) | STATUS(1) | PAD(1)=00 | CRC16(2)
 *   Units : AX/AY/AZ = mg, GX/GY/GZ = 0.1 deg/s, TEMP = raw int16
 *   STATUS: 0x01 = IMU OK, 0x10 = IMU not present
 *   CRC   : CRC-16/CCITT-FALSE over bytes [0 .. 19] (header included)
 *
 * ---- Image chunk frame (big-endian) ----------------------------------------
 * One QVGA JPEG is split across several chunk datagrams. Every chunk of the
 * same image carries an IDENTICAL 14-byte header except CHUNK_IDX, so cam_img
 * can reassemble out of order and validate the whole JPEG once complete.
 *
 * Must match apps/cam_img/fsw/shared/cam_img_device.*:
 *   MAGIC(2)=C5 1D | IMG_SEQ(2) | TOTAL_LEN(4) | CHUNK_IDX(2) | CHUNK_CNT(2)
 *   | CRC16(2) | <JPEG fragment, <= CHUNK_PAYLOAD bytes>
 *   CRC : CRC-16/CCITT-FALSE over the WHOLE JPEG ONLY (the 14-byte header is
 *         NOT covered). The same value is repeated in every chunk.
 *   CHUNK_PAYLOAD (1400) MUST match CAM_IMG_DEVICE_CHUNK_PAYLOAD. 14+1400 stays
 *   below the ~1460B Ethernet/WiFi MTU payload, so each chunk is emitted as a
 *   single datagram with no IP fragmentation.
 *
 * ---- Command frame (8B, big-endian) — cFS -> ESP :8513 ---------------------
 *   MAGIC(2)=43 4D ('C','M') | CMD(1) | ARG8(1) | ARG16(2) | SEQ(2)
 *
 *   CMD 0x01 STATE        ARG16 = pointing angle in deci-degrees (0..1800)
 *                         Sent at 1 Hz by cam_img. Drives the sun latch.
 *   CMD 0x02 CAPTURE      ARG16 = pointing angle. Take one image now.
 *   CMD 0x03 SET_INTERVAL ARG16 = seconds for the autonomous timer, 0 = off
 *   CMD 0x04 SET_EXPOSURE ARG8 = mode (0 auto / 1 manual), ARG16 = AEC value
 *
 *   Commands are accepted only from CFS_IP. spacecraft-net is shared with
 *   whoever can join the AP, and a stray STATE(1800) would latch the sensor
 *   before the demo reaches its finale. Set CAM_CMD_ACCEPT_ANY to 1 to relax
 *   this while bench-testing from another host.
 *
 * ---- Status frame (14B, big-endian) — ESP -> cFS :8514 ---------------------
 *   MAGIC(2)=53 54 ('S','T') | FLAGS(1) | EXP_MODE(1) | INTERVAL_SEC(2)
 *   | LAST_ANGLE_DECI(2) | LAST_CMD_SEQ(2) | EXP_VALUE(2) | IMG_SEQ(2)
 *   FLAGS: bit0 = sensor latched, bit1 = IMU ok, bit2 = camera ok
 *
 *   A separate port from the image stream on purpose: cam_img counts any
 *   datagram it cannot parse as a chunk into DropCount and raises a device
 *   error bit in HK, so status frames must not arrive on :8512.
 *
 * ---- Sun latch -------------------------------------------------------------
 * Pointing the optics at the sun destroys the sensor. Once a STATE/CAPTURE
 * reports an angle within SUN_TOL_DECI of SUN_DECI, the sensor is driven into
 * permanent saturation: AEC/AGC off, gain and exposure pinned to maximum,
 * brightness up, contrast down. Nothing is fabricated -- every frame after the
 * latch is a real capture from a real sensor that can no longer produce an
 * image. Exposure commands are refused while latched, so the damage cannot be
 * "fixed" from the ground. Only a power cycle clears it (the flag lives in RAM).
 *
 * ---- Network notes ---------------------------------------------------------
 * spacecraft-net is an isolated segment with no route to the Internet, so no
 * NTP is attempted. The debug HTTP X-Timestamp header reports uptime in ms
 * instead of wall-clock time.
 *
 * arduino-esp32 defaults to WIFI_PS_MIN_MODEM on ESP32-S3, which buffers
 * downlink frames until the next DTIM and added up to ~50 ms of RTT jitter.
 * setSleep(false) (== WIFI_PS_NONE) is therefore mandatory here.
 */
#include "esp_camera.h"
#include <WiFi.h>
#include <WiFiUdp.h>
#include <math.h>
#include <string.h>
#include "BMI088.h"
#define CAMERA_MODEL_XIAO_ESP32S3
#include "camera_pins.h"

// Debug HTTP live view (/, /capture, /imu). Set to 0 to omit the server task
// entirely -- see notes below on frame-buffer contention during a demo run.
#define ENABLE_DEBUG_HTTP 1

// Accept command datagrams from any source address. Bench testing only.
#define CAM_CMD_ACCEPT_ANY 0

#if ENABLE_DEBUG_HTTP
#include "esp_http_server.h"
#include "img_converters.h"   // fmt2rgb888() -- /bright measures real luminance
#endif

BMI088 bmi088(BMI088_ACC_ADDRESS, BMI088_GYRO_ADDRESS);

const char *WIFI_SSID = "spacecraft-net";
const char *WIFI_PASS = "CHANGE_ME_STRONG";

IPAddress      CFS_IP(192, 168, 50, 16);
const uint16_t CAM_IMU_PORT  = 8511;   // CAM_IF  (IMU)      ESP -> cFS
const uint16_t CAM_IMG_PORT  = 8512;   // CAM_IMG (image)    ESP -> cFS
const uint16_t CAM_CMD_PORT  = 8513;   // command            cFS -> ESP (bound here)
const uint16_t CAM_STAT_PORT = 8514;   // CAM_IMG (status)   ESP -> cFS

const uint32_t IMU_TX_PERIOD_MS    = 100;      // 10 Hz
const uint32_t STATUS_TX_PERIOD_MS = 5000;     // 5 s. WiFi only, costs no downlink
// Autonomous imaging. 120 s keeps the RF downlink at ~66% occupancy together
// with ROT_IF_HK_PERIOD_CYCLES=40; 30 s put the link at 128% of capacity and
// backed up the housekeeping queue. Settable from the ground (SET_INTERVAL).
const uint32_t IMG_TX_PERIOD_MS_DEFAULT = 120000;

// Sun direction and the tolerance that destroys the sensor, in deci-degrees.
const int32_t SUN_DECI     = 1800;   // 180.0 deg
const int32_t SUN_TOL_DECI = 150;    // +/- 15.0 deg

enum {
  CMD_STATE        = 0x01,
  CMD_CAPTURE      = 0x02,
  CMD_SET_INTERVAL = 0x03,
  CMD_SET_EXPOSURE = 0x04,
  CMD_SET_SENSOR   = 0x05,   // bench tuning, see apply_sensor()
};

// Individual sensor knobs, for finding the combination that actually blows the
// image out. ARG8 selects the knob, ARG16 is the value (biased where the
// underlying API takes a signed range). Refused while latched, like exposure --
// the sun damage must not be tunable from the ground.
enum {
  SNS_AGC_GAIN   = 1,   // 0..30
  SNS_AEC_VALUE  = 2,   // 0..1200 (the driver clamps to what the frame size allows)
  SNS_BRIGHTNESS = 3,   // value-2 -> -2..2
  SNS_CONTRAST   = 4,   // value-2 -> -2..2
  SNS_AEC_ON     = 5,   // 0/1
  SNS_AGC_ON     = 6,   // 0/1
  SNS_GAINCEILING= 7,   // 0..6 (2X..128X)
  SNS_AE_LEVEL   = 8,   // value-2 -> -2..2
  SNS_SPECIAL    = 9,   // 0..6
  SNS_AEC2       = 10,  // 0/1 -- DSP-side AEC. MUST be 0 for aec_value to bite.
  /* ---- 地上から解像度と圧縮率を変える ----
   * 解像度とバイト数は別物。quality を上げれば VGA でも QVGA 並みのバイト数に
   * 収まりうる。これを地上から変えられないと、実測のたびに ESP を書き直すことになる。
   * ★framesize は **独自の連番**で受け、ファーム側で FRAMESIZE_* シンボルへ写す。
   *   esp32-camera の framesize_t の数値は版によって変わりうるため、
   *   地上側に生の enum 値を持たせない（記憶で数値を置くのを避ける）。 */
  SNS_FRAMESIZE  = 11,  /* **自律撮像**の解像度。0=QVGA 1=VGA 2=SVGA（既定 QVGA）
                         * 出典: esp32-camera sensor.h:99-123 framesize_t
                         *   FRAMESIZE_QVGA=320x240 / _VGA=640x480 / _SVGA=800x600
                         * ★framesize_t の**数値**は版で変わりうるので地上側に持たせない。
                         *   VGA の enum 値は版によって異なる。 */
  SNS_QUALITY    = 12,  /* 0..63。**数値が小さいほど高画質＝大きい**。既定 20。
                         * 出典: esp32-camera sensor.h:191 `uint8_t quality;//0 - 63`
                         *      esp_camera.h:149 "0-63 lower means higher quality" */
  SNS_FRAMESIZE_CMD = 13, /* **撮影指示(CMD_CAPTURE)**の解像度。既定 VGA。値は 11 と同じ連番。 */
};

/* ---- 自律は低解像度・指令だけ高解像度（実測に基づく設計）----
 *
 * リンク容量は 0.78 frame/s。CFDP のデータ PDU は 507B で、TM フレームのデータ領域
 * 633B に 2 個目が入らないため **PDU 1 個が 1 フレームを占める**。詰め込み(改善②)は
 * HK には効くが画像には効かない。結果、占有率はほぼ解像度に比例する。実測:
 *
 *   QVGA 自律のみ                       3871B / 10 PDU →  32%
 *   VGA 一律  ＋ 指令撮像 1 回/120秒   10.6KB / 24 PDU →  84%
 *   SVGA 一律 ＋ 指令撮像 1 回/120秒   15.3KB / 33 PDU → 101%（容量超過・滞留）
 *   ★QVGA 自律 ＋ VGA 指令 1 回/120秒                 →  58%
 *
 * 来場者が見るのは「撮れ」と押した画像なので、**そこだけ VGA にすれば体験は VGA 一律と
 * 変わらず、帯域は 26 ポイント安い**。連打耐性も残る。
 *
 * 解像度の切替はセンサの再初期化を伴うので切替時に数枚捨てる。現在値を g_fs_now で
 * 覚え、**同じなら切り替えない**（毎回捨てるとその撮像が数百 ms 遅くなる）。
 *
 * ★この既定値により、電源再投入しても「自律 QVGA / 指令 VGA」に戻る。
 *   RAM 上の設定に頼らないので、当日のリセット手順で解像度が黙って変わることがない。 */
static framesize_t g_fs_auto = FRAMESIZE_QVGA;  /* 自律撮像 */
static framesize_t g_fs_cmd  = FRAMESIZE_VGA;   /* 撮影指示 */
static framesize_t g_fs_now  = FRAMESIZE_QVGA;  /* 実際にセンサへ入っている値 */

/* 連番(0/1/2) -> framesize_t。地上に生の enum 値を持たせないための写像。 */
static bool fs_from_idx(uint16_t v, framesize_t *out){
  switch (v) {
    case 0:  *out = FRAMESIZE_QVGA; return true;
    case 1:  *out = FRAMESIZE_VGA;  return true;
    case 2:  *out = FRAMESIZE_SVGA; return true;
    default: return false;
  }
}

WiFiUDP  udpImu;
WiFiUDP  udpImg;
WiFiUDP  udpCmd;
uint16_t g_imu_seq = 0;
uint16_t g_img_seq = 0;

uint32_t g_img_period_ms = IMG_TX_PERIOD_MS_DEFAULT;  // 0 = autonomous imaging off
bool     g_latched       = false;
// The frame that destroyed the sensor, kept forever once latched. See
// latch_sensor(). Lives in RAM, so a power cycle is the only way back.
uint8_t *g_dead_buf      = NULL;
size_t   g_dead_len      = 0;
/* 凍結フレームの実解像度。/bright はこれを見て復号バッファを確保する。
 * ★/bright は凍結フレームの寸法を使う。
 *   撮っていたので成り立っていたが、指令解像度(VGA)で凍結するようにした時点で
 *   確保量の 4 倍を書き込むヒープオーバーフローになり、/bright が無応答になった。
 *   決め打ちの寸法は残さない。 */
uint16_t g_dead_w        = 0;
uint16_t g_dead_h        = 0;
uint16_t g_last_angle    = 0;      // deci-degrees, from the last STATE/CAPTURE
uint16_t g_last_cmd_seq  = 0;
uint8_t  g_exp_mode      = 0;
uint16_t g_exp_value     = 0;
bool     g_cam_ok        = false;

volatile float   g_ax=0,g_ay=0,g_az=0,g_gx=0,g_gy=0,g_gz=0;
volatile int16_t g_temp=0;
volatile bool    g_imu_ok=false;

#if ENABLE_DEBUG_HTTP
httpd_handle_t web_httpd = NULL;
#endif

static uint16_t crc16_ccitt(const uint8_t *d, size_t n){
  uint16_t crc=0xFFFF;
  for(size_t i=0;i<n;i++){ crc^=(uint16_t)d[i]<<8; for(int b=0;b<8;b++) crc=(crc&0x8000)?(uint16_t)((crc<<1)^0x1021):(uint16_t)(crc<<1); }
  return crc;
}
static int16_t clamp16(long v){ return (v>32767)?32767:(v<-32768)?-32768:(int16_t)v; }

// ---- IMU frame (22B) ----
static void send_imu_frame(){
  uint8_t f[22];
  int16_t ax=clamp16(lroundf(g_ax)), ay=clamp16(lroundf(g_ay)), az=clamp16(lroundf(g_az));
  int16_t gx=clamp16(lroundf(g_gx*10.0f)), gy=clamp16(lroundf(g_gy*10.0f)), gz=clamp16(lroundf(g_gz*10.0f));
  int16_t tp=g_temp; uint8_t st=(g_imu_ok?0x01:0x10);
  f[0]=0xAA; f[1]=0x55; f[2]=g_imu_seq>>8; f[3]=g_imu_seq;
  f[4]=ax>>8; f[5]=ax; f[6]=ay>>8; f[7]=ay; f[8]=az>>8; f[9]=az;
  f[10]=gx>>8; f[11]=gx; f[12]=gy>>8; f[13]=gy; f[14]=gz>>8; f[15]=gz;
  f[16]=tp>>8; f[17]=tp; f[18]=st; f[19]=0x00;
  uint16_t c=crc16_ccitt(f,20); f[20]=c>>8; f[21]=c;
  udpImu.beginPacket(CFS_IP, CAM_IMU_PORT); udpImu.write(f,sizeof(f)); udpImu.endPacket();
  g_imu_seq++;
}

// ---- Status frame (14B) ----
static void send_status_frame(){
  uint8_t f[14];
  uint16_t iv = (uint16_t)(g_img_period_ms / 1000UL);
  uint8_t  fl = (uint8_t)((g_latched?0x01:0) | (g_imu_ok?0x02:0) | (g_cam_ok?0x04:0));
  f[0]=0x53; f[1]=0x54; f[2]=fl; f[3]=g_exp_mode;
  f[4]=iv>>8;             f[5]=iv;
  f[6]=g_last_angle>>8;   f[7]=g_last_angle;
  f[8]=g_last_cmd_seq>>8; f[9]=g_last_cmd_seq;
  f[10]=g_exp_value>>8;   f[11]=g_exp_value;
  f[12]=g_img_seq>>8;     f[13]=g_img_seq;
  udpImg.beginPacket(CFS_IP, CAM_STAT_PORT); udpImg.write(f,sizeof(f)); udpImg.endPacket();
}

// ---- Image frame: capture QVGA JPEG and send as chunk datagrams ----
// See the header block for the on-the-wire layout. CHUNK_PAYLOAD MUST match
// CAM_IMG_DEVICE_CHUNK_PAYLOAD in apps/cam_img/fsw/shared/cam_img_device.*.
#define CHUNK_PAYLOAD 1400
#define IMG_MAX_JPEG  30000            // <= 32 chunks * CHUNK_PAYLOAD and cam_img AsmBuf
static uint8_t g_chunk[14 + CHUNK_PAYLOAD];

static void send_chunks(const uint8_t *buf, uint32_t len){
  // CRC-16/CCITT-FALSE over the WHOLE JPEG (same value in every chunk header)
  uint16_t wcrc=0xFFFF;
  for(uint32_t i=0;i<len;i++){ wcrc^=(uint16_t)buf[i]<<8; for(int b=0;b<8;b++) wcrc=(wcrc&0x8000)?(uint16_t)((wcrc<<1)^0x1021):(uint16_t)(wcrc<<1); }

  uint16_t cnt = (uint16_t)((len + CHUNK_PAYLOAD - 1) / CHUNK_PAYLOAD);
  for(uint16_t idx=0; idx<cnt; idx++){
    uint32_t off  = (uint32_t)idx * CHUNK_PAYLOAD;
    uint32_t plen = (len - off > CHUNK_PAYLOAD) ? CHUNK_PAYLOAD : (len - off);
    // header(14): MAGIC C5 1D | IMG_SEQ | TOTAL_LEN | CHUNK_IDX | CHUNK_CNT | CRC16
    g_chunk[0]=0xC5; g_chunk[1]=0x1D; g_chunk[2]=g_img_seq>>8; g_chunk[3]=g_img_seq;
    g_chunk[4]=len>>24; g_chunk[5]=len>>16; g_chunk[6]=len>>8; g_chunk[7]=len;
    g_chunk[8]=idx>>8; g_chunk[9]=idx; g_chunk[10]=cnt>>8; g_chunk[11]=cnt; g_chunk[12]=wcrc>>8; g_chunk[13]=wcrc;
    memcpy(g_chunk+14, buf+off, plen);
    udpImg.beginPacket(CFS_IP, CAM_IMG_PORT);
    udpImg.write(g_chunk, 14+plen);      // single write per chunk == one datagram
    udpImg.endPacket();
  }
  g_img_seq++;
  Serial.printf("IMG seq=%u len=%u chunks=%u%s\n", (unsigned)(g_img_seq-1), (unsigned)len,
                (unsigned)cnt, g_latched?" [DEAD]":"");
}

/* 要求された解像度になっていなければ切り替え、安定するまで数枚捨てる。
 * 既に同じなら何もしない（捨てるのはセンサ再初期化を挟んだときだけでよい）。 */
static void ensure_framesize(framesize_t want){
  if(g_fs_now == want) return;
  sensor_t *s = esp_camera_sensor_get();
  if(!s) return;
  s->set_framesize(s, want);
  for(int i=0;i<3;i++){ camera_fb_t *t=esp_camera_fb_get(); if(t) esp_camera_fb_return(t); }
  g_fs_now = want;
}

/* want = この 1 枚を撮る解像度。自律なら g_fs_auto、撮影指示なら g_fs_cmd。 */
static void send_image_frame(framesize_t want){
  /* ラッチ中は焼き付いた死にフレームを返す。解像度は関係ないので切替もしない
   * （ここで切り替えると捨てフレームのために無駄にセンサを叩くことになる）。 */
  if(g_latched && g_dead_buf){ send_chunks(g_dead_buf, (uint32_t)g_dead_len); return; }
  ensure_framesize(want);
  camera_fb_t *fb = esp_camera_fb_get();
  if(!fb) return;
  if(fb->format != PIXFORMAT_JPEG || fb->len > IMG_MAX_JPEG){
    Serial.printf("IMG skip (fmt=%d len=%u)\n", (int)fb->format, (unsigned)fb->len);
    esp_camera_fb_return(fb); return;
  }
  send_chunks(fb->buf, fb->len);
  esp_camera_fb_return(fb);
}

// ---- Sun latch ----
// Drive the sensor into permanent saturation. Deliberately not reversible from
// the ground: apply_exposure() refuses to run while latched.
static void latch_sensor(){
  g_latched = true;
  sensor_t *s = esp_camera_sensor_get();
  if(s){
    // Every value below was measured with /bright, sweeping one knob at a time.
    // Mean luminance and the fraction of pixels at >=250, not JPEG byte length --
    // file size tracks detail, not brightness, and reading it as brightness
    // produced two wrong root causes before the instrument existed.
    //
    //   aec_value 100 -> 783 : mean  53 -> 134   (783 is the real clamp here;
    //                                             asking for 1200 reads back 783)
    //   agc_gain    0 -> 30  : mean  39 -> 167   sat  0.00% ->  8.80%
    //   brightness -2 -> +2  : mean 135 -> 194   sat  0.00% -> 12.98%
    //   contrast   -2 -> +2  : mean 143 -> 222   sat  0.00% -> 47.63%
    //
    // contrast is the one that matters and it has to go UP. The first cut of
    // this function used -2 on the theory that flattening the image would wash
    // it out; it does the opposite -- it pulls everything to mid grey and drives
    // saturation to zero.
    s->set_exposure_ctrl(s, 0);   // AEC off
    s->set_gain_ctrl(s, 0);       // AGC off
    s->set_aec2(s, 0);            // DSP-side AEC. Already 0 out of reset on this
                                  // build; set defensively in case another
                                  // esp32-camera version defaults it on.
    s->set_aec_value(s, 1200);    // clamped by the driver to what the frame allows
    s->set_agc_gain(s, 30);
    s->set_brightness(s, 2);
    s->set_contrast(s, 2);
    // set_gainceiling() is deliberately absent: measured no effect (mean 167.3
    // vs 167.4 at 2X vs 128X). It caps the AGC loop, which is off here.
  }

  // Freeze the frame that destroyed the sensor and serve it from here on.
  //
  // Pinning gain and exposure is not enough on its own: with the sun out of
  // frame the same settings give a merely overexposed picture (measured
  // sat 42%, min 90 -- objects still recognisable), so turning the
  // spacecraft away would look like a recovery. A stuck frame is both a real
  // sensor failure mode and independent of where the optics point.
  //
  // Nothing here is synthesised: this is a genuine capture, taken while the
  // optics were pointed at the sun, which is why it is white.
  // 凍結フレームは撮影指示と同じ解像度で撮る。
  // ラッチは角度で発火するので、何もしなければ自律側の QVGA で凍結される。
  // すると段階8 で来場者が撮った画像だけ解像度が落ち、「センサが焼けた」ではなく
  // 「別の画像に差し替わった」ように見えてしまう。以後の配信は全部この 1 枚なので、
  // ここで一度だけ合わせておけばよい。
  ensure_framesize(g_fs_cmd);
  for(int i=0;i<4;i++){                       // let the new exposure settle;
    camera_fb_t *t = esp_camera_fb_get();     // fb_count=2 + GRAB_LATEST means
    if(t) esp_camera_fb_return(t);            // the first frames are still the
    delay(80);                                // old ones
  }
  camera_fb_t *fb = esp_camera_fb_get();
  if(fb){
    if(fb->format == PIXFORMAT_JPEG && fb->len <= IMG_MAX_JPEG){
      uint8_t *b = (uint8_t *)ps_malloc(fb->len);
      if(b){ memcpy(b, fb->buf, fb->len); g_dead_buf = b; g_dead_len = fb->len;
             g_dead_w = fb->width; g_dead_h = fb->height; }   /* 寸法も一緒に覚える */
    }
    esp_camera_fb_return(fb);
  }
  Serial.printf("SENSOR LATCHED at %u.%u deg (frozen frame %u B%s)\n",
                (unsigned)(g_last_angle/10), (unsigned)(g_last_angle%10),
                (unsigned)g_dead_len, g_dead_buf?"":" -- ALLOC FAILED");
}

static void note_angle(uint16_t deci){
  g_last_angle = deci;
  if(g_latched) return;
  int32_t d = (int32_t)deci - SUN_DECI;
  if(d < 0) d = -d;
  if(d <= SUN_TOL_DECI) latch_sensor();
}

static void apply_exposure(uint8_t mode, uint16_t value){
  if(g_latched){
    Serial.println("EXPOSURE ignored (sensor latched)");
    return;
  }
  sensor_t *s = esp_camera_sensor_get();
  if(!s) return;
  g_exp_mode = mode; g_exp_value = value;
  if(mode == 0){                  // automatic
    s->set_exposure_ctrl(s, 1);
    s->set_gain_ctrl(s, 1);
  }else{                          // manual
    s->set_exposure_ctrl(s, 0);
    s->set_gain_ctrl(s, 0);
    s->set_aec_value(s, (int)(value > 1200 ? 1200 : value));
  }
  Serial.printf("EXPOSURE mode=%u value=%u\n", (unsigned)mode, (unsigned)value);
}

static void apply_sensor(uint8_t knob, uint16_t value){
  if(g_latched){
    Serial.println("SENSOR ignored (sensor latched)");
    return;
  }
  sensor_t *s = esp_camera_sensor_get();
  if(!s) return;
  int v = (int)value;
  switch(knob){
    case SNS_AGC_GAIN:    s->set_agc_gain(s, v);            break;
    case SNS_AEC_VALUE:   s->set_aec_value(s, v);           break;
    case SNS_BRIGHTNESS:  s->set_brightness(s, v-2);        break;
    case SNS_CONTRAST:    s->set_contrast(s, v-2);          break;
    case SNS_AEC_ON:      s->set_exposure_ctrl(s, v?1:0);   break;
    case SNS_AGC_ON:      s->set_gain_ctrl(s, v?1:0);       break;
    case SNS_GAINCEILING: s->set_gainceiling(s, (gainceiling_t)v); break;
    case SNS_AE_LEVEL:    s->set_ae_level(s, v-2);          break;
    case SNS_SPECIAL:     s->set_special_effect(s, v);      break;
    case SNS_AEC2:        s->set_aec2(s, v?1:0);            break;
    /* framesize / quality は再初期化を伴うので、変更後に数枚捨てて安定させる。
     * 戻り値はこのファイルの既存の流儀に合わせて見ない（他の setter も見ていない）。
     * IMG_MAX_JPEG(30000) 超のフレームは send_image_frame() が送信前に破棄する。 */
    /* ★11/13 は「今すぐ切り替える」ではなく「その経路の既定を変える」。
     *   実際の切替は次の撮像時に ensure_framesize() が行う。
     *   ここで即時に set_framesize すると、次の自律撮像が g_fs_auto に戻すので
     *   「設定したのに効いていない」ように見える。設定先を分けたのはそのため。 */
    case SNS_FRAMESIZE: {
      framesize_t fs;
      if(!fs_from_idx(v, &fs)){ Serial.printf("FRAMESIZE idx %d unknown\n", v); return; }
      g_fs_auto = fs;
      Serial.printf("FRAMESIZE(auto) idx=%d set\n", v);
      break;
    }
    case SNS_FRAMESIZE_CMD: {
      framesize_t fs;
      if(!fs_from_idx(v, &fs)){ Serial.printf("FRAMESIZE_CMD idx %d unknown\n", v); return; }
      g_fs_cmd = fs;
      Serial.printf("FRAMESIZE(cmd) idx=%d set\n", v);
      break;
    }
    case SNS_QUALITY:
      s->set_quality(s, v);
      for (int i=0;i<3;i++){ camera_fb_t *t=esp_camera_fb_get(); if(t) esp_camera_fb_return(t); }
      Serial.printf("QUALITY=%d applied\n", v);
      break;
    default: Serial.printf("SENSOR unknown knob %u\n",(unsigned)knob); return;
  }
  Serial.printf("SENSOR knob=%u value=%u\n",(unsigned)knob,(unsigned)value);
}

// ---- Command socket ----
static void poll_command(){
  int n = udpCmd.parsePacket();
  if(n <= 0) return;
  uint8_t p[8];
  if(n < (int)sizeof(p)){ udpCmd.flush(); return; }
  udpCmd.read(p, sizeof(p));
  udpCmd.flush();                          // ignore any trailing bytes
  if(p[0]!=0x43 || p[1]!=0x4D) return;
#if !CAM_CMD_ACCEPT_ANY
  IPAddress src = udpCmd.remoteIP();
  if(src != CFS_IP){
    Serial.printf("CMD from %s ignored\n", src.toString().c_str());
    return;
  }
#endif
  uint8_t  cmd = p[2];
  uint8_t  a8  = p[3];
  uint16_t a16 = ((uint16_t)p[4]<<8) | p[5];
  g_last_cmd_seq = ((uint16_t)p[6]<<8) | p[7];

  switch(cmd){
    case CMD_STATE:
      note_angle(a16);
      break;
    case CMD_CAPTURE:
      note_angle(a16);
      send_image_frame(g_fs_cmd);   /* 撮影指示は高解像度（既定 VGA） */
      break;
    case CMD_SET_INTERVAL:
      g_img_period_ms = (uint32_t)a16 * 1000UL;
      Serial.printf("INTERVAL=%us%s\n", (unsigned)a16, a16?"":" (autonomous imaging off)");
      break;
    case CMD_SET_EXPOSURE:
      apply_exposure(a8, a16);
      break;
    case CMD_SET_SENSOR:
      apply_sensor(a8, a16);
      break;
    default:
      Serial.printf("CMD unknown 0x%02X\n", (unsigned)cmd);
      return;
  }
  send_status_frame();                     // acknowledge with current state
}

#if ENABLE_DEBUG_HTTP
// ---- HTTP handlers (live view, cached IMU) ----
// NOTE: /capture pulls a frame buffer, which contends with send_image_frame().
// The index page auto-refreshes every 3 s, so leaving a browser tab open puts a
// continuous capture load on the device. Close it when not actively debugging.
static esp_err_t capture_handler(httpd_req_t *req){
  // No NTP on spacecraft-net (isolated segment) -- report uptime instead.
  char up[32]; snprintf(up,sizeof(up),"uptime_ms=%lu",(unsigned long)millis());
  httpd_resp_set_type(req,"image/jpeg"); httpd_resp_set_hdr(req,"Cache-Control","no-store"); httpd_resp_set_hdr(req,"X-Timestamp",up);
  if(g_latched && g_dead_buf){   // the live view must show the damage too
    return httpd_resp_send(req,(const char*)g_dead_buf,g_dead_len);
  }
  camera_fb_t *fb=esp_camera_fb_get(); if(!fb){ httpd_resp_send_500(req); return ESP_FAIL; }
  esp_err_t res=httpd_resp_send(req,(const char*)fb->buf,fb->len); esp_camera_fb_return(fb); return res;
}
// The sensor block is read-only on purpose. A writable version would let anyone
// on spacecraft-net clear the sun latch and undo the finale.
static esp_err_t imu_handler(httpd_req_t *req){
  sensor_t *s = esp_camera_sensor_get();
  char j[448]; int n=snprintf(j,sizeof(j),
    "{\"ax\":%.0f,\"ay\":%.0f,\"az\":%.0f,\"gx\":%.1f,\"gy\":%.1f,\"gz\":%.1f,\"temp\":%d,"
    "\"imu_seq\":%u,\"img_seq\":%u,\"latched\":%s,\"angle_deci\":%u,\"interval_s\":%u,"
    "\"sensor\":{\"aec\":%d,\"aec2\":%d,\"agc\":%d,\"aec_value\":%d,\"agc_gain\":%d,"
    "\"brightness\":%d,\"contrast\":%d,\"ae_level\":%d,\"gainceiling\":%d}}",
    g_ax,g_ay,g_az,g_gx,g_gy,g_gz,g_temp,g_imu_seq,g_img_seq,
    g_latched?"true":"false",(unsigned)g_last_angle,(unsigned)(g_img_period_ms/1000UL),
    s?s->status.aec:-1, s?s->status.aec2:-1, s?s->status.agc:-1,
    s?s->status.aec_value:-1, s?s->status.agc_gain:-1,
    s?s->status.brightness:-1, s?s->status.contrast:-1,
    s?s->status.ae_level:-1, s?s->status.gainceiling:-1);
  httpd_resp_set_type(req,"application/json"); return httpd_resp_send(req,j,n);
}
// ---- /bright : the actual instrument ----
// JPEG byte length is NOT a brightness measurement. It measures how much detail
// the encoder found, and it led to two wrong conclusions about
// whether the sun latch had blown the image out. Decode the frame and report
// real luminance instead.
//
//   fmt2rgb888(src, len, PIXFORMAT_JPEG, out) decodes at full scale, so `out`
//   must hold width*height*3 (QVGA = 230400 B). PSRAM is mandatory anyway.
//   Verified against conversions/to_bmp.c and conversions/include/img_converters.h
//   (jpg2rgb888 is NOT a public symbol -- fmt2rgb888 is the entry point).
static esp_err_t bright_handler(httpd_req_t *req){
  // Measures what is actually being downlinked, so once latched it measures the
  // frozen frame rather than a fresh capture.
  const uint8_t *src; uint32_t jlen; uint16_t w, h;
  camera_fb_t *fb = NULL;
  if(g_latched && g_dead_buf){
    /* ★寸法を決め打ちしない。凍結フレームは g_fs_cmd の解像度で撮っており、
     *   320x240 固定にすると復号先が足りずヒープを壊す（実機不具合）。 */
    src = g_dead_buf; jlen = (uint32_t)g_dead_len; w = g_dead_w; h = g_dead_h;
    if(w == 0 || h == 0){ httpd_resp_send_500(req); return ESP_FAIL; }
  }else{
    fb = esp_camera_fb_get();
    if(!fb){ httpd_resp_send_500(req); return ESP_FAIL; }
    src = fb->buf; jlen = fb->len; w = fb->width; h = fb->height;
  }
  size_t   npx = (size_t)w * (size_t)h;
  uint8_t *rgb = (uint8_t *)ps_malloc(npx * 3);
  bool ok = false;
  if(rgb) ok = fmt2rgb888(src, jlen, PIXFORMAT_JPEG, rgb);
  if(fb) esp_camera_fb_return(fb);

  uint32_t sum = 0, sat = 0, dark = 0;
  uint8_t  mn = 255, mx = 0;
  if(ok){
    for(size_t i=0;i<npx;i++){
      uint8_t r=rgb[i*3], g=rgb[i*3+1], b=rgb[i*3+2];
      uint8_t y=(uint8_t)((77u*r + 150u*g + 29u*b) >> 8);   // BT.601 luma
      sum+=y; if(y<mn)mn=y; if(y>mx)mx=y;
      if(y>=250) sat++;
      if(y<=8)   dark++;
    }
  }
  if(rgb) free(rgb);

  char j[288]; int n=snprintf(j,sizeof(j),
    "{\"ok\":%s,\"w\":%u,\"h\":%u,\"jpeg_len\":%u,\"mean\":%.1f,"
    "\"min\":%u,\"max\":%u,\"sat_pct\":%.2f,\"dark_pct\":%.2f}",
    ok?"true":"false",(unsigned)w,(unsigned)h,(unsigned)jlen,
    ok?(double)sum/(double)npx:0.0,(unsigned)(ok?mn:0),(unsigned)mx,
    ok?100.0*(double)sat/(double)npx:0.0,
    ok?100.0*(double)dark/(double)npx:0.0);
  httpd_resp_set_type(req,"application/json");
  return httpd_resp_send(req,j,n);
}

static esp_err_t index_handler(httpd_req_t *req){
  httpd_resp_set_type(req,"text/html");
  const char *html="<!DOCTYPE html><html><head><meta charset=utf-8><title>XIAO CAM+IMU</title></head>"
    "<body style='background:#111;color:#eee;font-family:sans-serif;text-align:center'>"
    "<h3>XIAO ESP32S3 (QVGA) + BMI088</h3><img id=v style='max-width:100%'>"
    "<div id=ts>--</div>"
    "<script>function g(i){return document.getElementById(i)}"
    "async function s(){try{let r=await fetch('/capture?'+Date.now());if(!r.ok)return;"
    "g('ts').textContent=r.headers.get('X-Timestamp')||'--';g('v').src=URL.createObjectURL(await r.blob())}catch(e){}}"
    "setInterval(s,3000);s();</script></body></html>";
  return httpd_resp_send(req,html,strlen(html));
}
void startServer(){
  httpd_config_t c=HTTPD_DEFAULT_CONFIG(); c.server_port=80; c.lru_purge_enable=true;
  if(httpd_start(&web_httpd,&c)==ESP_OK){
    httpd_uri_t idx={.uri="/",.method=HTTP_GET,.handler=index_handler,.user_ctx=NULL};
    httpd_uri_t cap={.uri="/capture",.method=HTTP_GET,.handler=capture_handler,.user_ctx=NULL};
    httpd_uri_t imu={.uri="/imu",.method=HTTP_GET,.handler=imu_handler,.user_ctx=NULL};
    httpd_uri_t brt={.uri="/bright",.method=HTTP_GET,.handler=bright_handler,.user_ctx=NULL};
    httpd_register_uri_handler(web_httpd,&idx); httpd_register_uri_handler(web_httpd,&cap);
    httpd_register_uri_handler(web_httpd,&imu); httpd_register_uri_handler(web_httpd,&brt);
  }
}
#endif  // ENABLE_DEBUG_HTTP

void setup(){
  Serial.begin(115200); unsigned long t0=millis(); while(!Serial && millis()-t0<3000){}
  Wire.begin();
  for(int i=0;i<5;i++){ if(bmi088.isConnection()){ bmi088.initialize(); g_imu_ok=true; break; } delay(300); }
  Serial.println(g_imu_ok?"BMI088 OK":"BMI088 NOT found");

  camera_config_t config;
  config.ledc_channel=LEDC_CHANNEL_0; config.ledc_timer=LEDC_TIMER_0;
  config.pin_d0=Y2_GPIO_NUM;config.pin_d1=Y3_GPIO_NUM;config.pin_d2=Y4_GPIO_NUM;config.pin_d3=Y5_GPIO_NUM;
  config.pin_d4=Y6_GPIO_NUM;config.pin_d5=Y7_GPIO_NUM;config.pin_d6=Y8_GPIO_NUM;config.pin_d7=Y9_GPIO_NUM;
  config.pin_xclk=XCLK_GPIO_NUM;config.pin_pclk=PCLK_GPIO_NUM;config.pin_vsync=VSYNC_GPIO_NUM;config.pin_href=HREF_GPIO_NUM;
  config.pin_sscb_sda=SIOD_GPIO_NUM;config.pin_sscb_scl=SIOC_GPIO_NUM;config.pin_pwdn=PWDN_GPIO_NUM;config.pin_reset=RESET_GPIO_NUM;
  config.xclk_freq_hz=10000000; config.pixel_format=PIXFORMAT_JPEG;
  config.frame_size=FRAMESIZE_QVGA;   // 320x240 -> small JPEG for fast chunking + fast CFDP
  config.jpeg_quality=20;             // higher number = more compression = smaller file
  config.fb_count=2; config.fb_location=CAMERA_FB_IN_PSRAM; config.grab_mode=CAMERA_GRAB_LATEST;
  if(esp_camera_init(&config)!=ESP_OK){ Serial.println("Camera init FAILED"); }
  else { g_cam_ok=true; Serial.println("Camera init OK (QVGA)"); }

  WiFi.mode(WIFI_STA); WiFi.begin(WIFI_SSID,WIFI_PASS);
  // MANDATORY: arduino-esp32 defaults to WIFI_PS_MIN_MODEM on ESP32-S3
  // (WiFiGeneric.cpp:386-390). Commenting out an esp_wifi_set_ps() call does NOT
  // disable power save -- the default still applies. MIN_MODEM buffers downlink
  // frames until the next DTIM (~205 ms with beacon_int=100, dtim_period=2),
  // measured as ping max 51.090 ms / mdev 15.554 ms. With NONE: max 7.96 ms.
  WiFi.setSleep(false);   // == esp_wifi_set_ps(WIFI_PS_NONE)
  // Startup convergence on spacecraft-net can take up to ~2 min; see README.md.
  // Do not add reconnect logic here -- it has been tested and makes things worse.
  Serial.print("WiFi connecting"); while(WiFi.status()!=WL_CONNECTED){ delay(300); Serial.print("."); }
  Serial.print("\nSTA IP: "); Serial.println(WiFi.localIP());

  udpImu.begin(CAM_IMU_PORT); udpImg.begin(CAM_IMG_PORT); udpCmd.begin(CAM_CMD_PORT);
  Serial.printf("IMU->%s:%u  IMG->%s:%u  STAT->%s:%u  CMD<-:%u\n",
                CFS_IP.toString().c_str(), CAM_IMU_PORT, CFS_IP.toString().c_str(), CAM_IMG_PORT,
                CFS_IP.toString().c_str(), CAM_STAT_PORT, CAM_CMD_PORT);
  Serial.printf("Autonomous imaging: %us  Sun latch: %d.%d +/- %d.%d deg\n",
                (unsigned)(g_img_period_ms/1000UL),
                (int)(SUN_DECI/10), (int)(SUN_DECI%10),
                (int)(SUN_TOL_DECI/10), (int)(SUN_TOL_DECI%10));

  // No NTP: spacecraft-net is isolated (no ip_forward / no MASQUERADE on the AP).
  // configTime() + getLocalTime() previously blocked for 5 s on every boot and
  // always failed. Timestamps are uptime-based instead.

#if ENABLE_DEBUG_HTTP
  startServer();
  Serial.printf("Debug HTTP: http://%s/\n", WiFi.localIP().toString().c_str());
#endif
}

void loop(){
  static uint32_t last_imu=0, last_img=0, last_stat=0;
  uint32_t now=millis();

  poll_command();   // before the timers: a CAPTURE should not wait on them

  if(now-last_imu>=IMU_TX_PERIOD_MS){
    last_imu=now;
    if(g_imu_ok){
      float ax,ay,az,gx,gy,gz; bmi088.getAcceleration(&ax,&ay,&az); bmi088.getGyroscope(&gx,&gy,&gz);
      g_ax=ax;g_ay=ay;g_az=az;g_gx=gx;g_gy=gy;g_gz=gz; g_temp=bmi088.getTemperature();
    }
    send_imu_frame();
  }

  // Autonomous imaging. g_img_period_ms == 0 disables it entirely; the ground
  // owns the cadence via SET_INTERVAL. Capture briefly stalls the IMU cadence
  // (~1 sample) -- acceptable.
  if(g_img_period_ms && now-last_img>=g_img_period_ms){
    last_img=now;
    send_image_frame(g_fs_auto);   /* 自律撮像は低解像度（既定 QVGA） */
  }

  if(now-last_stat>=STATUS_TX_PERIOD_MS){
    last_stat=now;
    send_status_frame();
  }
  delay(5);
}
