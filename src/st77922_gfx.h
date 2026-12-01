#pragma once
#include <Arduino.h>
#include <driver/spi_master.h>
#include <driver/gpio.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <string.h>

// ============================================================================
// Driver man hinh QSPI ST77922 (320x480 IPS) tren bo ESP32-S3 3.5" Bang Den
// Model: LCDWIKI ES3C35P / FNK0104N
// Ket noi noi bo: CS=10, SCK=12, D0=11, D1=13, D2=14, D3=9, Backlight=41
// Render tren Framebuffer PSRAM 480x320 (Landscape) khong giat nhay (Zero-Tear)
// ============================================================================

#define LCD_NATIVE_W 320
#define LCD_NATIVE_H 480
#define UI_W         480
#define UI_H         320

#define PIN_LCD_CS   10
#define PIN_LCD_SCK  12
#define PIN_LCD_D0   11
#define PIN_LCD_D1   13
#define PIN_LCD_D2   14
#define PIN_LCD_D3   9
#define PIN_LCD_BL   41

// Bang mau RGB565 hien dai (Dark Motorsport Theme)
static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint16_t)(r & 0xF8) << 8) | ((uint16_t)(g & 0xFC) << 3) | (b >> 3);
}

#define COL_BG        0x0862  // #080C14 Navy den sau
#define COL_CARD      0x10E4  // #101C24 Xam xanh card
#define COL_CARD2     0x1966  // #182C34 Card noi
#define COL_BORDER    0x2A69  // Vien card tinh te
#define COL_WHITE     0xFFFF
#define COL_TEXT      0xF7BE
#define COL_MUTED     0x8452
#define COL_CYAN      0x07FF  // Toc do / GPS chinh
#define COL_NEON      0x07E8  // Xanh la Best Lap / GPS Fix
#define COL_AMBER     0xFD20  // Cam canh bao
#define COL_RED       0xF986  // Do Stop / Max
#define COL_BLUE      0x2D7F  // Xanh duong Wi-Fi / Map
#define COL_PURPLE    0xB31F

