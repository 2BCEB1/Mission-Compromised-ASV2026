/* =============================================================================
 * ADCS_ESP (ROT_ESP) firmware
 * ESP32-WROOM-32 + PCA9685(0x40) + DS3115MG servo
 *
 * Network:
 *   ADCS_ESP 192.168.50.18 / AP 192.168.50.1 / cFS 192.168.50.16
 *   UDP command listen 8500 / telemetry to cFS:8501
 *
 * Wire protocol (big-endian, CRC-16/CCITT-FALSE):
 *   Command (ROT_IF->ESP, 12B): SYNC(AA55) SEQ(2) CMD(1) ANGLE(2) RATE(2) RSV(1) CRC16(2)
 *   Telemetry (ESP->ROT_IF, 10B): SYNC(AA55) LAST_SEQ(2) CUR_ANGLE(2) STATE(1) RSV(1) CRC16(2)
 *   CMD=1=SET_ANGLE. ANGLE/RATE use 0.1 units; RATE=0 means fastest.
 *
 * Servo:
 *   us = 450 + angle_deg * 10; safe range 450..2250 us.
 *   pwm.setOscillatorFrequency(27000000) is required.
 *   Wiring: G21->SDA, G22->SCL, 3V3->VCC, GND common; servo power external 6V/3A.
 *
 * Dependencies: Arduino ESP32 core, Adafruit_PWMServoDriver.
 * ============================================================================= */

#include <WiFi.h>
#include <WiFiUdp.h>
#include <Wire.h>
#include <Adafruit_PWMServoDriver.h>

// --- 設定 ---
const char* SSID = "spacecraft-net";
const char* PASS = "CHANGE_ME_STRONG";
IPAddress   PI_IP(192,168,50,16);      // cFS(flight-host) — telemetry destination
const uint16_t CMD_PORT = 8500;        // ここで待受(ROT_IF→ESP)
const uint16_t TLM_PORT = 8501;        // 送信先(ESP→ROT_IF)

Adafruit_PWMServoDriver pwm = Adafruit_PWMServoDriver(0x40);
WiFiUDP udp;
uint16_t curAngle = 0;                 // 0.1度単位。現在角(テレメトリ用, 初期0.0°)
uint16_t lastSeq  = 0;
uint8_t  state    = 0;

// ---- レート制御(非ブロック) ----
const uint16_t STEP_MS   = 50;         // ステッパ更新間隔(20Hz)
const uint16_t SETTLE_MS = 300;        // 到達後、脱力前の保持時間
float    curDeg    = 0.0;              // 現在角(度)
float    targetDeg = 0.0;              // 目標角(度)
uint16_t targetRateDeci = 0;           // 目標角速度(0.1°/秒, 0=最速)
uint8_t  moveState = 0;                // 0=idle,1=moving,2=settle
unsigned long tMark = 0;

// ===== サーボ駆動: 検証済みコード（そのまま採用）=====
const uint16_t US_AT_0DEG = 450;       // 0°のµs
const float    US_PER_DEG = 10.0;      // 1°あたりµs
const float    MAX_DEG    = 180.0;
const uint16_t SAFE_MIN   = 450;
const uint16_t SAFE_MAX   = 2250;
uint16_t lastUs = 450;                 // 直前µs(0°=450 から開始)

void setAll(uint16_t us){ for(uint8_t c=0;c<16;c++) pwm.writeMicroseconds(c,us); }  // 全16ch
void releaseAll(){ for(uint8_t c=0;c<16;c++) pwm.setPWM(c,0,0); }                    // 脱力
uint16_t angleToUs(float deg){
  if(deg<0) deg=0; if(deg>MAX_DEG) deg=MAX_DEG;
  long us = US_AT_0DEG + (long)(deg*US_PER_DEG + 0.5);
  if(us<SAFE_MIN) us=SAFE_MIN; if(us>SAFE_MAX) us=SAFE_MAX;
  return (uint16_t)us;
}
void setAngle(float deg){              // 指定角へ→動き切ったら脱力（移動量比例待ち）
  uint16_t us = angleToUs(deg);
  uint16_t diff = (us>lastUs)?(us-lastUs):(lastUs-us);
  uint16_t wait = 300 + diff/2; if(wait>1500) wait=1500;
  setAll(us); delay(wait); releaseAll();
  lastUs = us;
}
// =====================================================

