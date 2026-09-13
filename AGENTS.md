# AGENTS.md — 專案技術細節

本文件說明「耳朵精準度測試遊戲」的技術實作細節，
供 AI 助手或協作者快速理解專案架構、設計決策與修改指引。

---

## 📁 專案結構

```text
arduino_sound_memory_game/
├── arduino_sound_memory_game.ino   # 單一檔案，所有邏輯
├── README.md            # 使用者說明
└── AGENTS.md            # 本文件
```

**單檔案專案**，不使用多檔案 / 自訂函式庫，
目標是讓初學者可以直接複製貼上、一鍵上傳。

---

## 🏗️ 系統架構

### 狀態機流程

```text
┌─────────────────────────────┐
│                             │
▼                             │
[IDLE / 等待按鈕]             │
│                             │
│ 按下按鈕                    │
▼                             │
[出題：播放目標音 3 秒]       │
│                             │
▼                             │
[輸入：讀取電阻 + 即時發聲]   │
│                             │
│ 按下按鈕                    │
▼                             │
[結算：彩虹跳色 2 秒]         │
│                             │
▼                             │
[顯示結果：顏色 + 音效]       │
│                             │
│ 按下按鈕                    │
└─────────────────────────────┘
```

用 `loop()` 中的**線性順序呼叫**實現狀態機，
不用 `switch(state)`，因為每個階段都有阻塞式等待
（`while (!buttonDown())`），線性寫法更直覺。

---

## 🔢 腳位分配與理由

| 腳位 | 用途 | 選擇理由 |
|------|------|----------|
| D5 | RGB Blue | PWM，且**不屬 Timer2** |
| D9 | RGB Red | PWM，Timer1 |
| D10 | RGB Green | PWM，Timer1 |
| D8 | 蜂鳴器 | `tone()` 預設使用 Timer2（Uno） |
| D2 | 按鈕 | 中斷腳位（保留未來擴充） |
| A0 | 可變電阻 | ADC 0 |
| A5 | 隨機種子 | 未接腳，讀浮空雜訊當 entropy |

### 為什麼避開 D3 / D11？

- **D3 / D11 屬 Timer2**，與 `tone()` 衝突。
- 若把 RGB 接在 Timer2 腳位，播放聲音時 LED 的 PWM 會失效或閃爍。
- 因此 RGB 目前使用 **Timer0（D5）與 Timer1（D9、D10）**。

> 註：`tone()` 在 Uno 上佔用 Timer2，因此 D3、D11 的 PWM 不能與 `tone()` 同時使用。

---

## 🎵 音高映射（關鍵設計）

### 對數映射

人耳對音高的感知是**對數**的（八度 = 頻率 ×2），
因此可變電阻 → 頻率採用**指數映射**，否則大部分轉動範圍會擠在低音區。

```cpp
float potToFreq(int potVal) {
  float t = constrain(potVal, 0, 1023) / 1023.0;
  return FREQ_MIN * pow(FREQ_RATIO, t);
  // 其中 FREQ_RATIO = FREQ_MAX / FREQ_MIN = 800/200 = 4
}
```

| 電阻位置 | t | 頻率 |
|----------|-----|------|
| 最左 | 0.0 | 200 Hz |
| 25% | 0.25 | 283 Hz |
| 50% | 0.5 | 400 Hz |
| 75% | 0.75 | 566 Hz |
| 最右 | 1.0 | 800 Hz |

### 隨機目標頻率

同樣採用對數均勻分佈，避免偏向低頻：

```cpp
float randomTargetFreq() {
  float t = random(0, 10000) / 10000.0;
  return FREQ_MIN * pow(FREQ_RATIO, t);
}
```

> 如果用 `random(FREQ_MIN, FREQ_MAX)` 線性取樣，
> 高音區的間距會遠大於低音區，對玩家不公平。

---

## 📏 評分系統

### 音分（Cent）計算