// Font 5x7 ASCII chuan (tu ky tu 32 ' ' den 126 '~')
static const uint8_t FONT5X7[] PROGMEM = {
    0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x5F,0x00,0x00, 0x00,0x07,0x00,0x07,0x00,
    0x14,0x7F,0x14,0x7F,0x14, 0x24,0x2A,0x7F,0x2A,0x12, 0x23,0x13,0x08,0x64,0x62,
    0x36,0x49,0x55,0x22,0x50, 0x00,0x05,0x03,0x00,0x00, 0x00,0x1C,0x22,0x41,0x00,
    0x00,0x41,0x22,0x1C,0x00, 0x14,0x08,0x3E,0x08,0x14, 0x08,0x08,0x3E,0x08,0x08,
    0x00,0x50,0x30,0x00,0x00, 0x08,0x08,0x08,0x08,0x08, 0x00,0x60,0x60,0x00,0x00,
    0x20,0x10,0x08,0x04,0x02, 0x3E,0x51,0x49,0x45,0x3E, 0x00,0x42,0x7F,0x40,0x00,
    0x42,0x61,0x51,0x49,0x46, 0x21,0x41,0x45,0x4B,0x31, 0x18,0x14,0x12,0x7F,0x10,
    0x27,0x45,0x45,0x45,0x39, 0x3C,0x4A,0x49,0x49,0x30, 0x01,0x71,0x09,0x05,0x03,
    0x36,0x49,0x49,0x49,0x36, 0x06,0x49,0x49,0x29,0x1E, 0x00,0x36,0x36,0x00,0x00,
    0x00,0x56,0x36,0x00,0x00, 0x08,0x14,0x22,0x41,0x00, 0x14,0x14,0x14,0x14,0x14,
    0x00,0x41,0x22,0x14,0x08, 0x02,0x01,0x51,0x09,0x06, 0x32,0x49,0x79,0x41,0x3E,
    0x7E,0x11,0x11,0x11,0x7E, 0x7F,0x49,0x49,0x49,0x36, 0x3E,0x41,0x41,0x41,0x22,
    0x7F,0x41,0x41,0x22,0x1C, 0x7F,0x49,0x49,0x49,0x41, 0x7F,0x09,0x09,0x09,0x01,
    0x3E,0x41,0x49,0x49,0x7A, 0x7F,0x08,0x08,0x08,0x7F, 0x00,0x41,0x7F,0x41,0x00,
    0x20,0x40,0x41,0x3F,0x01, 0x7F,0x08,0x14,0x22,0x41, 0x7F,0x40,0x40,0x40,0x40,
    0x7F,0x02,0x0C,0x02,0x7F, 0x7F,0x04,0x08,0x10,0x7F, 0x3E,0x41,0x41,0x41,0x3E,
    0x7F,0x09,0x09,0x09,0x06, 0x3E,0x41,0x51,0x21,0x5E, 0x7F,0x09,0x19,0x29,0x46,
    0x46,0x49,0x49,0x49,0x31, 0x01,0x01,0x7F,0x01,0x01, 0x3F,0x40,0x40,0x40,0x3F,
    0x1F,0x20,0x40,0x20,0x1F, 0x3F,0x40,0x38,0x40,0x3F, 0x63,0x14,0x08,0x14,0x63,
    0x07,0x08,0x70,0x08,0x07, 0x61,0x51,0x49,0x45,0x43, 0x00,0x7F,0x41,0x41,0x00,
    0x02,0x04,0x08,0x10,0x20, 0x00,0x41,0x41,0x7F,0x00, 0x04,0x02,0x01,0x02,0x04,
    0x40,0x40,0x40,0x40,0x40, 0x00,0x01,0x02,0x04,0x00, 0x20,0x54,0x54,0x54,0x78,
    0x7F,0x48,0x44,0x44,0x38, 0x38,0x44,0x44,0x44,0x20, 0x38,0x44,0x44,0x48,0x7F,
    0x38,0x54,0x54,0x54,0x18, 0x08,0x7E,0x09,0x01,0x02, 0x0C,0x52,0x52,0x52,0x3E,
    0x7F,0x08,0x04,0x04,0x78, 0x00,0x44,0x7D,0x40,0x00, 0x20,0x40,0x44,0x3D,0x00,
    0x7F,0x10,0x28,0x44,0x00, 0x00,0x41,0x7F,0x40,0x00, 0x7C,0x04,0x18,0x04,0x78,
    0x7C,0x08,0x04,0x04,0x78, 0x38,0x44,0x44,0x44,0x38, 0x7C,0x14,0x14,0x14,0x08,
    0x08,0x14,0x14,0x18,0x7C, 0x7C,0x08,0x04,0x04,0x08, 0x48,0x54,0x54,0x54,0x20,
    0x04,0x3F,0x44,0x40,0x20, 0x3C,0x40,0x40,0x20,0x7C, 0x1C,0x20,0x40,0x20,0x1C,
    0x3C,0x40,0x30,0x40,0x3C, 0x44,0x28,0x10,0x28,0x44, 0x0C,0x50,0x50,0x50,0x3C,
    0x44,0x64,0x54,0x4C,0x44, 0x00,0x08,0x36,0x41,0x00, 0x00,0x00,0x7F,0x00,0x00,
    0x00,0x41,0x36,0x08,0x00, 0x10,0x08,0x08,0x10,0x08
};

struct St77922InitCmd {
    uint8_t  cmd;
    uint8_t  data[20];
    uint8_t  len;
    uint16_t delayMs;
};

