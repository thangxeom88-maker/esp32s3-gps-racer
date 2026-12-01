#pragma once
#include <Arduino.h>
#include <Wire.h>

// ============================================================================
// Driver cam ung dien dung ST77922 TDDI (I2C 0x55) CHUAN LCDWIKI ES3C35P
// - Reset GPIO 48 duoc pulse 1 lan duy nhat TRUOC khi khoi tao man hinh LCD
// - Doc thanh ghi 16-bit 0x0010 (bit 3 = co toa do moi) va doc toan bo khoi
//   maxTouches * 8 bytes tai 0x0014 de bo dem chip luon lam moi moi lan cham!
// ============================================================================

#define PIN_TP_SDA  38
#define PIN_TP_SCL  39
#define PIN_TP_RST  48
#define PIN_TP_INT  47

class TouchES3C35P {
public:
    enum ChipType { CHIP_NONE = 0, CHIP_ST77922_0x55, CHIP_FT6336_0x38 };

    ChipType chip = CHIP_NONE;
    bool     flipped = false;
    bool     down = false;
    bool     justPressed = false;
    int      x = 0;   // Toa do Landscape 0..479
    int      y = 0;   // Toa do Landscape 0..319
    int      rawX = 0;
    int      rawY = 0;

private:
    bool     _prevDown   = false;
    uint32_t _lastTapMs  = 0;
    uint32_t _lastPollMs = 0;
    uint8_t  _maxTouches = 5;

    bool readReg16(uint16_t reg, uint8_t* buf, size_t len) {
        Wire.beginTransmission(0x55);
        Wire.write((uint8_t)(reg >> 8));
        Wire.write((uint8_t)(reg & 0xFF));
        if (Wire.endTransmission(false) != 0) return false;
        if (Wire.requestFrom((uint8_t)0x55, (uint8_t)len) < (int)len) return false;
        for (size_t i = 0; i < len; i++) buf[i] = (uint8_t)Wire.read();
        return true;
    }

    bool readST77922(uint16_t& tx, uint16_t& ty) {
        uint8_t info = 0;
        if (!readReg16(0x0010, &info, 1)) return false;
        if (!(info & 0x08)) return false; // Bit 3 = co bao cao toa do

        // BAT BUOC doc tron goi (maxTouches * 8 bytes) tai 0x0014 de chip giai phong bo dem!
        uint8_t mt = _maxTouches;
        if (mt == 0 || mt > 10) mt = 5;
        uint8_t r[80];
        if (!readReg16(0x0014, r, (size_t)mt * 8)) return false;

        for (uint8_t i = 0; i < mt; i++) {
            int p = i * 8;
            if (r[p] & 0x80) {
                tx = (uint16_t)(((r[p] & 0x3F) << 8) | r[p + 1]);
                ty = (uint16_t)((r[p + 2] << 8) | r[p + 3]);
                if (tx < 320 && ty < 480) return true;
            }
        }
        return false;
    }

    bool readFT6336(uint16_t& tx, uint16_t& ty) {
        Wire.beginTransmission(0x38);
        Wire.write((uint8_t)0x02);
        if (Wire.endTransmission(false) != 0) return false;
        if (Wire.requestFrom((uint8_t)0x38, (uint8_t)5) < 5) return false;
        uint8_t td = Wire.read() & 0x0F;
        uint8_t xh = Wire.read(), xl = Wire.read(), yh = Wire.read(), yl = Wire.read();
        if (td == 0 || td > 2) return false;
        tx = ((uint16_t)(xh & 0x0F) << 8) | xl;
        ty = ((uint16_t)(yh & 0x0F) << 8) | yl;
        return (tx < 320 && ty < 480);
    }

public:
    // Goi 1 lan TRUOC lcd.begin() theo dung thiet ke TDDI ST77922 tren ES3C35P
    static void preInitResetPin() {
        pinMode(PIN_TP_RST, OUTPUT);
        digitalWrite(PIN_TP_RST, LOW);
        delay(20);
        digitalWrite(PIN_TP_RST, HIGH);
        delay(200);
    }

    bool begin() {
        pinMode(PIN_TP_INT, INPUT_PULLUP);
        Wire.begin(PIN_TP_SDA, PIN_TP_SCL);
        Wire.setClock(400000U);
        delay(20);

        uint8_t ver = 0, xyInfo[5] = {0};
        if (readReg16(0x0000, &ver, 1) && readReg16(0x0005, xyInfo, 5)) {
            chip = CHIP_ST77922_0x55;
            _maxTouches = xyInfo[4];
            if (_maxTouches == 0 || _maxTouches > 10) _maxTouches = 5;
            Serial.printf("[TOUCH] ST77922 Touch OK (0x55) fw=%u maxT=%u\n", ver, _maxTouches);
            return true;
        }

        Wire.beginTransmission(0x38);
        if (Wire.endTransmission() == 0) {
            chip = CHIP_FT6336_0x38;
            Serial.println("[TOUCH] FT6336 OK (0x38)");
            return true;
        }

        Serial.println("[TOUCH] Khong tim thay IC cam ung!");
        return false;
    }

    void update() {
        justPressed = false;
        if (chip == CHIP_NONE) return;

        uint32_t now = millis();
        if (digitalRead(PIN_TP_INT) != LOW && (now - _lastPollMs < 16)) {
            return;
        }
        _lastPollMs = now;

        uint16_t tx = 0, ty = 0;
        bool active = false;
        if (chip == CHIP_ST77922_0x55) active = readST77922(tx, ty);
        else if (chip == CHIP_FT6336_0x38) active = readFT6336(tx, ty);

        if (active) {
            rawX = tx;
            rawY = ty;
            if (!flipped) {
                x = (int)ty;
                y = 319 - (int)tx;
            } else {
                x = 479 - (int)ty;
                y = (int)tx;
            }
            x = constrain(x, 0, 479);
            y = constrain(y, 0, 319);

            if (!_prevDown && (now - _lastTapMs > 120)) {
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