```cpp
float ratio = userFreq / targetFreq;
float cents = 1200.0 * log(ratio) / log(2.0);
```

- 1200 cents = 1 個八度（頻率 ×2）
- 100 cents = 1 個半音
- 正數 = 玩家偏高，負數 = 玩家偏低

### 評分門檻

| \|cents\| 或 cents 範圍 | 分區 | 顏色 | 音效 |
|--------------------------|------|------|------|
| \|cents\| ≤ 40 | zone 0 | 綠 (0,255,0) | 上行琶音 G5-B5-D6 |
| 40 < cents ≤ 120 | zone 1 | 橘 (255,90,0) | 660→620 Hz |
| cents > 120 | zone 2 | 紅 (255,0,0) | 800→600→450 Hz |
| -120 ≤ cents < -40 | zone 3 | 青 (0,255,255) | 620→660 Hz |
| cents < -120 | zone 4 | 藍 (0,0,255) | 450→350→550 Hz |

> 40 cents ≈ 0.4 個半音，是經過測試後覺得「有中」比較有感的門檻。

---

## ⚙️ 實作細節

### 1. tone() 的阻塞與非阻塞

- 帶 duration 的 `tone(pin, freq, ms)` 是**非阻塞**的（背景發聲）。
- 不帶 duration 的 `tone(pin, freq)` 會持續發聲直到 `noTone()`。

```cpp
// 持續發聲
tone(PIN_BUZZER, freq);
// ... 一段時間後
noTone(PIN_BUZZER);
```

在玩家輸入階段（階段 2），因為要即時跟隨電阻變化，
用「每隔 20ms 重設一次 tone()」的方式：

```cpp
if (millis() - lastTone >= 20) {
  tone(PIN_BUZZER, (unsigned int)userFreq);
  lastTone = millis();
}
```

> 重設太頻繁（< 15ms）會造成 Timer2 重新載入的 overhead，
> 20ms 是聽感與效能的平衡點。

### 2. 電阻訊號濾波

原始 ADC 值抖動約 ±2，直接映射會讓音高抖動。
使用一階 IIR 低通濾波：

```cpp
raw = (raw * 7 + analogRead(PIN_POT)) / 8;
```

- 係數 7/8 → 時間常數約 8 次取樣
- 對應人耳可接受的滑順度，且不會延遲太明顯

### 3. 按鈕去彈跳

統一用 `waitForButton()` 函式處理完整按壓週期：

```cpp
void waitForButton() {
  while (buttonDown())  delay(5);   // 等放開
  while (!buttonDown()) delay(5);   // 等按下
  while (buttonDown())  delay(5);   // 等放開
  delay(30);                        // 額外去彈跳
}
```

不用中斷，因為遊戲是回合制，不需要即時反應。

### 4. HSV → RGB 轉換

因為彩虹燈需要色相循環，實作自訂的 `setHSV()`：

```cpp
void setHSV(float h, float s, float v) { ... }
```

使用標準 HSV 六段線性插值公式，輸出到 `analogWrite()`。

> 只在使用時才轉換，避免全域儲存狀態。

### 5. 彩虹燈：音效驅動跳色

不做漸變。每個音符 = 一個固定顏色，硬切換：

```cpp
const float freqs[] = {440, 494, 554, 587, 659, 740, 831, 880};  // A4→A5
const float hues[]  = {  0,  30,  60, 120, 180, 220, 280, 330};

const unsigned long step = duration / N;   // 2000/8 = 250ms

while (millis() - start < duration) {
  unsigned long t = millis() - start;
  if (idx < N && t >= idx * step) {
    tone(PIN_BUZZER, freqs[idx], step - 60);
    setHSV(hues[idx], 1.0, 1.0);           // 換色
    idx++;
  }
  delay(5);
}
```

- `step - 60` 讓每個音之間留 60ms 空隙，聽起來有「顆粒感」。
- LED 顏色在整段 step 內保持不變。

---

## 🧩 函式職責對照