// Bang khoi tao GOC CHINH HANG cua LCDWIKI ES3C35P (ydedox/st77922 Example_01)
static const St77922InitCmd ES3C35P_INIT_CMDS[] = {
    {0xF1, {0x00}, 1, 0},
    {0x60, {0x00, 0x00, 0x00}, 3, 0},
    {0x65, {0x80}, 1, 0},
    {0x79, {0x06}, 1, 0},
    {0x7B, {0x00, 0x08, 0x08}, 3, 0},
    {0x80, {0x55, 0x62, 0x2F, 0x17, 0xF0, 0x52, 0x70, 0xD2, 0x52, 0x62, 0xEA}, 11, 0},
    {0x81, {0x26, 0x52, 0x72, 0x27}, 4, 0},
    {0x84, {0x92, 0x25}, 2, 0},
    {0x87, {0x10, 0x10, 0x58, 0x00, 0x02, 0x3A}, 6, 0},
    {0x88, {0x00, 0x00, 0x2C, 0x10, 0x04, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x06}, 15, 0},
    {0x89, {0x00, 0x00, 0x00}, 3, 0},
    {0x8A, {0x13, 0x00, 0x2C, 0x00, 0x00, 0x2C, 0x10, 0x10, 0x00, 0x3E, 0x19}, 11, 0},
    {0x8B, {0x15, 0xB1, 0xB1, 0x44, 0x96, 0x2C, 0x10, 0x97, 0x8E}, 9, 0},
    {0x8C, {0x1D, 0xB1, 0xB1, 0x44, 0x96, 0x2C, 0x10, 0x50, 0x0F, 0x01, 0xC5, 0x12, 0x09}, 13, 0},
    {0x8D, {0x0C}, 1, 0},
    {0x8E, {0x33, 0x01, 0x0C, 0x13, 0x01, 0x01}, 6, 0},
    {0xB3, {0x00, 0x30}, 2, 0},
    {0xF1, {0x00}, 1, 0},
    {0x71, {0xD0}, 1, 0},
    {0x66, {0x02, 0x3F}, 2, 0},
    {0xBE, {0x26, 0x00, 0x9D}, 3, 0},
    {0x70, {0x01, 0xA0, 0x11, 0x40, 0xE0, 0x00, 0x11, 0x69, 0x11, 0x00, 0x00, 0x1A}, 12, 0},
    {0x90, {0x04, 0x04, 0x55, 0x74, 0x00, 0x40, 0x43, 0x27, 0x27}, 9, 0},
    {0x91, {0x04, 0x04, 0x55, 0x75, 0x00, 0x40, 0x42, 0x27, 0x27}, 9, 0},
    {0x92, {0x04, 0x44, 0x55, 0xC0, 0x06, 0x00, 0x07, 0x05, 0x90, 0x27}, 10, 0},
    {0x93, {0x04, 0x43, 0x11, 0x00, 0x00, 0x00, 0x00, 0x05, 0x90, 0x27}, 10, 0},
    {0x94, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, 6, 0},
    {0x95, {0x96, 0x16, 0x00, 0x00, 0xFF}, 5, 0},
    {0x96, {0x44, 0x53, 0x03, 0x12, 0x23, 0x24, 0x06, 0x05, 0x94, 0x27, 0x00, 0x44}, 12, 0},
    {0x97, {0x44, 0x53, 0x47, 0x56, 0x20, 0x20, 0x02, 0x01, 0x94, 0x27, 0x00, 0x44}, 12, 0},
    {0xBA, {0x55, 0x94, 0x2D, 0x94, 0x27}, 5, 0},
    {0x9A, {0x40, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00}, 7, 0},
    {0x9B, {0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00}, 7, 0},
    {0x9C, {0x5C, 0x12, 0x00, 0x00, 0x10, 0x12, 0x00, 0x00, 0x10, 0x02, 0x00, 0x00, 0x00}, 13, 0},
    {0x9D, {0x8A, 0x51, 0x00, 0x00, 0x00, 0x80, 0x1E, 0x01}, 8, 0},
    {0x9E, {0x51, 0x00, 0x00, 0x00, 0x80, 0x1E, 0x01}, 7, 0},
    {0xB4, {0x1D, 0x1C, 0x1E, 0x0B, 0x14, 0x02, 0x13, 0x09, 0x1E, 0x00, 0x1E, 0x10}, 12, 0},
    {0xB5, {0x1D, 0x1C, 0x1E, 0x0A, 0x15, 0x03, 0x11, 0x08, 0x1E, 0x01, 0x1E, 0x12}, 12, 0},
    {0xB6, {0x77, 0x77, 0x00, 0x0A, 0xFF, 0x0A, 0xFF}, 7, 0},
    {0x86, {0xCD, 0x04, 0xB1, 0x02, 0x58, 0x12, 0x58, 0x0C, 0x13, 0x01, 0xA5, 0x00, 0xA5, 0xA5}, 14, 0},
    {0xB7, {0x07, 0x0A, 0x0E, 0x06, 0x05, 0x03, 0x2B, 0x03, 0x03, 0x42, 0x07, 0x10, 0x10, 0x2E, 0x3F, 0x0D}, 16, 0},
    {0xB8, {0x07, 0x0A, 0x0D, 0x05, 0x05, 0x02, 0x2B, 0x02, 0x03, 0x42, 0x06, 0x10, 0x0F, 0x2E, 0x3F, 0x0D}, 16, 0},
    {0xB9, {0x23, 0x23}, 2, 0},
    {0xBF, {0x10, 0x14, 0x14, 0x0B, 0x0B, 0x0B}, 6, 0},
    {0xF2, {0x00}, 1, 0},
    {0x73, {0x04, 0xDA, 0x12, 0x54, 0x47}, 5, 0},
    {0x77, {0x6B, 0x5B, 0xFD, 0xC3, 0xC5}, 5, 0},
    {0x7A, {0x15, 0x27}, 2, 0},
    {0x7B, {0x04, 0x57}, 2, 0},
    {0x7E, {0x01, 0x0E}, 2, 0},
    {0xBF, {0x36}, 1, 0},
    {0xE3, {0x40, 0x40}, 2, 0},
    {0xF0, {0x00}, 1, 0},
    {0xD0, {0x00}, 1, 0},
    {0x2A, {0x00, 0x00, 0x01, 0x3F}, 4, 0},
    {0x2B, {0x00, 0x00, 0x01, 0xDF}, 4, 0},
    {0x21, {0x00}, 0, 0},
    {0x11, {0x00}, 0, 120},
    {0x29, {0x00}, 0, 0},
    {0x2C, {0x00}, 0, 0},
    {0x3A, {0x01}, 1, 0},
    {0x36, {0x00}, 1, 0},
    {0x35, {0x01}, 1, 20}
};

