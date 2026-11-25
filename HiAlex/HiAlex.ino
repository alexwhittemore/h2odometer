#include <Wire.h>

// LOLIN32 OLED: SSD1306, SDA GPIO 5, SCL GPIO 4.
const uint8_t address = 0x3c;
const uint8_t glyphs[][5] = {
  {0x7f,0x08,0x08,0x08,0x7f}, // H
  {0x00,0x41,0x7d,0x40,0x00}, // i
  {0,0,0,0,0},                // space
  {0x7e,0x11,0x11,0x11,0x7e}, // A
  {0x00,0x41,0x7f,0x40,0x00}, // l
  {0x38,0x54,0x54,0x54,0x18}, // e
  {0x44,0x28,0x10,0x28,0x44}  // x
};
void command(uint8_t c) {
  Wire.beginTransmission(address); Wire.write(0x00); Wire.write(c); Wire.endTransmission();
}
void setup() {
  Serial.begin(115200);
  Wire.begin(5, 4);
  delay(100);
  Wire.beginTransmission(address);
  uint8_t status = Wire.endTransmission();
  Serial.printf("OLED at 0x3c: %s (I2C status %u)\n", status == 0 ? "found" : "not found", status);
  const uint8_t init[] = {0xae,0xd5,0x80,0xa8,0x3f,0xd3,0x00,0x40,0x8d,0x14,0x20,0x00,0xa1,0xc8,0xda,0x12,0x81,0xcf,0xd9,0xf1,0xdb,0x40,0xa4,0xa6,0xaf};
  for (uint8_t c : init) command(c);
  command(0x21); command(0); command(127);
  command(0x22); command(0); command(7);
  uint8_t buffer[1024] = {};
  // Double each pixel for a centered 84 x 16 greeting.
  for (int g = 0; g < 7; ++g) {
    for (int x = 0; x < 5; ++x) {
      for (int y = 0; y < 8; ++y) {
        if (glyphs[g][x] & (1 << y)) {
          for (int dx = 0; dx < 2; ++dx) for (int dy = 0; dy < 2; ++dy) {
            int px = 22 + g * 12 + x * 2 + dx;
            int py = 24 + y * 2 + dy;
            buffer[(py / 8) * 128 + px] |= 1 << (py % 8);
          }
        }
      }
    }
  }
  for (int i = 0; i < 1024; i += 16) {
    Wire.beginTransmission(address); Wire.write(0x40);
    Wire.write(buffer + i, 16); Wire.endTransmission();
  }
  Serial.println("Greeting sent to OLED.");
}
void loop() { delay(1000); }