| 函式 | 職責 | 阻塞? |
|------|------|-------|
| `setColor(r,g,b)` | 直接設定 RGB PWM | 否 |
| `setHSV(h,s,v)` | HSV → RGB 並輸出 | 否 |
| `potToFreq(val)` | ADC → 頻率（對數） | 否 |
| `randomTargetFreq()` | 產生隨機目標頻率 | 否 |
| `playNote(f,ms)` | 播放單音（阻塞） | 是 |
| `playResultSound(zone)` | 依分區播放結果音效 | 是 |
| `playTargetPhase()` | 階段 1 | 是 |
| `getUserInputPhase()` | 階段 2 | 是 |
| `rainbowFlash(ms)` | 階段 3 | 是 |
| `showResultPhase()` | 階段 4 | 是 |
| `waitForButton()` | 等待完整按壓 | 是 |

---

## 🔄 修改指引

### 想新增「顯示實際頻率」的 OLED

- 建議使用 I2C OLED（A4=SDA、A5=SCL）。
- ⚠️ A5 目前被用作 `randomSeed()` 的 entropy 來源，需改用其他浮空腳（如 A1）。
- 在 `getUserInputPhase()` 中每 100ms 更新一次畫面即可。

### 想改成多回合計分（例如 5 回合總分）

在 `loop()` 中包一層 `for (round = 0; round < 5; round++)`，
並用全域 `int totalScore` 累加每回的 zone 分數（zone 0 = 5分、zone 1/3 = 3分、zone 2/4 = 1分）。
最後一回合結束後播放「總結算音效」+ 彩虹燈快閃。

### 想加「重播目標音」按鈕

在階段 2 中偵測另一顆按鈕（例如 D4），按下時：

```cpp
noTone(PIN_BUZZER);
tone(PIN_BUZZER, targetFreq, 1000);
delay(1100);
```

然後恢復使用者輸入迴圈。

### 想調音域到女高音 / 男低音

| 用途 | FREQ_MIN | FREQ_MAX |
|------|----------|----------|
| 男低音 | 80 | 320 |
| 中音 | 200 | 800（預設） |
| 女高音 | 400 | 1600 |

> ⚠️ 蜂鳴器在高頻（> 2kHz）會變得很刺耳，建議不超過 1.5kHz。

---

## ⚠️ 已知限制

- **蜂鳴器音高不精準**：低成本蜂鳴器的共振腔會讓某些頻率偏離，
  不適合當作樂器調音工具，僅適合遊戲用途。
- **無法同時發聲與播放不同音**：Arduino 的 `tone()` 只能一次一個頻率。
- **millis() 溢位**：約 49.7 天溢位。以本遊戲單局 < 10 秒來說無影響，
  但若改成「連續遊玩不關機」，需要注意 `millis() - start` 的比較寫法（本專案已使用）。
- **時序依賴 delay()**：若未來加入 OLED 或其他周邊，需改為非阻塞架構。

---

## 🧪 測試建議

| 測試項目 | 方法 |
|----------|------|
| 音高映射 | 串序列印 potVal, userFreq，手動驗證中點是否為 400Hz |
| 評分邏輯 | 把 targetFreq 寫死為 400，轉電阻到 400 附近應顯示綠色 |
| 按鈕去彈跳 | 快速連按 10 次，確認不會多觸發一輪 |
| 彩虹跳色 | 確認每 250ms 換色，且顏色與音階對應正確 |
| 長時間遊玩 | 連續玩 50 輪，確認 LED 與蜂鳴器不失效 |

---

## 📚 參考資料

- [Arduino tone() 參考](https://www.arduino.cc/reference/en/language/functions/advanced-io/tone/)
- [Arduino Timer 與 PWM 腳位對照](https://docs.arduino.cc/tutorials/generic/secrets-of-arduino-pwm/)
- 音分（Cent）音樂理論：1200 × log₂(f₂/f₁)

---

## 📄 授權

MIT License