class ST77922_GFX {
public:
    uint16_t* fb = nullptr; // Landscape 480x320 RGB565 trong PSRAM
    bool flipped = false;   // Xoay 180 do theo chieu cam day

private:
    spi_device_handle_t _spi = nullptr;
    uint16_t* _dmaStripe = nullptr; // 0x4000 pixels (32 KB) trong DMA SRAM noi
    uint8_t*  _cmdBuf    = nullptr; // 64 bytes DMA SRAM noi cho lenh QSPI
    static constexpr int STRIPE_ROWS  = 48; // 320 * 48 = 15360 pixels <= 0x4000 (10 stripes = 480)
    static constexpr int CHUNK_PIXELS = 0x4000;

    // Ghi 1 thanh ghi: opcode 0x02, dia chi 24-bit (reg << 8), tham so tren 1 line
    void writeCmd(uint8_t reg, const uint8_t* data, size_t len) {
        spi_transaction_ext_t t;
        memset(&t, 0, sizeof(t));
        t.base.flags   = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR;
        t.base.cmd     = 0x02;
        t.base.addr    = ((uint32_t)reg) << 8;
        t.command_bits = 8;
        t.address_bits = 24;
        if (len > 0 && data != nullptr && len <= 64) {
            memcpy(_cmdBuf, data, len);
            t.base.tx_buffer = _cmdBuf;
            t.base.length    = len * 8;
        }
        spi_device_polling_transmit(_spi, (spi_transaction_t*)&t);
    }

    // Ghi n pixels tu _dmaStripe: opcode 0x32, dia chi 0x003C00 (Write Memory Continue), 4-line QIO
    void writePixelsChunk(size_t numPixels) {
        spi_transaction_ext_t t;
        memset(&t, 0, sizeof(t));
        t.base.flags     = SPI_TRANS_MODE_QIO | SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR;
        t.base.cmd       = 0x32;
        t.base.addr      = 0x3C << 8; // 0x003C00
        t.command_bits   = 8;
        t.address_bits   = 24;
        t.base.tx_buffer = _dmaStripe;
        t.base.length    = numPixels * 16;
        spi_device_polling_transmit(_spi, (spi_transaction_t*)&t);
    }

public:
    bool begin() {
        // Giai phong GPIO hold + Mo khoa chan Reset TDDI GPIO 48 TRUOC khi khoi tao ST77922
        gpio_deep_sleep_hold_dis();
        gpio_hold_dis((gpio_num_t)PIN_LCD_BL);
        pinMode(48, OUTPUT);
        digitalWrite(48, LOW);
        delay(20);
        digitalWrite(48, HIGH);
        delay(200);

        fb = (uint16_t*)heap_caps_malloc(UI_W * UI_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!fb) {
            fb = (uint16_t*)malloc(UI_W * UI_H * sizeof(uint16_t));
        }
        _dmaStripe = (uint16_t*)heap_caps_malloc(CHUNK_PIXELS * sizeof(uint16_t), MALLOC_CAP_DMA);
        _cmdBuf    = (uint8_t*)heap_caps_malloc(64, MALLOC_CAP_DMA);

        if (!fb || !_dmaStripe || !_cmdBuf) {
            Serial.println("[LCD] Loi cap phat bo nho PSRAM/DMA!");
            return false;
        }

        spi_bus_config_t buscfg;
        memset(&buscfg, 0, sizeof(buscfg));
        buscfg.sclk_io_num     = PIN_LCD_SCK;
        buscfg.mosi_io_num     = PIN_LCD_D0;
        buscfg.miso_io_num     = PIN_LCD_D1;
        buscfg.quadwp_io_num   = PIN_LCD_D2;
        buscfg.quadhd_io_num   = PIN_LCD_D3;
        buscfg.max_transfer_sz = CHUNK_PIXELS * sizeof(uint16_t) + 8;
        buscfg.flags           = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_IOMUX_PINS | SPICOMMON_BUSFLAG_QUAD;

        esp_err_t err = spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO);
        if (err != ESP_OK) {
            Serial.printf("[LCD] spi_bus_initialize err=%d\n", (int)err);
            return false;
        }

