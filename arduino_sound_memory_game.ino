/* ============================================================
   耳朵精準度測試遊戲 (Ear Pitch Accuracy Game)
   ============================================================ */

#include <math.h>

// ---------------- 腳位 ----------------
const uint8_t PIN_R      = 9;
const uint8_t PIN_G      = 10;
const uint8_t PIN_B      = 5;
const uint8_t PIN_BUZZER = 8;
const uint8_t PIN_BTN    = 2;
const uint8_t PIN_POT    = A0;

// ---------------- 遊戲參數 ----------------
const float FREQ_MIN   = 200.0;                 // 最低頻率 (Hz)
const float FREQ_MAX   = 800.0;                 // 最高頻率 (Hz)
const float FREQ_RATIO = FREQ_MAX / FREQ_MIN;   // = 4

const float CENTS_CLOSE = 40.0;    // 音分差在此內 => 綠色「接近」
const float CENTS_NEAR  = 120.0;   // 略高 / 略低的界線

// ---------------- 作弊提示 ----------------
// 進入「接近」區域時，白燈變暗一下
const uint8_t       CHEAT_DIM_LEVEL = 235;    // 變暗時的亮度 (0~255)
const unsigned long CHEAT_DIM_MS    = 50;   // 變暗持續時間 (毫秒)

// ---------------- 待機彩虹流光 ----------------
const float IDLE_HUE_SPEED  = 60.0;   // 色相流速（度/秒），轉一圈約 6 秒
const float IDLE_BRIGHTNESS = 0.1;    // 待機亮度（0~1，1 = 全亮）

// ---------------- 狀態 ----------------
float targetFreq = 0.0;
float userFreq   = 0.0;

// ============================================================
//  基礎工具
// ============================================================
void setColor(uint8_t r, uint8_t g, uint8_t b) {
  analogWrite(PIN_R, 255 - r);
  analogWrite(PIN_G, 255 - g);
  analogWrite(PIN_B, 255 - b);
}
void ledOff()            { setColor(0, 0, 0); }
void ledWhite(uint8_t v) { setColor(v, v, v); }

bool buttonDown() { return digitalRead(PIN_BTN) == LOW; }

// 等待「按下 -> 放開」的完整動作（待機時 LED 彩虹流光）
void waitForButton() {
  while (buttonDown())  { idleRainbow(); delay(5); }   // 確定目前是放開的
  while (!buttonDown()) { idleRainbow(); delay(5); }   // 等待按下
  while (buttonDown())  { idleRainbow(); delay(5); }   // 等待放開
  delay(30);                                           // 去彈跳
}

// HSV -> RGB  (h:0~360, s:0~1, v:0~1)
void setHSV(float h, float s, float v) {
  h = fmod(h, 360.0);
  if (h < 0) h += 360.0;

  float c = v * s;
  float x = c * (1.0 - fabs(fmod(h / 60.0, 2.0) - 1.0));
  float m = v - c;
  float r, g, b;

  if      (h <  60) { r = c; g = x; b = 0; }
  else if (h < 120) { r = x; g = c; b = 0; }
  else if (h < 180) { r = 0; g = c; b = x; }
  else if (h < 240) { r = 0; g = x; b = c; }
  else if (h < 300) { r = x; g = 0; b = c; }
  else              { r = c; g = 0; b = x; }

  setColor((uint8_t)((r + m) * 255.0),
           (uint8_t)((g + m) * 255.0),
           (uint8_t)((b + m) * 255.0));
}

// 待機彩虹流光：色相隨時間連續流動（不佔用額外狀態）
void idleRainbow() {
  float hue = fmod(millis() * (IDLE_HUE_SPEED / 1000.0), 360.0);
  setHSV(hue, 1.0, IDLE_BRIGHTNESS);   // 待機亮度
}

// 可變電阻 -> 頻率（對數映射，符合人耳聽感）
float potToFreq(int potVal) {
  float t = constrain(potVal, 0, 1023) / 1023.0;
  return FREQ_MIN * pow(FREQ_RATIO, t);
}