// --- CRC-16/CCITT (両側で同一実装にすること) ---
uint16_t crc16(const uint8_t* d, size_t n){
  uint16_t crc = 0xFFFF;
  for (size_t i=0;i<n;i++){ crc ^= (uint16_t)d[i]<<8;
    for (int b=0;b<8;b++) crc = (crc&0x8000)?(crc<<1)^0x1021:(crc<<1); }
  return crc;
}

void setup(){
  Serial.begin(115200);
  Wire.begin(21,22);
  pwm.begin();
  pwm.setOscillatorFrequency(27000000);    // ← 無いと 50Hz にならずサーボが動かない
  pwm.setPWMFreq(50);
  delay(10);
  WiFi.mode(WIFI_STA); WiFi.begin(SSID, PASS);
  Serial.print("WiFi connecting");
  while (WiFi.status()!=WL_CONNECTED){ delay(200); Serial.print('.'); }
  WiFi.setSleep(false);                     // 省電力OFF（DTIM 遅延回避・CAM_ESP と同方針）
  Serial.print("\nWiFi connected. IP: ");
  Serial.println(WiFi.localIP());          // 期待値 192.168.50.18（AP 静的リース）
  udp.begin(CMD_PORT);
  Serial.printf("UDP listen=%u  TLM->%s:%u\n", CMD_PORT, PI_IP.toString().c_str(), TLM_PORT);
  setAngle(0);                             // 0°へ。curAngle=0 と一致
  state = 0x02|0x04;                       // arrived|released
}

unsigned long lastTlm = 0;
void loop(){
  // 受信: コマンドフレーム(12バイト)
  int sz = udp.parsePacket();
  if (sz >= 12){
    uint8_t buf[12]; udp.read(buf, 12);
    if (buf[0]==0xAA && buf[1]==0x55 && ((buf[10]<<8)|buf[11])==crc16(buf,10)){
      uint16_t seq = (buf[2]<<8)|buf[3];
      uint8_t  cmd = buf[4];
      uint16_t ang = (buf[5]<<8)|buf[6];             // 目標角 0.1度(0-1800)
      uint16_t rate= (buf[7]<<8)|buf[8];             // 角速度 0.1°/秒(0=最速)
      if (cmd==1 && ang<=1800){                      // SET_ANGLE(冪等: 目標を更新するだけ)
        lastSeq = seq;
        targetDeg = ang / 10.0f;
        targetRateDeci = rate;
        moveState = 1; tMark = millis();             // moving 開始(移動中の再指定も追従)
        state = 0x08|0x01;                           // powered|moving
      }
    }
  }

  // 非ブロック・レート制御ステッパ
  unsigned long now = millis();
  if (moveState==1 && now - tMark >= STEP_MS){
    tMark = now;
    float remaining = targetDeg - curDeg;
    float stepDeg = (targetRateDeci==0) ? fabs(remaining)                  // 0=最速: 一気
                                        : (targetRateDeci/10.0f)*(STEP_MS/1000.0f);
    if (fabs(remaining) <= stepDeg){
      curDeg = targetDeg; setAll(angleToUs(curDeg)); // 到達(通電のまま保持へ)
      moveState = 2; tMark = now;
    } else {
      curDeg += (remaining>0 ? stepDeg : -stepDeg);
      setAll(angleToUs(curDeg));                      // 中間角(通電)
    }
    curAngle = (uint16_t)(curDeg*10 + 0.5f);          // テレメトリ用に現在角を更新
  } else if (moveState==2 && now - tMark >= SETTLE_MS){
    releaseAll(); moveState = 0;                      // 脱力
    state = 0x02|0x04;                                // arrived|released
  }

  // 送信: テレメトリ 10Hz(移動中も出続ける)
  if (now - lastTlm >= 100){
    lastTlm = now;
    uint8_t t[10] = {0xAA,0x55,
      (uint8_t)(lastSeq>>8),(uint8_t)lastSeq,
      (uint8_t)(curAngle>>8),(uint8_t)curAngle,
      state, 0x00, 0,0};
    uint16_t c = crc16(t,8); t[8]=c>>8; t[9]=c&0xFF;
    udp.beginPacket(PI_IP, TLM_PORT); udp.write(t,10); udp.endPacket();
  }
}