        spi_device_interface_config_t devcfg;
        memset(&devcfg, 0, sizeof(devcfg));
        devcfg.command_bits   = 0;
        devcfg.address_bits   = 0;
        devcfg.mode           = 0;
        devcfg.clock_speed_hz = 80 * 1000 * 1000; // 80 MHz IOMUX QSPI chuan ES3C35P
        devcfg.spics_io_num   = PIN_LCD_CS;
        devcfg.flags          = SPI_DEVICE_HALFDUPLEX;
        devcfg.queue_size     = 17;

        err = spi_bus_add_device(SPI2_HOST, &devcfg, &_spi);
        if (err != ESP_OK) {
            Serial.printf("[LCD] spi_bus_add_device err=%d\n", (int)err);
            return false;
        }

        // Gui bang khoi tao chinh hang ES3C35P ST77922
        const size_t nCmds = sizeof(ES3C35P_INIT_CMDS) / sizeof(ES3C35P_INIT_CMDS[0]);
        for (size_t i = 0; i < nCmds; i++) {
            writeCmd(ES3C35P_INIT_CMDS[i].cmd, ES3C35P_INIT_CMDS[i].data, ES3C35P_INIT_CMDS[i].len);
            if (ES3C35P_INIT_CMDS[i].delayMs > 0) delay(ES3C35P_INIT_CMDS[i].delayMs);
        }

        fillScreen(COL_BG);
        flush();