// 隨機目標頻率（對數均勻分佈）
float randomTargetFreq() {
  float t = random(0, 10000) / 10000.0;
  return FREQ_MIN * pow(FREQ_RATIO, t);
}

// ============================================================
//  音效
// ============================================================
// ---------------- 音效工具 ----------------
void playNote(float f, unsigned int ms) {
  tone(PIN_BUZZER, (unsigned int)f, ms);
  delay(ms + 20);
  noTone(PIN_BUZZER);
}

// 依區域播放不同音效
// zone: 0=接近 1=略高 2=太高 3=略低 4=太低
void playResultSound(uint8_t zone) {
  switch (zone) {
    case 0:  // 🟢 接近：明亮上行琶音（歡呼）
      playNote(784,  90);    // G5
      playNote(988,  90);    // B5
      playNote(1175, 200);   // D6 (拉長)
      break;

    case 1:  // 🟠 略高：平淡雙短音，微微下降
      playNote(660, 110);
      playNote(620, 160);
      break;

    case 2:  // 🔴 太高：下行三音（往下調）
      playNote(800,  90);
      playNote(600,  90);
      playNote(450, 200);
      break;

    case 3:  // 🩵 略低：平淡雙短音，微微上升
      playNote(620, 110);
      playNote(660, 160);
      break;

    case 4:  // 🔵 太低：低沉上行（往上調）
      playNote(450, 100);
      playNote(350, 100);   // 先下沉，強調「太低」
      playNote(550, 220);   // 再拉起 → 提示往上
      break;
  }
}

// ============================================================
//  階段 1：播放目標頻率（約 3 秒長音）+ 白光閃爍
// ============================================================
const unsigned long TARGET_TONE_MS = 3000;   // 長音長度（毫秒）
const unsigned long BLINK_PERIOD   = 700;    // 閃爍週期
const unsigned long BLINK_ON_MS    = 450;    // 每週期亮燈時間

void playTargetPhase() {
  targetFreq = randomTargetFreq();

  unsigned long start = millis();

  // 開始持續發聲（不帶 duration 的 tone 會一直響）
  tone(PIN_BUZZER, (unsigned int)targetFreq);

  while (millis() - start < TARGET_TONE_MS) {
    unsigned long t = millis() - start;

    if ((t % BLINK_PERIOD) < BLINK_ON_MS) {
      ledWhite(255);     // 白光閃爍
    } else {
      ledOff();
    }
    delay(10);
  }

  // 3 秒到 → 停止發聲、關燈
  noTone(PIN_BUZZER);
  ledOff();
  delay(300);
}

// ============================================================
//  階段 2：使用者用可變電阻輸入音高 + 白光長亮
// ============================================================
void getUserInputPhase() {
  ledWhite(255);

  int raw = analogRead(PIN_POT);
  unsigned long lastTone = 0;

  bool wasClose = false;              // 上一圈是否在「接近」區域
  bool dimming  = false;              // 是否正在變暗
  unsigned long dimStart = 0;         // 變暗開始時間

  while (true) {
    raw = (raw * 7 + analogRead(PIN_POT)) / 8;   // 簡易平滑濾波
    userFreq = potToFreq(raw);

    if (millis() - lastTone >= 20) {             // 避免過度重設 Timer
      tone(PIN_BUZZER, (unsigned int)userFreq);
      lastTone = millis();
    }

    // ---- 作弊提示：進入「接近」區域（綠色區）時白燈變暗 ----
    float cents   = 1200.0 * log(userFreq / targetFreq) / log(2.0);
    bool  isClose = (fabs(cents) <= CENTS_CLOSE);

    if (isClose && !wasClose) {                  // 剛進入 → 重新觸發變暗
      dimStart = millis();
      dimming  = true;
    }
    wasClose = isClose;

    if (dimming && millis() - dimStart >= CHEAT_DIM_MS) {
      dimming = false;                           // 時間到 → 恢復全亮
    }
    ledWhite(dimming ? CHEAT_DIM_LEVEL : 255);

    if (buttonDown()) break;
    delay(5);
  }

  noTone(PIN_BUZZER);
  while (buttonDown()) delay(5);   // 等放開
  ledOff();
}

