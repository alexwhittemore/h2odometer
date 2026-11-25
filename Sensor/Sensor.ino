#include <SPI.h>
#include <RadioLib.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <SparkFun_MMC5983MA_Arduino_Library.h>
#include <math.h>

// Heltec WiFi LoRa 32 V3: SX1262 and 128x64 OLED.
constexpr float FREQUENCY_MHZ = 915.0;
constexpr unsigned SAMPLE_MS = 100, HISTORY_SIZE = 50;
SX1262 radio = new Module(8, 14, 12, 13);
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, 21);
TwoWire sensorWire(1);
SFE_MMC5983MA magnetometer;
volatile bool received = false;
bool radioOK = false, acknowledged = false, magOK = false, sampleValid = false;
uint32_t seq = 0, lastSend = 0, lastAck = 0, lastSample = 0, lastBattery = 0, lastMagRetry = 0;
float value = 0, mx = 0, my = 0, mz = 0, norm = 0, battery = NAN;
float history[HISTORY_SIZE];
unsigned historyNext = 0, historyCount = 0;
void IRAM_ATTR onRadio() { received = true; }

// Rough single-cell Li-ion estimate; voltage under load or while charging can mislead.
int batteryPercent(float v) {
  const float volts[] = {3.30, 3.50, 3.60, 3.70, 3.75, 3.80, 3.85, 3.90, 4.00, 4.10, 4.20};
  const int percent[] = {0, 5, 10, 20, 30, 40, 50, 60, 75, 90, 100};
  if (v <= volts[0]) return 0;
  for (unsigned i = 1; i < sizeof(volts)/sizeof(volts[0]); ++i)
    if (v < volts[i]) return percent[i-1] + (percent[i]-percent[i-1]) * (v-volts[i-1]) / (volts[i]-volts[i-1]);
  return 100;
}
void readBattery() {
  digitalWrite(37, LOW); delay(10);
  uint32_t sum = 0;
  for (int i = 0; i < 16; ++i) sum += analogReadMilliVolts(1);
  digitalWrite(37, HIGH);
  battery = sum * (4.9f / 16000.0f);
  if (battery < 2.0f || battery > 4.5f) battery = NAN;
}
bool initMag() {
  if (!magnetometer.begin(sensorWire)) return false;
  return magnetometer.performSetOperation();
}
void readMag() {
  uint32_t x, y, z;
  if (!magnetometer.getMeasurementXYZ(&x, &y, &z)) {
    magOK = sampleValid = false; historyCount = historyNext = 0;
    Serial.println("Magnetometer read failed"); return;
  }
  // 18-bit, +/-8 gauss, converted to microtesla; no calibration applied.
  constexpr float scale = 100.0f / 16384.0f;
  mx = ((int32_t)x - 131072) * scale;
  my = ((int32_t)y - 131072) * scale;
  mz = ((int32_t)z - 131072) * scale;
  norm = sqrtf(mx*mx + my*my + mz*mz);
  history[historyNext] = norm; historyNext = (historyNext + 1) % HISTORY_SIZE;
  if (historyCount < HISTORY_SIZE) ++historyCount;
  sampleValid = true;
  Serial.printf("MAG uT x=%.2f y=%.2f z=%.2f norm=%.2f battery=%.2fV soc=%d%%\n", mx, my, mz, norm, battery, isfinite(battery) ? batteryPercent(battery) : -1);
}
void drawScreen(uint32_t now) {
  oled.clearBuffer(); oled.setFont(u8g2_font_5x7_tf);
  bool live = acknowledged && uint32_t(now - lastAck) < 6000;
  oled.setCursor(0, 7); oled.print(!radioOK ? "E " : live ? "+ " : "- "); oled.print(value, 2);
  oled.setCursor(60, 7); if (isfinite(battery)) { oled.print(battery, 2); oled.print("V "); oled.print(batteryPercent(battery)); oled.print('%'); } else oled.print("Batt: --");
  if (sampleValid) {
    oled.setCursor(0, 15); oled.printf("X:%6.1f Y:%6.1f", mx, my);
    oled.setCursor(0, 23); oled.printf("Z:%6.1f N:%6.1f", mz, norm);
    oled.drawStr(0, 31, "uT   norm / last 5s");
    float lo = history[0], hi = history[0];
    for (unsigned i=1; i<historyCount; ++i) { lo = min(lo, history[i]); hi = max(hi, history[i]); }
    float span = max(hi - lo, 1.0f), center = (hi + lo) * 0.5f;
    lo = center - span * 0.55f; hi = center + span * 0.55f;
    // Each sample occupies 1/49 of the width. During startup the trace grows from the right.
    unsigned start = (historyNext + HISTORY_SIZE - historyCount) % HISTORY_SIZE;
    int prevX = 0, prevY = 0;
    for (unsigned i=0; i<historyCount; ++i) {
      int px = 1 + (HISTORY_SIZE-historyCount+i)*125/(HISTORY_SIZE-1);
      int py = 62 - (int)((history[(start+i)%HISTORY_SIZE] - lo) * 29 / (hi - lo));
      py = constrain(py, 33, 62);
      if (i) oled.drawLine(prevX, prevY, px, py); else oled.drawPixel(px, py);
      prevX = px; prevY = py;
    }
    oled.drawHLine(0, 63, 128);
  } else { oled.drawStr(0, 20, "MMC5983MA unavailable"); oled.drawStr(0, 29, "Check SDA 41 / SCL 42"); }
  oled.sendBuffer();
}
void setup() {
  Serial.begin(115200); pinMode(36, OUTPUT); digitalWrite(36, LOW); delay(50);
  pinMode(37, OUTPUT); digitalWrite(37, HIGH); analogReadResolution(12); analogSetPinAttenuation(1, ADC_11db);
  Wire.begin(17, 18); oled.begin(); sensorWire.begin(41, 42); sensorWire.setTimeOut(50);
  magOK = initMag(); Serial.printf("Magnetometer: %s\n", magOK ? "ready" : "not found");
  readBattery();
  SPI.begin(9, 11, 10, 8); int state = radio.begin(FREQUENCY_MHZ, 125.0, 7, 5, 0x12, 2, 8, 1.8);
  Serial.printf("Radio init: %d\n", state); radioOK = state == RADIOLIB_ERR_NONE;
  if (radioOK) { radio.setDio1Action(onRadio); radio.startReceive(); }
}
void loop() {
  uint32_t now = millis();
  if (received && radioOK) {
    received = false; String msg; int st = radio.readData(msg); unsigned long ack; char extra;
    if (st == RADIOLIB_ERR_NONE && sscanf(msg.c_str(), "A,%lu%c", &ack, &extra) == 1 && ack > 0 && ack <= seq && seq - ack < 3) { lastAck = millis(); acknowledged = true; }
    radio.startReceive();
  }
  if (uint32_t(now-lastSend) >= 2000) {
    lastSend = now; value = (float)random(0,1001)/1000.0f;
    if (radioOK) { String msg = "R," + String(++seq) + "," + String(value,3); radio.transmit(msg); radio.startReceive(); }
  }
  now = millis();
  if (!magOK && uint32_t(now-lastMagRetry) >= 2000) { lastMagRetry=now; magOK=initMag(); if (magOK) Serial.println("Magnetometer recovered"); }
  if (uint32_t(now-lastBattery) >= 5000) { lastBattery=now; readBattery(); }
  if (uint32_t(now-lastSample) >= SAMPLE_MS) { lastSample=now; if (magOK) readMag(); drawScreen(millis()); }
}