        pinMode(PIN_LCD_BL, OUTPUT);
        digitalWrite(PIN_LCD_BL, HIGH);
        return true;
    }

    // Day toan bo Framebuffer 480x320 ra man hinh 320x480 qua 4-bit QSPI DMA (0x32 + 0x003C00)
    void flush() {
        if (!fb || !_dmaStripe || !_spi) return;

        // Dat cua so toan man hinh 1 lan duy nhat (0..319, 0..479) roi stream tiep tuc qua 0x3C
        uint8_t colData[4] = {0x00, 0x00, 0x01, 0x3F};
        uint8_t rowData[4] = {0x00, 0x00, 0x01, 0xDF};
        writeCmd(0x2A, colData, 4);
        writeCmd(0x2B, rowData, 4);

        for (int py0 = 0; py0 < LCD_NATIVE_H; py0 += STRIPE_ROWS) {
            int rows = STRIPE_ROWS;
            if (py0 + rows > LCD_NATIVE_H) rows = LCD_NATIVE_H - py0;

            uint16_t* dst = _dmaStripe;
            if (!flipped) {
                for (int r = 0; r < rows; r++) {
                    int lx = py0 + r;
                    for (int px = 0; px < LCD_NATIVE_W; px++) {
                        uint16_t c = fb[(319 - px) * UI_W + lx];
                        *dst++ = (uint16_t)((c >> 8) | (c << 8));
                    }
                }
            } else {
                for (int r = 0; r < rows; r++) {
                    int lx = 479 - (py0 + r);
                    for (int px = 0; px < LCD_NATIVE_W; px++) {
                        uint16_t c = fb[px * UI_W + lx];
                        *dst++ = (uint16_t)((c >> 8) | (c << 8));
                    }
                }
            }

            writePixelsChunk((size_t)(LCD_NATIVE_W * rows));
        }
    }

    // ==================== CAC HAM VE DO HOA 2D ====================

    inline void drawPixel(int x, int y, uint16_t color) {
        if ((unsigned)x < UI_W && (unsigned)y < UI_H) {
            fb[y * UI_W + x] = color;
        }
    }

    void fillScreen(uint16_t color) {
        if (!fb) return;
        uint32_t pair = ((uint32_t)color << 16) | color;
        uint32_t* p = (uint32_t*)fb;
        const size_t n = (UI_W * UI_H) / 2;
        for (size_t i = 0; i < n; i++) p[i] = pair;
    }

    void drawFastHLine(int x, int y, int w, uint16_t color) {
        if (y < 0 || y >= UI_H || w <= 0) return;
        if (x < 0) { w += x; x = 0; }
        if (x + w > UI_W) w = UI_W - x;
        if (w <= 0) return;
        uint16_t* p = &fb[y * UI_W + x];
        for (int i = 0; i < w; i++) p[i] = color;
    }

    void drawFastVLine(int x, int y, int h, uint16_t color) {
        if (x < 0 || x >= UI_W || h <= 0) return;
        if (y < 0) { h += y; y = 0; }
        if (y + h > UI_H) h = UI_H - y;
        if (h <= 0) return;
        uint16_t* p = &fb[y * UI_W + x];
        for (int i = 0; i < h; i++) { *p = color; p += UI_W; }
    }

    void fillRect(int x, int y, int w, int h, uint16_t color) {
        if (w <= 0 || h <= 0) return;
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x + w > UI_W) w = UI_W - x;
        if (y + h > UI_H) h = UI_H - y;
        if (w <= 0 || h <= 0) return;
        for (int r = y; r < y + h; r++) {
            uint16_t* p = &fb[r * UI_W + x];
            for (int c = 0; c < w; c++) p[c] = color;
        }
    }

    void drawRect(int x, int y, int w, int h, uint16_t color) {
        drawFastHLine(x, y, w, color);
        drawFastHLine(x, y + h - 1, w, color);
        drawFastVLine(x, y, h, color);
        drawFastVLine(x + w - 1, y, h, color);
    }

    void fillCircle(int x0, int y0, int r, uint16_t color) {
        if (r <= 0) { drawPixel(x0, y0, color); return; }
        drawFastVLine(x0, y0 - r, 2 * r + 1, color);
        int f = 1 - r, ddF_x = 1, ddF_y = -2 * r, x = 0, y = r;
        while (x < y) {
            if (f >= 0) { y--; ddF_y += 2; f += ddF_y; }
            x++; ddF_x += 2; f += ddF_x;
            drawFastVLine(x0 + x, y0 - y, 2 * y + 1, color);
            drawFastVLine(x0 - x, y0 - y, 2 * y + 1, color);
            drawFastVLine(x0 + y, y0 - x, 2 * x + 1, color);
            drawFastVLine(x0 - y, y0 - x, 2 * x + 1, color);
        }
    }

    void drawCircle(int x0, int y0, int r, uint16_t color) {
        int f = 1 - r, ddF_x = 1, ddF_y = -2 * r, x = 0, y = r;
        drawPixel(x0, y0 + r, color); drawPixel(x0, y0 - r, color);
        drawPixel(x0 + r, y0, color); drawPixel(x0 - r, y0, color);
        while (x < y) {
            if (f >= 0) { y--; ddF_y += 2; f += ddF_y; }
            x++; ddF_x += 2; f += ddF_x;
            drawPixel(x0 + x, y0 + y, color); drawPixel(x0 - x, y0 + y, color);
            drawPixel(x0 + x, y0 - y, color); drawPixel(x0 - x, y0 - y, color);
            drawPixel(x0 + y, y0 + x, color); drawPixel(x0 - y, y0 + x, color);
            drawPixel(x0 + y, y0 - x, color); drawPixel(x0 - y, y0 - x, color);
        }
    }

    void fillRoundRect(int x, int y, int w, int h, int r, uint16_t color) {
        if (w <= 0 || h <= 0) return;
        if (r < 0) r = 0;
        if (r * 2 > w) r = w / 2;
        if (r * 2 > h) r = h / 2;
        fillRect(x + r, y, w - 2 * r, h, color);
        int f = 1 - r, ddF_x = 1, ddF_y = -2 * r, cx = 0, cy = r;
        while (cx < cy) {
            if (f >= 0) { cy--; ddF_y += 2; f += ddF_y; }
            cx++; ddF_x += 2; f += ddF_x;
            drawFastVLine(x + w - r - 1 + cx, y + r - cy, h - 2 * r + 2 * cy, color);
            drawFastVLine(x + r - cx,         y + r - cy, h - 2 * r + 2 * cy, color);
            drawFastVLine(x + w - r - 1 + cy, y + r - cx, h - 2 * r + 2 * cx, color);
            drawFastVLine(x + r - cy,         y + r - cx, h - 2 * r + 2 * cx, color);
        }
    }

    void drawRoundRect(int x, int y, int w, int h, int r, uint16_t color) {
        if (r * 2 > w) r = w / 2;
        if (r * 2 > h) r = h / 2;
        drawFastHLine(x + r, y, w - 2 * r, color);
        drawFastHLine(x + r, y + h - 1, w - 2 * r, color);
        drawFastVLine(x, y + r, h - 2 * r, color);
        drawFastVLine(x + w - 1, y + r, h - 2 * r, color);
        int f = 1 - r, ddF_x = 1, ddF_y = -2 * r, cx = 0, cy = r;
        while (cx < cy) {
            if (f >= 0) { cy--; ddF_y += 2; f += ddF_y; }
            cx++; ddF_x += 2; f += ddF_x;
            drawPixel(x + r - cx,         y + r - cy,         color);
            drawPixel(x + r - cy,         y + r - cx,         color);
            drawPixel(x + w - r - 1 + cx, y + r - cy,         color);
            drawPixel(x + w - r - 1 + cy, y + r - cx,         color);
            drawPixel(x + w - r - 1 + cx, y + h - r - 1 + cy, color);
            drawPixel(x + w - r - 1 + cy, y + h - r - 1 + cx, color);
            drawPixel(x + r - cx,         y + h - r - 1 + cy, color);
            drawPixel(x + r - cy,         y + h - r - 1 + cx, color);
        }
    }

    void drawLine(int x0, int y0, int x1, int y1, uint16_t color) {
        int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
        int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        while (true) {
            drawPixel(x0, y0, color);
            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }

    void drawThickLine(int x0, int y0, int x1, int y1, int r, uint16_t color) {
        int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
        int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        while (true) {
            fillCircle(x0, y0, r, color);
            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }

    void fillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t color) {
        if (y0 > y1) { int t=y0; y0=y1; y1=t; t=x0; x0=x1; x1=t; }
        if (y1 > y2) { int t=y1; y1=y2; y2=t; t=x1; x1=x2; x2=t; }
        if (y0 > y1) { int t=y0; y0=y1; y1=t; t=x0; x0=x1; x1=t; }
        if (y0 == y2) {
            int minx = min(x0, min(x1, x2));
            int maxx = max(x0, max(x1, x2));
            drawFastHLine(minx, y0, maxx - minx + 1, color);
            return;
        }
        int dx01 = x1 - x0, dy01 = y1 - y0;
        int dx02 = x2 - x0, dy02 = y2 - y0;
        int dx12 = x2 - x1, dy12 = y2 - y1;
        int sa = 0, sb = 0;
        int last = (y1 == y2) ? y1 : y1 - 1;
        for (int y = y0; y <= last; y++) {
            int a = x0 + sa / dy01;
            int b = x0 + sb / dy02;
            sa += dx01; sb += dx02;
            if (a > b) { int t=a; a=b; b=t; }
            drawFastHLine(a, y, b - a + 1, color);
        }
        sa = dx12 * (last + 1 - y1);
        sb = dx02 * (last + 1 - y0);
        for (int y = last + 1; y <= y2; y++) {
            int a = x1 + sa / dy12;
            int b = x0 + sb / dy02;
            sa += dx12; sb += dx02;
            if (a > b) { int t=a; a=b; b=t; }
            drawFastHLine(a, y, b - a + 1, color);
        }
    }

    // Ve cung dong ho toc do (Arc Gauge): goc tinh theo do (135..405 do)
    void drawArc(int cx, int cy, int rInner, int rOuter, float degStart, float degEnd, uint16_t color) {
        if (degEnd <= degStart) return;
        float step = 0.9f;
        int rMid = (rInner + rOuter) / 2;
        int thick = max(1, (rOuter - rInner) / 2);
        for (float d = degStart; d <= degEnd; d += step) {
            float rad = d * 0.0174532925f;
            int px = cx + (int)roundf(cosf(rad) * rMid);
            int py = cy + (int)roundf(sinf(rad) * rMid);
            fillCircle(px, py, thick, color);
        }
    }

    // ==================== FONT CHU & SO 7 DOAN THE THAO ====================

    void drawChar(int x, int y, char c, uint16_t color, int scale = 1) {
        if (c < 32 || c > 126) c = '?';
        const uint8_t* glyph = &FONT5X7[(c - 32) * 5];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = pgm_read_byte(&glyph[col]);
            for (int row = 0; row < 7; row++) {
                if (bits & (1 << row)) {
                    if (scale == 1) drawPixel(x + col, y + row, color);
                    else fillRect(x + col * scale, y + row * scale, scale, scale, color);
                }
            }
        }
    }

    void drawText(int x, int y, const char* str, uint16_t color, int scale = 1) {
        if (!str) return;
        int cx = x;
        while (*str) {
            drawChar(cx, y, *str++, color, scale);
            cx += 6 * scale;
        }
    }

    int textWidth(const char* str, int scale = 1) {
        if (!str || !*str) return 0;
        return ((int)strlen(str) * 6 - 1) * scale;
    }

    void drawTextCentered(int cx, int y, const char* str, uint16_t color, int scale = 1) {
        drawText(cx - textWidth(str, scale) / 2, y, str, color, scale);
    }

    void drawTextRight(int rightX, int y, const char* str, uint16_t color, int scale = 1) {
        drawText(rightX - textWidth(str, scale), y, str, color, scale);
    }

    // Ve chu so 7-doan sac net kieu dong ho dua xe chuyen nghiep (RaceBox / MotoGP)
    // segMask: bit 0=A(top), 1=B(top-right), 2=C(bot-right), 3=D(bot), 4=E(bot-left), 5=F(top-left), 6=G(mid)
    void drawSevenSegDigit(int x, int y, int w, int h, int t, char ch, uint16_t onCol, uint16_t offCol = 0x10A3) {
        static const uint8_t SEG_MAP[11] = {
            0x3F, // 0
            0x06, // 1
            0x5B, // 2
            0x4F, // 3
            0x66, // 4
            0x6D, // 5
            0x7D, // 6
            0x07, // 7
            0x7F, // 8
            0x6F, // 9
            0x40  // '-'
        };
        uint8_t mask = 0;
        if (ch >= '0' && ch <= '9') mask = SEG_MAP[ch - '0'];
        else if (ch == '-') mask = SEG_MAP[10];
        else if (ch == ' ') mask = 0;

        int halfH = h / 2;
        int pad = max(1, t / 4);

        auto hSeg = [&](int sx, int sy, int sw, bool on) {
            uint16_t col = on ? onCol : offCol;
            if (!col) return;
            for (int i = 0; i < t; i++) {
                int inset = abs(i - t / 2);
                drawFastHLine(sx + inset, sy + i, sw - 2 * inset, col);
            }
        };
        auto vSeg = [&](int sx, int sy, int sh, bool on) {
            uint16_t col = on ? onCol : offCol;
            if (!col) return;
            for (int i = 0; i < t; i++) {
                int inset = abs(i - t / 2);
                drawFastVLine(sx + i, sy + inset, sh - 2 * inset, col);
            }
        };

        // A (top), G (middle), D (bottom)
        hSeg(x + t / 2 + pad, y,                 w - t - 2 * pad, (mask & 0x01) != 0);
        hSeg(x + t / 2 + pad, y + halfH - t / 2, w - t - 2 * pad, (mask & 0x40) != 0);
        hSeg(x + t / 2 + pad, y + h - t,         w - t - 2 * pad, (mask & 0x08) != 0);

        // F (top-left), B (top-right)
        vSeg(x,         y + t / 2 + pad, halfH - t / 2 - 2 * pad, (mask & 0x20) != 0);
        vSeg(x + w - t, y + t / 2 + pad, halfH - t / 2 - 2 * pad, (mask & 0x02) != 0);

        // E (bot-left), C (bot-right)
        vSeg(x,         y + halfH + pad, halfH - t / 2 - 2 * pad, (mask & 0x10) != 0);
        vSeg(x + w - t, y + halfH + pad, halfH - t / 2 - 2 * pad, (mask & 0x04) != 0);
    }

    // Ve chuoi so 7-doan ho tro dau ':' va '.' (VD: "01:24.85" hoac "128")
    int measureSevenSegString(const char* s, int digW, int thick, int spacing) {
        int total = 0;
        for (const char* p = s; *p; p++) {
            if (*p == ':' || *p == '.') total += thick + spacing * 2;
            else total += digW + spacing;
        }
        return total > 0 ? total - spacing : 0;
    }

    void drawSevenSegString(int x, int y, const char* s, int digW, int digH, int thick, int spacing, uint16_t onCol, uint16_t offCol = 0x10A3) {
        int cx = x;
        for (const char* p = s; *p; p++) {
            char c = *p;
            if (c == ':') {
                fillCircle(cx + thick / 2, y + digH / 3,     max(2, thick / 2), onCol);
                fillCircle(cx + thick / 2, y + 2 * digH / 3, max(2, thick / 2), onCol);
                cx += thick + spacing * 2;
            } else if (c == '.') {
                fillCircle(cx + thick / 2, y + digH - thick / 2, max(2, thick / 2), onCol);
                cx += thick + spacing * 2;
            } else {
                drawSevenSegDigit(cx, y, digW, digH, thick, c, onCol, offCol);
                cx += digW + spacing;
            }
        }
    }
};
