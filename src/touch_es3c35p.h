#pragma once
#include <Arduino.h>
#include <Wire.h>

// ============================================================================
// Driver cam ung dien dung tren bo ESP32-S3 3.5" Bang Den (ES3C35P)
// Tu dong nhan dien ca 2 loai chip cam ung tren cac lo hang ES3C35P:
//   1. Sitronix ST77922/ST7123 TDDI (I2C 0x55, thanh ghi 16-bit 0x0014) - Chuan ES3C35P
//   2. FocalTech FT6336U/FT5x06   (I2C 0x38, thanh ghi 8-bit 0x02)      - Du phong
// Chan ket noi noi bo: SDA=38, SCL=39, RST=48, INT=47
// ============================================================================

#define PIN_TP_SDA  38
#define PIN_TP_SCL  39
#define PIN_TP_RST  48
#define PIN_TP_INT  47

class TouchES3C35P {
public:
    enum ChipType { CHIP_NONE = 0, CHIP_ST7123_0x55, CHIP_FT6336_0x38 };

    ChipType chip = CHIP_NONE;
    bool     flipped = false;
    bool     down = false;
    bool     justPressed = false;
    int      x = 0;   // Toa do Landscape 0..479
    int      y = 0;   // Toa do Landscape 0..319
    int      rawX = 0;
    int      rawY = 0;

private:
    bool     _prevDown = false;
    uint32_t _lastTapMs = 0;

    bool probeAddr(uint8_t addr) {
        Wire.beginTransmission(addr);
        return (Wire.endTransmission() == 0);
    }

    bool readST7123(uint16_t& tx, uint16_t& ty) {
        // Thanh ghi 16-bit big-endian 0x0014: 7 byte bao cao diem cham 0
        Wire.beginTransmission(0x55);
        Wire.write((uint8_t)0x00);
        Wire.write((uint8_t)0x14);
        if (Wire.endTransmission(false) != 0) return false;

        if (Wire.requestFrom((uint8_t)0x55, (uint8_t)7) < 4) return false;
        uint8_t b[7];
        for (int i = 0; i < 7 && Wire.available(); i++) b[i] = Wire.read();

        bool valid = (b[0] & 0x80) != 0;
        if (!valid) return false;

        tx = ((uint16_t)(b[0] & 0x3F) << 8) | b[1];
        ty = ((uint16_t)(b[2] & 0x3F) << 8) | b[3];
        if (tx >= 320 || ty >= 480) return false;
        return true;
    }

    bool readFT6336(uint16_t& tx, uint16_t& ty) {
        Wire.beginTransmission(0x38);
        Wire.write((uint8_t)0x02);
        if (Wire.endTransmission(false) != 0) return false;

        if (Wire.requestFrom((uint8_t)0x38, (uint8_t)5) < 5) return false;
        uint8_t td = Wire.read() & 0x0F;
        uint8_t xh = Wire.read();
        uint8_t xl = Wire.read();
        uint8_t yh = Wire.read();
        uint8_t yl = Wire.read();

        if (td == 0 || td > 2) return false;
        tx = ((uint16_t)(xh & 0x0F) << 8) | xl;
        ty = ((uint16_t)(yh & 0x0F) << 8) | yl;
        if (tx >= 320 || ty >= 480) return false;
        return true;
    }

public:
    bool begin() {
        pinMode(PIN_TP_INT, INPUT_PULLUP);
        pinMode(PIN_TP_RST, OUTPUT);
        // Giai phong chan Reset cam ung GPIO 48 khi cold-boot
        digitalWrite(PIN_TP_RST, LOW);
        delay(20);
        digitalWrite(PIN_TP_RST, HIGH);
        delay(180);

        Wire.begin(PIN_TP_SDA, PIN_TP_SCL, 400000U);
        delay(20);

        if (probeAddr(0x55)) {
            chip = CHIP_ST7123_0x55;
            Serial.println("[TOUCH] Da nhan dien ST77922/ST7123 tai I2C 0x55");
            return true;
        }
        if (probeAddr(0x38)) {
            chip = CHIP_FT6336_0x38;
            Serial.println("[TOUCH] Da nhan dien FT6336 tai I2C 0x38");
            return true;
        }

        // Thu giu HIGH khong pulse trong truong hop TDDI dung chung reset voi LCD
        delay(100);
        if (probeAddr(0x55)) {
            chip = CHIP_ST7123_0x55;
            Serial.println("[TOUCH] Da nhan dien ST77922/ST7123 (lan 2) tai 0x55");
            return true;
        }
        Serial.println("[TOUCH] Canh bao: Khong thay IC cam ung tren I2C 38/39!");
        return false;
    }

    void update() {
        justPressed = false;
        if (chip == CHIP_NONE) return;

        uint16_t tx = 0, ty = 0;
        bool active = false;
        if (chip == CHIP_ST7123_0x55) active = readST7123(tx, ty);
        else if (chip == CHIP_FT6336_0x38) active = readFT6336(tx, ty);

        if (active) {
            rawX = tx;
            rawY = ty;
            // Anh xa sang toa do Landscape 480x320 dong bo 100% voi ST77922_GFX::flush()
            if (!flipped) {
                x = (int)ty;
                y = 319 - (int)tx;
            } else {
                x = 479 - (int)ty;
                y = (int)tx;
            }
            x = constrain(x, 0, 479);
            y = constrain(y, 0, 319);

            uint32_t now = millis();
            if (!_prevDown && (now - _lastTapMs > 110)) {
                justPressed = true;
                _lastTapMs = now;
            }
            down = true;
        } else {
            down = false;
        }
        _prevDown = down;
    }

    bool tappedIn(int rx, int ry, int rw, int rh) const {
        return justPressed && x >= rx && x < (rx + rw) && y >= ry && y < (ry + rh);
    }
};