// ============================================================
//  階段 3：彩虹燈閃爍 + 等待計分音效 (約 2 秒)
// ============================================================
// ============================================================
//  階段 3：彩虹燈隨音效跳色（不漸變）+ 等待計分音效 (約 2 秒)
// ============================================================
void rainbowFlash(unsigned long duration) {
  // 上行音階：A4 → A5（8 顆音）
  const float freqs[] = {440, 494, 554, 587, 659, 740, 831, 880};
  const uint8_t N = sizeof(freqs) / sizeof(freqs[0]);

  // 對應的 8 種顏色（Hue: 0~360），依序紅→橙→黃→綠→青→藍→紫→紅
  const float hues[] = {  0,  30,  60, 120, 180, 220, 280, 330 };

  const unsigned long step = duration / N;   // 2000/8 = 250ms

  unsigned long start = millis();
  uint8_t idx = 0;

  while (millis() - start < duration) {
    unsigned long t = millis() - start;

    // ---- 換音 = 換色（階梯式）----
    if (idx < N && t >= idx * step) {
      // 播當前這顆音（留 60ms 空隙，聽起來有顆粒感）
      tone(PIN_BUZZER, (unsigned int)freqs[idx], step - 60);

      // 整段 step 時間內，燈都保持這個顏色（不漸變、不閃爍）
      setHSV(hues[idx], 1.0, 1.0);

      idx++;
    }

    delay(5);
  }

  noTone(PIN_BUZZER);
  ledOff();
  delay(120);
}

// ============================================================
//  階段 4：評分並顯示結果
// ============================================================
const unsigned long RESULT_TIMEOUT_MS = 60000;   // 結果畫面停留上限（1 分鐘）

void showResultPhase() {
  float ratio = userFreq / targetFreq;
  float cents = 1200.0 * log(ratio) / log(2.0);

  uint8_t zone;              // 0~4
  uint8_t r, g, b;

  if (fabs(cents) <= CENTS_CLOSE) {
    zone = 0;  r = 0;   g = 255; b = 0;      // 🟢 接近
  } else if (cents > 0) {
    if (cents <= CENTS_NEAR) {
      zone = 1; r = 255; g = 90;  b = 0;     // 🟠 略高
    } else {
      zone = 2; r = 255; g = 0;   b = 0;     // 🔴 太高
    }
  } else {
    if (cents >= -CENTS_NEAR) {
      zone = 3; r = 0;   g = 255; b = 255;   // 🩵 略低
    } else {
      zone = 4; r = 0;   g = 0;   b = 255;   // 🔵 太低
    }
  }

  setColor(r, g, b);
  playResultSound(zone);

  // 保持結果顯示，直到按下按鈕；超過 1 分鐘自動回待機
  unsigned long start = millis();
  while (!buttonDown()) {
    if (millis() - start >= RESULT_TIMEOUT_MS) {
      ledOff();
      delay(200);
      return;              // 回 loop 開頭 → waitForButton() 進入待機彩虹流光
    }
    delay(10);
  }
  while (buttonDown())  delay(10);
  ledOff();
  delay(200);
}

// ============================================================
//  Setup / Loop
// ============================================================
void setup() {
  pinMode(PIN_R,      OUTPUT);
  pinMode(PIN_G,      OUTPUT);
  pinMode(PIN_B,      OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_BTN,    INPUT_PULLUP);

  randomSeed(analogRead(A5) ^ micros());

  ledOff();
  noTone(PIN_BUZZER);

  Serial.begin(9600);
}

void loop() {
  waitForButton();        // 等待開始 / 重新開始
  ledOff();
  delay(300);

  playTargetPhase();      // 1. 播放隨機頻率 + 白光閃爍
  getUserInputPhase();    // 2. 玩家轉電阻 + 白光長亮
  rainbowFlash(2000);     // 3. 彩虹閃爍 2 秒
  showResultPhase();      // 4. 打分音效 + 結果顏色
                          //    按下按鈕後自動回到 loop 開頭
}