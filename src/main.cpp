#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Preferences.h>
#include <math.h>

#include "st77922_gfx.h"
#include "touch_es3c35p.h"
#include "gps_racer_core.h"
#include "png_tile.h"
#include "web_ui.h"

// ============================================================================
// CAU HINH WI-FI MAC DINH (Co the dien san Wi-Fi nha / Hotspot 4G dien thoai,
// hoac doi truc tiep tren giao dien Web http://192.168.4.1 ma khong can nap lai!)
// ============================================================================
static const char* DEFAULT_WIFI_SSID = "";          // VD: "iPhone cua Em"
static const char* DEFAULT_WIFI_PASS = "";          // VD: "12345678"

static const char* AP_FALLBACK_SSID  = "ESP32-GPS-Racer";
static const char* AP_FALLBACK_PASS  = "12345678";

#define PIN_BOOT_BTN 0

// Doi tuong toan cuc
ST77922_GFX   lcd;
TouchES3C35P  touch;
GpsRacerCore  gps;
WebServer     server(80);
Preferences   prefs;

enum UiTab { TAB_SPEED = 0, TAB_LAP = 1, TAB_MAP = 2, TAB_WIFI = 3 };
static UiTab currentTab = TAB_SPEED;

// Quan ly Wi-Fi & Quet mang tren man hinh cam ung 3.5"
static String   cfgSsid;
static String   cfgPass;
static bool     apActive        = false;
static uint32_t wifiAttemptMs   = 0;
static bool     wifiConnecting  = false;

struct ScannedWifiItem {
    String  ssid;
    int32_t rssi;
    bool    secure;
};
static constexpr int MAX_SCAN_WIFI = 5;
static ScannedWifiItem scanList[MAX_SCAN_WIFI];
static int   scanCount      = 0;
static bool  scanInProgress = false;
static bool  wifiSubDiag    = false; // false = Quan ly/Chon Wi-Fi, true = Chan doan GPS

// Trang thai Ban phim ao cam ung QWERTY tren man hinh 480x320
enum KbTarget { KB_NONE = 0, KB_WIFI_PASS = 1, KB_WIFI_SSID = 2 };
static KbTarget kbMode     = KB_NONE;
static String   kbSsidTmp;
static String   kbInput;
static bool     kbUpper    = false;
static bool     kbSym      = false;
static bool     kbShowPass = true;

// ==================== BO NHO DEM BAN DO LIVE TRONG PSRAM ====================
struct MapTileSlot {
    int      z  = -1;
    int      tx = -1;
    int      ty = -1;
    uint32_t lastUsed = 0;
    bool     valid = false;
    bool     failed = false;
    uint16_t* pixels = nullptr; // 256x256 RGB565 (128 KB / o)
};

static constexpr int TILE_CACHE_COUNT = 9; // Luoi 3x3 = 768x768 px phu kin man hinh 480x240
static MapTileSlot   tileCache[TILE_CACHE_COUNT];
static SemaphoreHandle_t tileMutex = nullptr;

static volatile int  reqZoom    = 16;
static volatile int  reqCenterX = -1;
static volatile int  reqCenterY = -1;
static volatile bool tileBusy   = false;
static volatile int  tilesLoadedCount = 0;

// Ham chuyen doi Kinh/Vi do sang toa do Pixel The Gioi (Web Mercator)
static void latLonToWorldPx(double lat, double lon, int zoom, double& wx, double& wy) {
    lat = constrain(lat, -85.0511, 85.0511);
    double n = (double)(1 << zoom) * 256.0;
    wx = ((lon + 180.0) / 360.0) * n;
    double rad = lat * 0.017453292519943295;
    wy = (1.0 - log(tan(rad) + 1.0 / cos(rad)) / 3.14159265358979323846) * 0.5 * n;
}

static const uint16_t* findCachedTileLocked(int z, int tx, int ty) {
    for (int i = 0; i < TILE_CACHE_COUNT; i++) {
        if (tileCache[i].valid && tileCache[i].z == z && tileCache[i].tx == tx && tileCache[i].ty == ty) {
            tileCache[i].lastUsed = millis();
            return tileCache[i].pixels;
        }
    }
    return nullptr;
}

static bool isTilePresentOrFailed(int z, int tx, int ty) {
    bool found = false;
    if (xSemaphoreTake(tileMutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        for (int i = 0; i < TILE_CACHE_COUNT; i++) {
            if (tileCache[i].z == z && tileCache[i].tx == tx && tileCache[i].ty == ty) {
                if (tileCache[i].valid || tileCache[i].failed) found = true;
                break;
            }
        }
        xSemaphoreGive(tileMutex);
    }
    return found;
}

// Tac vu ngam tren Core 0: Tai tile ban do Google Maps / Carto qua Wi-Fi
// khong bao gio lam khựng man hinh hay dong ho bam gio o Core 1!
static void mapTileWorkerTask(void* param) {
    uint8_t*  dlBuf     = (uint8_t*)heap_caps_malloc(96 * 1024, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint16_t* decodeTmp = (uint16_t*)heap_caps_malloc(256 * 256 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!dlBuf || !decodeTmp) {
        vTaskDelete(nullptr);
        return;
    }

    // Thu tu uu tien tai: O trung tam truoc, sau do 8 o xung quanh
    static const int DX[9] = {0,  0,  0, -1, 1, -1,  1, -1, 1};
    static const int DY[9] = {0, -1,  1,  0, 0, -1, -1,  1, 1};

    while (true) {
        if (WiFi.status() != WL_CONNECTED || reqCenterX < 0) {
            tileBusy = false;
            vTaskDelay(pdMS_TO_TICKS(250));
            continue;
        }

        int z  = reqZoom;
        int cx = reqCenterX;
        int cy = reqCenterY;
        int maxTile = (1 << z);

        int targetX = -1, targetY = -1;
        for (int k = 0; k < 9; k++) {
            int tx = (cx + DX[k] + maxTile) % maxTile;
            int ty = cy + DY[k];
            if (ty < 0 || ty >= maxTile) continue;
            if (!isTilePresentOrFailed(z, tx, ty)) {
                targetX = tx;
                targetY = ty;
                break;
            }
        }

        if (targetX < 0) {
            tileBusy = false;
            vTaskDelay(pdMS_TO_TICKS(180));
            continue;
        }

        tileBusy = true;
        bool decodedOk = false;

        // Thu 1: Google Maps Road Tile Tieng Viet (256x256 PNG)
        // Thu 2 (Du phong): Carto Voyager OSM Street Tile
        const char* urls[2] = {
            "https://mt1.google.com/vt/lyrs=m&x=%d&y=%d&z=%d&hl=vi",
            "https://a.basemaps.cartocdn.com/rastertiles/voyager/%d/%d/%d.png"
        };

        for (int provider = 0; provider < 2 && !decodedOk; provider++) {
            char url[160];
            if (provider == 0) snprintf(url, sizeof(url), urls[0], targetX, targetY, z);
            else               snprintf(url, sizeof(url), urls[1], z, targetX, targetY);

            WiFiClientSecure client;
            client.setInsecure();
            client.setTimeout(6);

            HTTPClient http;
            http.setConnectTimeout(4500);
            http.setTimeout(5000);
            http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
            http.setUserAgent("Mozilla/5.0 ESP32S3-GPSRacer/1.0");

            if (http.begin(client, url)) {
                int code = http.GET();
                int totalLen = http.getSize();
                if (code == HTTP_CODE_OK && (totalLen > 100 || totalLen == -1) && totalLen < 95 * 1024) {
                    WiFiClient* stream = http.getStreamPtr();
                    size_t got = 0;
                    uint32_t t0 = millis();
                    while (http.connected() && (totalLen < 0 || (int)got < totalLen) && (millis() - t0 < 5000)) {
                        size_t avail = stream->available();
                        if (avail > 0) {
                            size_t toRead = min(avail, (size_t)(96 * 1024 - got));
                            if (toRead == 0) break;
                            int r = stream->readBytes(dlBuf + got, toRead);
                            if (r > 0) got += (size_t)r;
                        } else {
                            vTaskDelay(pdMS_TO_TICKS(5));
                        }
                        if (totalLen < 0 && !stream->available() && got > 200) {
                            vTaskDelay(pdMS_TO_TICKS(25));
                            if (!stream->available()) break;
                        }
                    }
                    if (got > 100 && PngTile::decodeTile256(dlBuf, got, decodeTmp)) {
                        decodedOk = true;
                    }
                }
                http.end();
            }
        }

        // Luu ket qua vao bo nho dem PSRAM
        if (xSemaphoreTake(tileMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
            int victim = 0;
            uint32_t oldest = 0xFFFFFFFFUL;
            for (int i = 0; i < TILE_CACHE_COUNT; i++) {
                if (!tileCache[i].valid) { victim = i; break; }
                // Khong ghi de cac o dang nam trong luoi 3x3 hien tai
                bool inCurrent3x3 = (tileCache[i].z == z &&
                                     abs(tileCache[i].tx - cx) <= 1 &&
                                     abs(tileCache[i].ty - cy) <= 1);
                uint32_t score = tileCache[i].lastUsed + (inCurrent3x3 ? 600000UL : 0UL);
                if (score < oldest) {
                    oldest = score;
                    victim = i;
                }
            }
            tileCache[victim].z  = z;
            tileCache[victim].tx = targetX;
            tileCache[victim].ty = targetY;
            tileCache[victim].lastUsed = millis();
            if (decodedOk && tileCache[victim].pixels) {
                memcpy(tileCache[victim].pixels, decodeTmp, 256 * 256 * sizeof(uint16_t));
                tileCache[victim].valid  = true;
                tileCache[victim].failed = false;
                tilesLoadedCount++;
            } else {
                tileCache[victim].valid  = false;
                tileCache[victim].failed = true;
            }
            xSemaphoreGive(tileMutex);
        }

        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

static void clearFailedTiles() {
    if (!tileMutex) return;
    if (xSemaphoreTake(tileMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        for (int i = 0; i < TILE_CACHE_COUNT; i++) {
            if (tileCache[i].failed) {
                tileCache[i].z = -1;
                tileCache[i].failed = false;
            }
        }
        xSemaphoreGive(tileMutex);
    }
}

// ==================== KET NOI WI-FI & WEB SERVER ====================

static void startFallbackAP() {
    if (!apActive) {
        WiFi.mode(cfgSsid.length() > 0 ? WIFI_AP_STA : WIFI_AP);
        WiFi.softAP(AP_FALLBACK_SSID, AP_FALLBACK_PASS);
        apActive = true;
        Serial.printf("[WIFI] Da bat Wi-Fi AP: %s | IP: %s\n",
                      AP_FALLBACK_SSID, WiFi.softAPIP().toString().c_str());
    }
}

static void connectStaWifi() {
    if (cfgSsid.length() == 0) {
        startFallbackAP();
        return;
    }
    WiFi.mode(apActive ? WIFI_AP_STA : WIFI_STA);
    WiFi.begin(cfgSsid.c_str(), cfgPass.c_str());
    wifiAttemptMs  = millis();
    wifiConnecting = true;
    Serial.printf("[WIFI] Dang ket noi Wi-Fi: %s ...\n", cfgSsid.c_str());
}

static void startWifiScanAsync() {
    if (scanInProgress) return;
    WiFiMode_t m = WiFi.getMode();
    if (m == WIFI_OFF) WiFi.mode(WIFI_STA);
    else if (m == WIFI_AP) WiFi.mode(WIFI_AP_STA);

    if (wifiConnecting && WiFi.status() != WL_CONNECTED) {
        WiFi.disconnect(false);
        wifiConnecting = false;
    }
    WiFi.scanDelete();
    int res = WiFi.scanNetworks(true, false);
    if (res == WIFI_SCAN_RUNNING || res >= 0) {
        scanInProgress = true;
    }
}

static void pollWifiScanResults() {
    if (!scanInProgress) return;
    int n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING) return;
    if (n >= 0) {
        scanCount = 0;
        for (int i = 0; i < n && scanCount < MAX_SCAN_WIFI; i++) {
            String s = WiFi.SSID(i);
            s.trim();
            if (s.length() == 0) continue;
            bool dup = false;
            for (int j = 0; j < scanCount; j++) {
                if (scanList[j].ssid == s) { dup = true; break; }
            }
            if (!dup) {
                scanList[scanCount].ssid   = s;
                scanList[scanCount].rssi   = WiFi.RSSI(i);
                scanList[scanCount].secure = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
                scanCount++;
            }
        }
        WiFi.scanDelete();
    }
    scanInProgress = false;
}

static void saveAndConnectWifi(const String& ssid, const String& pass) {
    cfgSsid = ssid;
    cfgPass = pass;
    prefs.putString("ssid", cfgSsid);
    prefs.putString("pass", cfgPass);
    WiFi.disconnect(false);
    connectStaWifi();
}

static void forgetSavedWifi() {
    cfgSsid = "";
    cfgPass = "";
    prefs.remove("ssid");
    prefs.remove("pass");
    wifiConnecting = false;
    WiFi.disconnect(false);
    startFallbackAP();
}

static void handleWifiLifecycle() {
    pollWifiScanResults();
    if (scanInProgress || kbMode != KB_NONE) return;

    if (WiFi.status() == WL_CONNECTED) {
        if (wifiConnecting) {
            wifiConnecting = false;
            clearFailedTiles();
            Serial.printf("[WIFI] Da ket noi! IP: %s\n", WiFi.localIP().toString().c_str());
            // Tat AP phu sau khi da vao Wi-Fi de tang toc tai ban do HTTPS
            if (apActive) {
                WiFi.softAPdisconnect(true);
                WiFi.mode(WIFI_STA);
                apActive = false;
            }
        }
    } else {
        if (cfgSsid.length() > 0) {
            if (!wifiConnecting && (millis() - wifiAttemptMs > 15000)) {
                connectStaWifi();
            } else if (wifiConnecting && (millis() - wifiAttemptMs > 12000)) {
                wifiConnecting = false;
                startFallbackAP();
            }
        } else if (!apActive) {
            startFallbackAP();
        }
    }
}

static void setupWebRoutes() {
    server.on("/", HTTP_GET, []() {
        server.send_P(200, "text/html; charset=utf-8", WEB_DASHBOARD_HTML);
    });

    server.on("/api/state", HTTP_GET, []() {
        char timeStr[16];
        if (gps.timeValid) snprintf(timeStr, sizeof(timeStr), "%02d:%02d:%02d", gps.vnHour, gps.vnMin, gps.vnSec);
        else               strcpy(timeStr, "--:--:--");

        String json = "{";
        json += "\"fix\":" + String(gps.hasFix ? "true" : "false");
        json += ",\"sat\":" + String(gps.satellites);
        json += ",\"rx\":" + String(gps.rxBytes);
        json += ",\"hdop\":" + String(gps.hdop, 1);
        json += ",\"lat\":" + String(gps.lat, 6);
        json += ",\"lon\":" + String(gps.lon, 6);
        json += ",\"spd\":" + String(gps.speedKmh, 1);
        json += ",\"maxSpd\":" + String(gps.maxSpeedKmh, 1);
        json += ",\"dist\":" + String(gps.totalDistM, 1);
        json += ",\"run\":" + String(gps.timerRunning ? "true" : "false");
        json += ",\"autoGate\":" + String(gps.autoGateMode ? "true" : "false");
        json += ",\"gateSet\":" + String(gps.gateSet ? "true" : "false");
        json += ",\"gLat\":" + String(gps.gateLat, 6);
        json += ",\"gLon\":" + String(gps.gateLon, 6);
        json += ",\"curMs\":" + String(gps.getCurrentLapMs());
        json += ",\"curDist\":" + String(gps.curLapDistM, 1);
        json += ",\"best\":" + String(gps.bestLapIdx);
        json += ",\"time\":\"" + String(timeStr) + "\"";
        json += ",\"laps\":[";
        for (int i = 0; i < gps.lapCount; i++) {
            if (i > 0) json += ",";
            json += "{\"ms\":" + String(gps.laps[i].timeMs)
                  + ",\"dist\":" + String(gps.laps[i].distM, 1)
                  + ",\"max\":" + String(gps.laps[i].maxKmh, 1)
                  + ",\"avg\":" + String(gps.laps[i].avgKmh, 1) + "}";
        }
        json += "]}";
        server.send(200, "application/json", json);
    });

    server.on("/api/trail", HTTP_GET, []() {
        String out = "[";
        int step = (gps.trailCount > 250) ? 2 : 1;
        bool first = true;
        for (int i = 0; i < gps.trailCount; i += step) {
            if (!first) out += ",";
            first = false;
            out += "[" + String(gps.trail[i].lat, 6) + "," + String(gps.trail[i].lon, 6) + "]";
        }
        if (gps.hasFix) {
            if (!first) out += ",";
            out += "[" + String(gps.lat, 6) + "," + String(gps.lon, 6) + "]";
        }
        out += "]";
        server.send(200, "application/json", out);
    });

    server.on("/api/cmd", HTTP_POST, []() {
        String c = server.arg("c");
        if      (c == "start")      gps.startOrResume();
        else if (c == "pause")      gps.pauseTimer();
        else if (c == "lap")        { if (gps.timerRunning) gps.recordLapAndContinue(); else gps.startOrResume(); }
        else if (c == "reset")      gps.resetAllLaps();
        else if (c == "mode")       gps.autoGateMode = !gps.autoGateMode;
        else if (c == "gate")       gps.setGateHere();
        else if (c == "cleartrail") gps.resetTripStats();
        server.send(200, "text/plain", "OK");
    });

    server.on("/api/wifi", HTTP_POST, []() {
        String s = server.arg("ssid");
        String p = server.arg("pass");
        if (s.length() > 0) {
            cfgSsid = s;
            cfgPass = p;
            prefs.putString("ssid", cfgSsid);
            prefs.putString("pass", cfgPass);
            server.send(200, "text/plain", "SAVED");
            delay(150);
            WiFi.disconnect();
            connectStaWifi();
        } else {
            server.send(400, "text/plain", "MISSING_SSID");
        }
    });

    server.begin();
}

// ==================== GIAO DIEN MAN HINH CAM UNG 3.5" (480x320) ====================

static const char* compassDir8(float deg) {
    static const char* DIRS[8] = {"BAC", "D.BAC", "DONG", "D.NAM", "NAM", "T.NAM", "TAY", "T.BAC"};
    int idx = ((int)roundf(deg / 45.0f)) & 7;
    return DIRS[idx];
}

static void drawButton(int x, int y, int w, int h, const char* label, uint16_t bg, uint16_t fg, int scale = 1) {
    lcd.fillRoundRect(x, y, w, h, 7, bg);
    lcd.drawRoundRect(x, y, w, h, 7, COL_BORDER);
    int ty = y + (h - 7 * scale) / 2;
    lcd.drawTextCentered(x + w / 2, ty, label, fg, scale);
}

static void drawTopBar() {
    lcd.fillRect(0, 0, UI_W, 30, 0x08A3);
    lcd.drawFastHLine(0, 30, UI_W, COL_BORDER);

    // Trang thai GPS ben trai
    char gpsBuf[32];
    uint16_t gpsCol = COL_AMBER;
    if (gps.hasFix) {
        snprintf(gpsBuf, sizeof(gpsBuf), "GPS:%d SAT 5Hz", gps.satellites);
        gpsCol = COL_NEON;
    } else if (gps.rxBytes == 0 && millis() > 3500) {
        strcpy(gpsBuf, "KIEM TRA DAY TX!");
        gpsCol = COL_RED;
    } else {
        snprintf(gpsBuf, sizeof(gpsBuf), "DO GPS (%d SAT)", gps.satellites);
        gpsCol = COL_AMBER;
    }
    lcd.fillCircle(12, 15, 4, gpsCol);
    lcd.drawText(22, 11, gpsBuf, gpsCol, 1);

    // Trang thai Wi-Fi + IP o giua
    char wifiBuf[44];
    uint16_t wCol = COL_MUTED;
    if (WiFi.status() == WL_CONNECTED) {
        snprintf(wifiBuf, sizeof(wifiBuf), "WEB: %s", WiFi.localIP().toString().c_str());
        wCol = COL_CYAN;
    } else if (apActive) {
        strcpy(wifiBuf, "AP: 192.168.4.1");
        wCol = COL_AMBER;
    } else {
        strcpy(wifiBuf, "WIFI: DANG KET NOI...");
    }
    lcd.drawTextCentered(248, 11, wifiBuf, wCol, 1);

    // Gio GPS + Nut XOAY 180 do ben phai
    if (gps.timeValid) {
        char tBuf[12];
        snprintf(tBuf, sizeof(tBuf), "%02d:%02d", gps.vnHour, gps.vnMin);
        lcd.drawTextRight(416, 11, tBuf, COL_TEXT, 1);
    }
    lcd.fillRoundRect(424, 4, 50, 22, 5, COL_CARD2);
    lcd.drawRoundRect(424, 4, 50, 22, 5, COL_BORDER);
    lcd.drawTextCentered(449, 11, "XOAY", COL_TEXT, 1);
}

static void drawBottomNav() {
    const int y = 278;
    lcd.fillRect(0, y, UI_W, 42, 0x08A3);
    lcd.drawFastHLine(0, y, UI_W, COL_BORDER);

    const char* labels[4] = {"TOC DO", "VONG DUA", "BAN DO", "WIFI / GPS"};
    for (int i = 0; i < 4; i++) {
        int bx = 6 + i * 118;
        bool sel = ((int)currentTab == i);
        uint16_t bg = sel ? COL_CYAN : COL_CARD;
        uint16_t fg = sel ? 0x0000   : COL_TEXT;
        lcd.fillRoundRect(bx, y + 5, 112, 32, 7, bg);
        if (!sel) lcd.drawRoundRect(bx, y + 5, 112, 32, 7, COL_BORDER);
        lcd.drawTextCentered(bx + 56, y + 17, labels[i], fg, 1);
    }
}

// TAB 1: DONG HO TOC DO GPS (SPEEDOMETER)
static void drawTabSpeed() {
    // Khung dong ho ban nguyet ben trai (x=10..304, y=38..270)
    lcd.fillRoundRect(10, 38, 294, 232, 12, COL_CARD);
    lcd.drawRoundRect(10, 38, 294, 232, 12, COL_BORDER);

    int cx = 157, cy = 166;
    float maxScale = (gps.maxSpeedKmh > 120.0f || gps.speedKmh > 115.0f) ? 200.0f : 120.0f;

    // Vong cung nen (135 do -> 405 do = 270 do)
    lcd.drawArc(cx, cy, 88, 102, 135.0f, 405.0f, 0x1945);

    float ratio = constrain(gps.speedKmh / maxScale, 0.0f, 1.0f);
    if (ratio > 0.005f) {
        uint16_t arcCol = (ratio < 0.65f) ? COL_CYAN : ((ratio < 0.85f) ? COL_NEON : COL_RED);
        lcd.drawArc(cx, cy, 88, 102, 135.0f, 135.0f + ratio * 270.0f, arcCol);
    }

    // Vach chia toc do tren cung
    for (int i = 0; i <= 6; i++) {
        float deg = 135.0f + i * 45.0f;
        float rad = deg * 0.0174532925f;
        int x1 = cx + (int)roundf(cosf(rad) * 79.0f);
        int y1 = cy + (int)roundf(sinf(rad) * 79.0f);
        int x2 = cx + (int)roundf(cosf(rad) * 85.0f);
        int y2 = cy + (int)roundf(sinf(rad) * 85.0f);
        lcd.drawLine(x1, y1, x2, y2, COL_MUTED);
    }

    // Chu so 7-doan khong lo o tam
    int spdInt = (int)roundf(gps.speedKmh);
    char spdStr[8];
    snprintf(spdStr, sizeof(spdStr), "%d", spdInt);
    int w7 = lcd.measureSevenSegString(spdStr, 38, 7, 7);
    lcd.drawSevenSegString(cx - w7 / 2, cy - 34, spdStr, 38, 68, 7, 7,
                           gps.hasFix ? COL_WHITE : COL_AMBER, 0x10C3);

    char decBuf[16];
    int decDigit = ((int)roundf(gps.speedKmh * 10.0f)) % 10;
    snprintf(decBuf, sizeof(decBuf), ".%d KM/H", decDigit);
    lcd.drawTextCentered(cx, cy + 44, decBuf, COL_CYAN, 2);

    // Dong ho bam gio thu nho ngay duoi dong ho toc do neu dang chay vong
    if (gps.timerRunning || gps.lapCount > 0) {
        char lt[16], bar[36];
        GpsRacerCore::formatLapTime(gps.getCurrentLapMs(), lt, sizeof(lt));
        snprintf(bar, sizeof(bar), "V%d: %s", gps.lapCount + 1, lt);
        lcd.drawTextCentered(cx, 248, bar, gps.timerRunning ? COL_NEON : COL_MUTED, 1);
    } else {
        lcd.drawTextCentered(cx, 248, gps.hasFix ? "TIN HIEU VE TINH TOT" : "MANG ANTEN RA NGOAI TROI", COL_MUTED, 1);
    }

    // Cot 3 the thong so ben phai (x=312..470)
    char vBuf[24];

    // Card 1: Toc do Max (bam vao de reset)
    lcd.fillRoundRect(312, 38, 158, 72, 10, COL_CARD);
    lcd.drawRoundRect(312, 38, 158, 72, 10, COL_BORDER);
    lcd.drawText(322, 47, "TOC DO MAX", COL_MUTED, 1);
    lcd.drawTextRight(460, 47, "[XOA]", COL_AMBER, 1);
    snprintf(vBuf, sizeof(vBuf), "%.1f", gps.maxSpeedKmh);
    lcd.drawText(322, 66, vBuf, COL_RED, 3);
    lcd.drawTextRight(460, 88, "km/h", COL_MUTED, 1);

    // Card 2: Quang duong ODO
    lcd.fillRoundRect(312, 118, 158, 72, 10, COL_CARD);
    lcd.drawRoundRect(312, 118, 158, 72, 10, COL_BORDER);
    lcd.drawText(322, 127, "QUANG DUONG", COL_MUTED, 1);
    if (gps.totalDistM >= 1000.0) {
        snprintf(vBuf, sizeof(vBuf), "%.2f", gps.totalDistM / 1000.0);
        lcd.drawText(322, 148, vBuf, COL_NEON, 3);
        lcd.drawTextRight(460, 170, "km", COL_MUTED, 1);
    } else {
        snprintf(vBuf, sizeof(vBuf), "%d", (int)round(gps.totalDistM));
        lcd.drawText(322, 148, vBuf, COL_NEON, 3);
        lcd.drawTextRight(460, 170, "met", COL_MUTED, 1);
    }

    // Card 3: Huong la ban & Do chinh xac HDOP
    lcd.fillRoundRect(312, 198, 158, 72, 10, COL_CARD);
    lcd.drawRoundRect(312, 198, 158, 72, 10, COL_BORDER);
    lcd.drawText(322, 207, "HUONG & DO CAO", COL_MUTED, 1);
    snprintf(vBuf, sizeof(vBuf), "%s %.0fm", compassDir8(gps.courseDeg), gps.altitudeM);
    lcd.drawText(322, 228, vBuf, COL_TEXT, 2);
    snprintf(vBuf, sizeof(vBuf), "HDOP: %.1f", gps.hdop < 50 ? gps.hdop : 0.0f);
    lcd.drawText(322, 253, vBuf, COL_MUTED, 1);
}

// TAB 2: BAM GIO CHAY 1 VONG (LAP TIMER: BAM TAY + TU DONG QUA VACH GPS)
static void drawTabLap() {
    bool flashNewLap = (gps.lastLapFlashMs > 0 && (millis() - gps.lastLapFlashMs < 2200));

    // Khung dong ho bam gio chinh ben trai (x=10..292, y=38..198)
    uint16_t cardBg = flashNewLap ? 0x0264 : COL_CARD;
    lcd.fillRoundRect(10, 38, 282, 162, 10, cardBg);
    lcd.drawRoundRect(10, 38, 282, 162, 10, flashNewLap ? COL_NEON : COL_BORDER);

    // Nut chuyen che do Bam Tay <-> Tu Dong Vach GPS
    uint16_t modeBg = gps.autoGateMode ? 0x0A50 : COL_CARD2;
    lcd.fillRoundRect(18, 45, 266, 24, 6, modeBg);
    lcd.drawRoundRect(18, 45, 266, 24, 6, gps.autoGateMode ? COL_CYAN : COL_BORDER);
    lcd.drawTextCentered(151, 53,
        gps.autoGateMode ? "CHE DO: TU DONG QUA VACH GPS [DOI]" : "CHE DO: BAM TAY THU CONG [DOI]",
        gps.autoGateMode ? COL_CYAN : COL_TEXT, 1);

    // Dong ho MM:SS.CC 7-doan sac net
    char lapStr[16];
    uint32_t showMs = flashNewLap && gps.lapCount > 0
                      ? gps.laps[gps.lapCount - 1].timeMs
                      : gps.getCurrentLapMs();
    GpsRacerCore::formatLapTime(showMs, lapStr, sizeof(lapStr));

    int w7 = lcd.measureSevenSegString(lapStr, 25, 5, 5);
    lcd.drawSevenSegString(151 - w7 / 2, 84, lapStr, 25, 50, 5, 5,
                           flashNewLap ? COL_NEON : (gps.timerRunning ? COL_WHITE : COL_AMBER), 0x10C3);

    // Thong tin phu: Quang duong vong hien tai + Toc do tuc thoi
    char sub[48];
    if (flashNewLap && gps.lapCount > 0) {
        snprintf(sub, sizeof(sub), "DA CHOT VONG %d! (%.0f m)", gps.lapCount, gps.laps[gps.lapCount - 1].distM);
        lcd.drawTextCentered(151, 148, sub, COL_NEON, 1);
    } else {
        snprintf(sub, sizeof(sub), "VONG %d | %.0f m | %.1f km/h",
                 gps.lapCount + 1, gps.curLapDistM, gps.speedKmh);
        lcd.drawTextCentered(151, 148, sub, COL_CYAN, 1);
    }

    if (gps.autoGateMode) {
        const char* gateMsg = !gps.gateSet ? "Chua dat vach dich -> Bam [VACH GPS]"
                            : (gps.gateArmed ? "Da roi vach -> Qua vach se TU CHOT!" : "Chay ra xa >32m de kich hoat vach");
        lcd.drawTextCentered(151, 168, gateMsg, gps.gateArmed ? COL_NEON : COL_AMBER, 1);
    } else {
        lcd.drawTextCentered(151, 168, "Meo: Nhan nut cung BOOT cung chot vong!", COL_MUTED, 1);
    }

    // Hang nut dieu khien lon de bam (y=206..270)
    if (!gps.timerRunning) {
        drawButton(10,  206, 136, 62, (gps.pausedElapsedMs > 0) ? "TIEP TUC" : "BAT DAU", COL_NEON, 0x0000, 2);
    } else {
        drawButton(10,  206, 136, 62, "VONG MOI", COL_CYAN, 0x0000, 2);
    }

    if (gps.timerRunning) {
        drawButton(152, 206, 68, 62, "DUNG", COL_AMBER, 0x0000, 1);
    } else {
        drawButton(152, 206, 68, 62, "VACH GPS", COL_BLUE, COL_WHITE, 1);
    }
    drawButton(224, 206, 68, 62, "XOA", COL_RED, COL_WHITE, 1);

    // Bang lich su cac vong chay ben phai (x=300..470, y=38..268)
    lcd.fillRoundRect(300, 38, 170, 230, 10, COL_CARD);
    lcd.drawRoundRect(300, 38, 170, 230, 10, COL_BORDER);
    lcd.drawText(310, 47, "KET QUA TUNG VONG", COL_MUTED, 1);

    if (gps.bestLapIdx >= 0 && gps.bestLapIdx < gps.lapCount) {
        char bestStr[28], bt[16];
        GpsRacerCore::formatLapTime(gps.laps[gps.bestLapIdx].timeMs, bt, sizeof(bt));
        snprintf(bestStr, sizeof(bestStr), "BEST V%d: %s", gps.bestLapIdx + 1, bt);
        lcd.fillRoundRect(308, 62, 154, 22, 5, 0x0324);
        lcd.drawTextCentered(385, 69, bestStr, COL_NEON, 1);
    } else {
        lcd.drawTextCentered(385, 69, "BEST: --:--.--", COL_MUTED, 1);
    }

    lcd.drawFastHLine(308, 90, 154, COL_BORDER);

    if (gps.lapCount == 0) {
        lcd.drawTextCentered(385, 165, "Chua co vong nao", COL_MUTED, 1);
    } else {
        // Hien thi 6 vong moi nhat
        int startIdx = max(0, gps.lapCount - 6);
        int rowY = 98;
        for (int i = gps.lapCount - 1; i >= startIdx; i--) {
            bool isBest = (i == gps.bestLapIdx);
            char tBuf[16], lineL[16], lineR[16];
            GpsRacerCore::formatLapTime(gps.laps[i].timeMs, tBuf, sizeof(tBuf));
            snprintf(lineL, sizeof(lineL), "V%d%s", i + 1, isBest ? "*" : "");
            snprintf(lineR, sizeof(lineR), "%.0fm", gps.laps[i].distM);

            if (isBest) lcd.fillRoundRect(306, rowY - 3, 158, 22, 4, 0x0263);
            uint16_t c = isBest ? COL_NEON : COL_TEXT;
            lcd.drawText(312, rowY + 3, lineL, c, 1);
            lcd.drawText(346, rowY + 3, tBuf,  c, 1);
            lcd.drawTextRight(460, rowY + 3, lineR, COL_MUTED, 1);
            rowY += 27;
        }
    }
}

// TAB 3: BAN DO GOOGLE MAPS TRUC TIEP TREN MAN HINH 3.5" QUA WI-FI + QUY DAO VONG DUA
static void drawTabMap() {
    const int mapX = 0, mapY = 31, mapW = 480, mapH = 246;
    const int mapCx = mapX + mapW / 2;
    const int mapCy = mapY + mapH / 2;

    double centerWx = 0.0, centerWy = 0.0;
    latLonToWorldPx(gps.lat, gps.lon, reqZoom, centerWx, centerWy);

    reqCenterX = (int)floor(centerWx / 256.0);
    reqCenterY = (int)floor(centerWy / 256.0);

    bool anyTileDrawn = false;
    int maxTile = (1 << reqZoom);

    // Ve nen ban do tu bo nho dem PSRAM 3x3 (neu co Wi-Fi da tai tile)
    lcd.fillRect(mapX, mapY, mapW, mapH, 0x0903);

    if (tileMutex && xSemaphoreTake(tileMutex, pdMS_TO_TICKS(15)) == pdTRUE) {
        double topLeftWx = centerWx - (mapW / 2.0);
        double topLeftWy = centerWy - (mapH / 2.0);

        int tx0 = (int)floor(topLeftWx / 256.0);
        int ty0 = (int)floor(topLeftWy / 256.0);
        int tx1 = (int)floor((topLeftWx + mapW - 1) / 256.0);
        int ty1 = (int)floor((topLeftWy + mapH - 1) / 256.0);

        for (int ty = ty0; ty <= ty1; ty++) {
            if (ty < 0 || ty >= maxTile) continue;
            for (int tx = tx0; tx <= tx1; tx++) {
                int wrappedTx = ((tx % maxTile) + maxTile) % maxTile;
                const uint16_t* tilePx = findCachedTileLocked(reqZoom, wrappedTx, ty);
                int screenX0 = mapX + (int)floor(tx * 256.0 - topLeftWx);
                int screenY0 = mapY + (int)floor(ty * 256.0 - topLeftWy);

                if (tilePx) {
                    anyTileDrawn = true;
                    int sxStart = max(mapX, screenX0);
                    int syStart = max(mapY, screenY0);
                    int sxEnd   = min(mapX + mapW, screenX0 + 256);
                    int syEnd   = min(mapY + mapH, screenY0 + 256);
                    int copyW   = sxEnd - sxStart;
                    if (copyW > 0) {
                        for (int sy = syStart; sy < syEnd; sy++) {
                            int srcY = sy - screenY0;
                            int srcX = sxStart - screenX0;
                            memcpy(&lcd.fb[sy * UI_W + sxStart], &tilePx[srcY * 256 + srcX], copyW * sizeof(uint16_t));
                        }
                    }
                } else {
                    // Luoi cho khi dang tai tile
                    int gx = constrain(screenX0, mapX, mapX + mapW - 1);
                    int gy = constrain(screenY0, mapY, mapY + mapH - 1);
                    lcd.drawFastVLine(gx, mapY, mapH, 0x1185);
                    lcd.drawFastHLine(mapX, gy, mapW, 0x1185);
                }
            }
        }
        xSemaphoreGive(tileMutex);
    }

    // Neu khong co Wi-Fi, ve luoi Radar Vector chuyen nghiep
    if (!anyTileDrawn) {
        for (int gx = (mapCx % 40); gx < mapW; gx += 40) lcd.drawFastVLine(gx, mapY, mapH, 0x1144);
        for (int gy = mapY + ((mapCy - mapY) % 40); gy < mapY + mapH; gy += 40) lcd.drawFastHLine(0, gy, mapW, 0x1144);
        lcd.drawCircle(mapCx, mapCy, 55, 0x19E6);
        lcd.drawCircle(mapCx, mapCy, 110, 0x19E6);
    }

    // Ve duong chay GPS (Racing Line) len tren ban do!
    uint16_t trailCol = anyTileDrawn ? rgb565(230, 20, 90) : COL_CYAN;
    int prevSx = 0, prevSy = 0;
    bool hasPrev = false;
    for (int i = 0; i < gps.trailCount; i++) {
        double pWx, pWy;
        latLonToWorldPx(gps.trail[i].lat, gps.trail[i].lon, reqZoom, pWx, pWy);
        int sx = mapCx + (int)round(pWx - centerWx);
        int sy = mapCy + (int)round(pWy - centerWy);
        if (hasPrev) {
            if ((sx >= -40 && sx < UI_W + 40 && sy >= 0 && sy < UI_H) ||
                (prevSx >= -40 && prevSx < UI_W + 40 && prevSy >= 0 && prevSy < UI_H)) {
                lcd.drawThickLine(prevSx, prevSy, sx, sy, 1, trailCol);
            }
        }
        prevSx = sx;
        prevSy = sy;
        hasPrev = true;
    }

    // Ve Vach Dich GPS (neu da dat)
    if (gps.gateSet) {
        double gWx, gWy;
        latLonToWorldPx(gps.gateLat, gps.gateLon, reqZoom, gWx, gWy);
        int gx = mapCx + (int)round(gWx - centerWx);
        int gy = mapCy + (int)round(gWy - centerWy);
        if (gx >= 0 && gx < UI_W && gy >= mapY && gy < mapY + mapH) {
            lcd.drawCircle(gx, gy, 10, COL_NEON);
            lcd.fillCircle(gx, gy, 4, COL_NEON);
            lcd.drawText(gx + 8, gy - 4, "DICH", anyTileDrawn ? 0x0000 : COL_NEON, 1);
        }
    }

    // Ve mui ten vi tri xe hien tai o tam ban do
    float rad = (gps.courseDeg - 90.0f) * 0.0174532925f;
    int ax = mapCx + (int)roundf(cosf(rad) * 12.0f);
    int ay = mapCy + (int)roundf(sinf(rad) * 12.0f);
    int bx = mapCx + (int)roundf(cosf(rad + 2.5f) * 9.0f);
    int by = mapCy + (int)roundf(sinf(rad + 2.5f) * 9.0f);
    int cx2 = mapCx + (int)roundf(cosf(rad - 2.5f) * 9.0f);
    int cy2 = mapCy + (int)roundf(sinf(rad - 2.5f) * 9.0f);

    lcd.fillCircle(mapCx, mapCy, 13, 0xFFFF);
    lcd.fillCircle(mapCx, mapCy, 10, COL_BLUE);
    lcd.fillTriangle(ax, ay, bx, by, cx2, cy2, COL_WHITE);

    // Hop HUD Toc do & Vong dua goc tren trai ban do
    lcd.fillRoundRect(8, 38, 152, 54, 8, 0x0862);
    lcd.drawRoundRect(8, 38, 152, 54, 8, COL_CYAN);
    char hud1[24], hud2[24], lt[16];
    snprintf(hud1, sizeof(hud1), "%.1f km/h", gps.speedKmh);
    lcd.drawText(16, 46, hud1, COL_CYAN, 2);
    GpsRacerCore::formatLapTime(gps.getCurrentLapMs(), lt, sizeof(lt));
    snprintf(hud2, sizeof(hud2), "V%d: %s", gps.lapCount + 1, lt);
    lcd.drawText(16, 72, hud2, COL_NEON, 1);

    // Trang thai tai ban do goc duoi trai
    lcd.fillRoundRect(8, 248, 250, 22, 5, 0x0862);
    if (WiFi.status() != WL_CONNECTED) {
        lcd.drawText(14, 255, "RADAR OFFLINE (Ket noi WiFi de tai GG Map)", COL_AMBER, 1);
    } else if (tileBusy) {
        lcd.drawText(14, 255, "DANG TAI GOOGLE MAP QUA WIFI...", COL_CYAN, 1);
    } else {
        char zStr[40];
        snprintf(zStr, sizeof(zStr), "GOOGLE MAP LIVE | ZOOM %d", reqZoom);
        lcd.drawText(14, 255, zStr, COL_NEON, 1);
    }

    // Nut Zoom [+] [-] ben phai ban do
    drawButton(428, 42,  44, 44, "+", COL_CARD, COL_WHITE, 2);
    drawButton(428, 94,  44, 44, "-", COL_CARD, COL_WHITE, 2);
    drawButton(412, 228, 60, 40, "XOA VET", COL_CARD, COL_AMBER, 1);
}

// Ve cot song Wi-Fi 4 vach truc quan
static void drawWifiBars(int x, int y, int32_t rssi, uint16_t activeCol) {
    int bars = (rssi >= -60) ? 4 : ((rssi >= -70) ? 3 : ((rssi >= -82) ? 2 : 1));
    for (int b = 0; b < 4; b++) {
        int bh = 4 + b * 3;
        uint16_t c = (b < bars) ? activeCol : 0x2145;
        lcd.fillRect(x + b * 4, y + (13 - bh), 3, bh, c);
    }
}

// TAB 4: QUAN LY & CAI DAT WI-FI TRUC TIEP TREN MAN HINH CAM UNG + CHAN DOAN GPS
static void drawTabWifi() {
    // Thanh chuyen che do con tren cung cua Tab 4 (y = 35..61)
    drawButton(10,  35, 148, 26, "CHON MANG WIFI", !wifiSubDiag ? COL_CYAN : COL_CARD, !wifiSubDiag ? 0x0000 : COL_TEXT, 1);
    drawButton(164, 35, 142, 26, "CHAN DOAN GPS",  wifiSubDiag ? COL_CYAN : COL_CARD,  wifiSubDiag ? 0x0000 : COL_TEXT, 1);
    drawButton(312, 35, 76,  26, scanInProgress ? "DANG..." : "QUET LAI", COL_CARD2, COL_NEON, 1);
    drawButton(394, 35, 76,  26, "NHAP TEN", COL_CARD2, COL_AMBER, 1);

    char buf[52];

    if (!wifiSubDiag) {
        // === COT TRAI (x=10..196): TRANG THAI WIFI HIEN TAI & DIEU KHIEN NHANH ===
        lcd.fillRoundRect(10, 66, 186, 204, 10, COL_CARD);
        lcd.drawRoundRect(10, 66, 186, 204, 10, COL_BORDER);
        lcd.drawText(18, 75, "TRANG THAI KET NOI", COL_CYAN, 1);

        if (WiFi.status() == WL_CONNECTED) {
            lcd.drawText(18, 93, "DA KET NOI WIFI!", COL_NEON, 1);
            String curS = WiFi.SSID();
            if (curS.length() > 21) curS = curS.substring(0, 19) + "..";
            snprintf(buf, sizeof(buf), "SSID: %s", curS.c_str());
            lcd.drawText(18, 109, buf, COL_TEXT, 1);

            lcd.fillRoundRect(16, 125, 174, 42, 6, 0x0862);
            lcd.drawRoundRect(16, 125, 174, 42, 6, COL_NEON);
            lcd.drawTextCentered(103, 132, "LINK GOOGLE MAPS WEB:", COL_MUTED, 1);
            snprintf(buf, sizeof(buf), "http://%s", WiFi.localIP().toString().c_str());
            lcd.drawTextCentered(103, 148, buf, COL_NEON, 1);
        } else if (wifiConnecting && cfgSsid.length() > 0) {
            lcd.drawText(18, 93, "DANG KET NOI WIFI...", COL_CYAN, 1);
            String s = cfgSsid;
            if (s.length() > 20) s = s.substring(0, 18) + "..";
            snprintf(buf, sizeof(buf), "Mang: %s", s.c_str());
            lcd.drawText(18, 111, buf, COL_TEXT, 1);
            lcd.drawText(18, 132, "Cham mang ben phai de", COL_MUTED, 1);
            lcd.drawText(18, 146, "doi mat khau / mang khac", COL_MUTED, 1);
        } else {
            lcd.drawText(18, 93, "CHUA VAO WIFI!", COL_AMBER, 1);
            lcd.drawText(18, 111, "-> Cham ten WiFi o danh", COL_TEXT, 1);
            lcd.drawText(18, 126, "   sach ben phai de nhap", COL_TEXT, 1);
            lcd.drawText(18, 141, "   mat khau ngay tren man!", COL_NEON, 1);
        }

        drawButton(18, 176, 170, 38, apActive ? "AP ON: 192.168.4.1" : "BAT PHAT AP WIFI",
                   apActive ? 0x0A50 : COL_CARD2, COL_CYAN, 1);
        drawButton(18, 222, 170, 38, "QUEN / NGAT WIFI", COL_CARD2, COL_RED, 1);

        // === COT PHAI (x=204..470): DANH SACH MANG WIFI QUET DUOC (CHAM DE KET NOI) ===
        lcd.fillRoundRect(204, 66, 266, 204, 10, COL_CARD);
        lcd.drawRoundRect(204, 66, 266, 204, 10, COL_BORDER);
        lcd.drawText(214, 75, "CHAM CHON WIFI DE NHAP MK:", COL_CYAN, 1);

        if (scanInProgress) {
            lcd.drawTextCentered(337, 152, "DANG QUET CAC MANG WIFI...", COL_CYAN, 1);
            lcd.drawTextCentered(337, 170, "(Cho khoang 2 giay)", COL_MUTED, 1);
        } else if (scanCount == 0) {
            lcd.drawTextCentered(337, 146, "Chua co danh sach WiFi", COL_MUTED, 1);
            lcd.drawTextCentered(337, 166, "Bam [QUET LAI] goc tren phai!", COL_AMBER, 1);
        } else {
            String connectedSsid = (WiFi.status() == WL_CONNECTED) ? WiFi.SSID() : "";
            for (int i = 0; i < scanCount; i++) {
                int ry = 92 + i * 35;
                bool isCur = (connectedSsid.length() > 0 && connectedSsid == scanList[i].ssid);
                uint16_t rowBg = isCur ? 0x0324 : COL_CARD2;
                lcd.fillRoundRect(212, ry, 250, 31, 6, rowBg);
                lcd.drawRoundRect(212, ry, 250, 31, 6, isCur ? COL_NEON : COL_BORDER);

                drawWifiBars(220, ry + 9, scanList[i].rssi, isCur ? COL_NEON : COL_CYAN);

                String disp = scanList[i].ssid;
                if (disp.length() > 21) disp = disp.substring(0, 19) + "..";
                lcd.drawText(242, ry + 12, disp.c_str(), isCur ? COL_NEON : COL_WHITE, 1);

                if (isCur) {
                    lcd.drawTextRight(454, ry + 12, "DA VAO", COL_NEON, 1);
                } else {
                    lcd.drawTextRight(454, ry + 12, scanList[i].secure ? "[MK]" : "[MO]",
                                      scanList[i].secure ? COL_AMBER : COL_NEON, 1);
                }
            }
        }
    } else {
        // === CHE DO CHAN DOAN GPS NEO-6MV2 & SO DO 4 DAY ===
        lcd.fillRoundRect(10, 66, 460, 204, 10, COL_CARD);
        lcd.drawRoundRect(10, 66, 460, 204, 10, COL_BORDER);

        lcd.drawText(22, 78, "THONG SO PHAN CUNG GPS NEO-6MV2 (5Hz)", COL_CYAN, 1);
        snprintf(buf, sizeof(buf), "Cong UART: RX=IO44, TX=IO43 (9600bd)");
        lcd.drawText(22, 98, buf, COL_MUTED, 1);
        snprintf(buf, sizeof(buf), "Du lieu nhan: %lu bytes", (unsigned long)gps.rxBytes);
        lcd.drawText(22, 118, buf, gps.rxBytes > 0 ? COL_NEON : COL_RED, 1);
        snprintf(buf, sizeof(buf), "Goi NMEA hop le: %lu", (unsigned long)gps.validSentences);
        lcd.drawText(22, 138, buf, COL_TEXT, 1);
        snprintf(buf, sizeof(buf), "Ve tinh: %d SAT | HDOP: %.1f", gps.satellites, gps.hdop < 50 ? gps.hdop : 0.0f);
        lcd.drawText(22, 158, buf, gps.hasFix ? COL_NEON : COL_AMBER, 1);
        snprintf(buf, sizeof(buf), "Vi do : %.6f", gps.lat);
        lcd.drawText(22, 182, buf, COL_TEXT, 1);
        snprintf(buf, sizeof(buf), "Kinh do: %.6f", gps.lon);
        lcd.drawText(22, 202, buf, COL_TEXT, 1);

        lcd.drawFastVLine(255, 76, 184, COL_BORDER);
        lcd.drawText(270, 78, "SO DO 4 DAY GIAC [UART]:", COL_AMBER, 1);
        lcd.drawText(270, 104, "Day Do (5V)      -> VCC GPS", COL_RED, 1);
        lcd.drawText(270, 126, "Day Den (GND)    -> GND GPS", COL_TEXT, 1);
        lcd.drawText(270, 148, "Day Xanh (RX44)  -> TX GPS", COL_NEON, 1);
        lcd.drawText(270, 170, "Day Vang (TX43)  -> RX GPS", COL_CYAN, 1);
        lcd.drawText(270, 202, "* Dat mat gom anten huong", COL_MUTED, 1);
        lcd.drawText(270, 218, "  len troi ngoai san thoang", COL_MUTED, 1);
    }
}

// ==================== BAN PHIM AO CAM UNG QWERTY (480x320) ====================

static const char* kbRowChars(int row) {
    if (kbSym) {
        if (row == 0) return "!@#$%^&*()";
        if (row == 1) return "-_=+[]{}\\|";
        if (row == 2) return ";:'\",./?~";
        return "`<>^+=_";
    }
    if (row == 0) return "1234567890";
    if (row == 1) return kbUpper ? "QWERTYUIOP" : "qwertyuiop";
    if (row == 2) return kbUpper ? "ASDFGHJKL"  : "asdfghjkl";
    return kbUpper ? "ZXCVBNM" : "zxcvbnm";
}

static void drawKeyboardModal() {
    lcd.fillScreen(COL_BG);

    // Thanh tieu de + O nhap chu (y = 6..46)
    drawButton(6, 6, 58, 40, "HUY", COL_RED, COL_WHITE, 1);

    lcd.fillRoundRect(68, 6, 314, 40, 7, 0x0408);
    lcd.drawRoundRect(68, 6, 314, 40, 7, COL_CYAN);

    char title[48];
    if (kbMode == KB_WIFI_SSID) {
        strcpy(title, "NHAP TEN MANG WIFI (SSID):");
    } else {
        String s = kbSsidTmp;
        if (s.length() > 22) s = s.substring(0, 20) + "..";
        snprintf(title, sizeof(title), "MAT KHAU WIFI: %s", s.c_str());
    }
    lcd.drawText(76, 11, title, COL_MUTED, 1);

    // Chuoi dang go (co con tro nhap nhay '_')
    String shown;
    if (kbMode == KB_WIFI_PASS && !kbShowPass && kbInput.length() > 0) {
        for (size_t i = 0; i + 1 < kbInput.length(); i++) shown += '*';
        shown += kbInput[kbInput.length() - 1];
    } else {
        shown = kbInput;
    }
    if (shown.length() > 23) shown = shown.substring(shown.length() - 23);
    if ((millis() / 400) % 2 == 0) shown += "_";
    lcd.drawText(76, 26, shown.c_str(), COL_WHITE, 2);

    drawButton(386, 6, 88, 40, (kbMode == KB_WIFI_SSID) ? "TIEP ->" : "KET NOI", COL_NEON, 0x0000, 1);

    // Hang 0 (10 phim: So / Ky hieu, y = 52..96)
    const char* r0 = kbRowChars(0);
    for (int i = 0; i < 10; i++) {
        char lb[2] = {r0[i], 0};
        drawButton(5 + i * 47, 52, 45, 44, lb, COL_CARD2, COL_CYAN, 2);
    }

    // Hang 1 (10 phim: QWERTYUIOP, y = 100..144)
    const char* r1 = kbRowChars(1);
    for (int i = 0; i < 10; i++) {
        char lb[2] = {r1[i], 0};
        drawButton(5 + i * 47, 100, 45, 44, lb, COL_CARD, COL_WHITE, 2);
    }

    // Hang 2 (9 phim: ASDFGHJKL, y = 148..192)
    const char* r2 = kbRowChars(2);
    for (int i = 0; i < 9; i++) {
        char lb[2] = {r2[i], 0};
        drawButton(28 + i * 47, 148, 45, 44, lb, COL_CARD, COL_WHITE, 2);
    }

    // Hang 3 (SHIFT + 7 phim ZXCVBNM + XOA LUI, y = 196..240)
    drawButton(5, 196, 64, 44, kbUpper ? "HOA*" : "a/A", kbUpper ? COL_CYAN : COL_CARD2, kbUpper ? 0x0000 : COL_TEXT, 1);
    const char* r3 = kbRowChars(3);
    for (int i = 0; i < 7; i++) {
        char lb[2] = {r3[i], 0};
        drawButton(73 + i * 47, 196, 45, 44, lb, COL_CARD, COL_WHITE, 2);
    }
    drawButton(404, 196, 71, 44, "<- XOA", COL_AMBER, 0x0000, 1);

    // Hang 4 (Phim chuc nang duoi cung, y = 246..312)
    drawButton(5,   246, 76, 62, kbSym ? "ABC" : "#+=", kbSym ? COL_CYAN : COL_CARD2, kbSym ? 0x0000 : COL_TEXT, 1);
    drawButton(85,  246, 82, 62, kbShowPass ? "AN MK" : "HIEN MK", COL_CARD2, COL_TEXT, 1);
    drawButton(171, 246, 146, 62, "DAU CACH", COL_CARD, COL_WHITE, 1);
    drawButton(321, 246, 68, 62, "XOA HET", COL_CARD2, COL_RED, 1);
    drawButton(393, 246, 82, 62, (kbMode == KB_WIFI_SSID) ? "TIEP ->" : "LUU WIFI", COL_NEON, 0x0000, 1);
}

static void submitKeyboardModal() {
    if (kbMode == KB_WIFI_SSID) {
        kbInput.trim();
        if (kbInput.length() > 0) {
            kbSsidTmp = kbInput;
            kbInput   = (kbSsidTmp == cfgSsid) ? cfgPass : "";
            kbMode    = KB_WIFI_PASS;
            kbSym     = false;
        }
    } else if (kbMode == KB_WIFI_PASS) {
        String targetSsid = kbSsidTmp;
        String targetPass = kbInput;
        kbMode = KB_NONE;
        saveAndConnectWifi(targetSsid, targetPass);
    }
}

static void handleKeyboardTouch() {
    int tx = touch.x;
    int ty = touch.y;

    // Thanh tren cung: HUY hoac KET NOI
    if (ty >= 4 && ty <= 48) {
        if (tx <= 66) {
            kbMode = KB_NONE;
            return;
        }
        if (tx >= 384) {
            submitKeyboardModal();
            return;
        }
        return;
    }

    // Hang 0 (y = 52..96)
    if (ty >= 52 && ty < 98) {
        int idx = (tx - 5) / 47;
        if (idx >= 0 && idx < 10 && kbInput.length() < 63) {
            kbInput += kbRowChars(0)[idx];
        }
        return;
    }
    // Hang 1 (y = 100..144)
    if (ty >= 100 && ty < 146) {
        int idx = (tx - 5) / 47;
        if (idx >= 0 && idx < 10 && kbInput.length() < 63) {
            kbInput += kbRowChars(1)[idx];
        }
        return;
    }
    // Hang 2 (y = 148..192)
    if (ty >= 148 && ty < 194) {
        int idx = (tx - 28) / 47;
        if (tx >= 28 && idx >= 0 && idx < 9 && kbInput.length() < 63) {
            kbInput += kbRowChars(2)[idx];
        }
        return;
    }
    // Hang 3 (y = 196..240)
    if (ty >= 196 && ty < 242) {
        if (tx < 71) {
            kbUpper = !kbUpper;
        } else if (tx >= 402) {
            if (kbInput.length() > 0) kbInput.remove(kbInput.length() - 1);
        } else {
            int idx = (tx - 73) / 47;
            if (idx >= 0 && idx < 7 && kbInput.length() < 63) {
                kbInput += kbRowChars(3)[idx];
            }
        }
        return;
    }
    // Hang 4 (y = 246..316)
    if (ty >= 244) {
        if (tx < 83) {
            kbSym = !kbSym;
        } else if (tx < 169) {
            kbShowPass = !kbShowPass;
        } else if (tx < 319) {
            if (kbInput.length() < 63) kbInput += ' ';
        } else if (tx < 391) {
            kbInput = "";
        } else {
            submitKeyboardModal();
        }
    }
}

// ==================== XU LY SU KIEN CHAM MAN HINH & NUT BOOT ====================

static void handleTouchInput() {
    touch.update();
    if (!touch.justPressed) return;

    // Neu Ban phim ao dang mo -> xu ly toan man hinh cho ban phim!
    if (kbMode != KB_NONE) {
        handleKeyboardTouch();
        return;
    }

    // Nut XOAY 180 do tren thanh trang thai
    if (touch.tappedIn(420, 0, 60, 32)) {
        lcd.flipped   = !lcd.flipped;
        touch.flipped = lcd.flipped;
        prefs.putBool("flip", lcd.flipped);
        return;
    }

    // Thanh chuyen Tab duoi cung (y = 276..320)
    if (touch.y >= 276) {
        int idx = constrain(touch.x / 120, 0, 3);
        currentTab = (UiTab)idx;
        if (currentTab == TAB_WIFI && scanCount == 0 && !scanInProgress) {
            startWifiScanAsync();
        }
        return;
    }

    // Su kien rieng tung Tab
    if (currentTab == TAB_SPEED) {
        // Cham vao the TOC DO MAX de xoa thong ke chuyen di
        if (touch.tappedIn(312, 38, 158, 72)) {
            gps.resetTripStats();
        }
    } else if (currentTab == TAB_LAP) {
        // Doi che do Bam Tay <-> Tu dong Vach Dich GPS
        if (touch.tappedIn(14, 42, 274, 30)) {
            gps.autoGateMode = !gps.autoGateMode;
            if (gps.autoGateMode && !gps.gateSet && gps.hasFix) {
                gps.setGateHere();
            }
        }
        // Nut BAT DAU / VONG MOI
        else if (touch.tappedIn(10, 206, 136, 62)) {
            if (!gps.timerRunning) gps.startOrResume();
            else                   gps.recordLapAndContinue();
        }
        // Nut DUNG / VACH GPS
        else if (touch.tappedIn(152, 206, 68, 62)) {
            if (gps.timerRunning) gps.pauseTimer();
            else {
                gps.setGateHere();
                gps.autoGateMode = true;
            }
        }
        // Nut XOA
        else if (touch.tappedIn(224, 206, 68, 62)) {
            gps.resetAllLaps();
        }
    } else if (currentTab == TAB_MAP) {
        // Zoom [+]
        if (touch.tappedIn(422, 38, 54, 50)) {
            if (reqZoom < 18) reqZoom = reqZoom + 1;
        }
        // Zoom [-]
        else if (touch.tappedIn(422, 92, 54, 50)) {
            if (reqZoom > 12) reqZoom = reqZoom - 1;
        }
        // Xoa vet duong chay
        else if (touch.tappedIn(408, 224, 68, 46)) {
            gps.resetTripStats();
        }
    } else if (currentTab == TAB_WIFI) {
        // Thanh nut con tren cung Tab 4
        if (touch.tappedIn(10, 32, 150, 30)) {
            wifiSubDiag = false;
        } else if (touch.tappedIn(164, 32, 144, 30)) {
            wifiSubDiag = true;
        } else if (touch.tappedIn(310, 32, 80, 30)) {
            wifiSubDiag = false;
            startWifiScanAsync();
        } else if (touch.tappedIn(392, 32, 80, 30)) {
            // Nhap thu cong ten WiFi (SSID) bang ban phim cam ung
            kbSsidTmp = "";
            kbInput   = cfgSsid;
            kbUpper   = false;
            kbSym     = false;
            kbMode    = KB_WIFI_SSID;
        } else if (!wifiSubDiag) {
            // Nut BAT PHAT AP WIFI
            if (touch.tappedIn(16, 174, 174, 42)) {
                if (!apActive) startFallbackAP();
                else if (WiFi.status() == WL_CONNECTED) {
                    WiFi.softAPdisconnect(true);
                    WiFi.mode(WIFI_STA);
                    apActive = false;
                }
            }
            // Nut QUEN / NGAT WIFI
            else if (touch.tappedIn(16, 220, 174, 42)) {
                forgetSavedWifi();
            }
            // Cham chon 1 trong 5 mang WiFi quet duoc ben cot phai
            else if (touch.x >= 210 && touch.x <= 466 && touch.y >= 90 && touch.y <= 268 && !scanInProgress) {
                int row = (touch.y - 92) / 35;
                if (row >= 0 && row < scanCount) {
                    if (!scanList[row].secure) {
                        saveAndConnectWifi(scanList[row].ssid, "");
                    } else {
                        kbSsidTmp  = scanList[row].ssid;
                        kbInput    = (kbSsidTmp == cfgSsid) ? cfgPass : "";
                        kbUpper    = false;
                        kbSym      = false;
                        kbShowPass = true;
                        kbMode     = KB_WIFI_PASS;
                    }
                }
            }
        }
    }
}

static void handleBootButton() {
    static bool     btnPrev   = false;
    static uint32_t pressMs   = 0;
    static bool     longFired = false;

    bool pressed = (digitalRead(PIN_BOOT_BTN) == LOW);
    uint32_t now = millis();

    if (pressed && !btnPrev) {
        pressMs   = now;
        longFired = false;
    } else if (pressed && btnPrev && !longFired && (now - pressMs > 1000)) {
        // Nhan giu 1 giay -> Tam dung hoac Xoa vong
        longFired = true;
        if (gps.timerRunning) gps.pauseTimer();
        else                  gps.resetAllLaps();
    } else if (!pressed && btnPrev && !longFired && (now - pressMs > 40)) {
        // Nhan nha nhanh -> Bat dau hoac Chot 1 vong!
        if (!gps.timerRunning) gps.startOrResume();
        else                   gps.recordLapAndContinue();
    }
    btnPrev = pressed;
}

// ==================== SETUP & LOOP ====================

void setup() {
    Serial.begin(115200);
    pinMode(PIN_BOOT_BTN, INPUT_PULLUP);

    prefs.begin("gpsracer", false);
    bool savedFlip = prefs.getBool("flip", false);
    cfgSsid = prefs.getString("ssid", DEFAULT_WIFI_SSID);
    cfgPass = prefs.getString("pass", DEFAULT_WIFI_PASS);
    if (strlen(DEFAULT_WIFI_SSID) > 0 && cfgSsid.length() == 0) {
        cfgSsid = DEFAULT_WIFI_SSID;
        cfgPass = DEFAULT_WIFI_PASS;
    }

    // 1. Khoi tao man hinh QSPI ST77922 + Cam ung dien dung (GPIO 48 da mo khoa trong lcd.begin)
    lcd.flipped = savedFlip;
    lcd.begin();
    touch.flipped = savedFlip;
    touch.begin();

    // Man hinh chao khoi dong nhanh
    lcd.fillScreen(COL_BG);
    lcd.drawTextCentered(240, 120, "ESP32-S3 GPS RACER 3.5\"", COL_CYAN, 2);
    lcd.drawTextCentered(240, 152, "TOC DO 5Hz | LAP TIMER | GOOGLE MAPS", COL_NEON, 1);
    lcd.flush();

    // 2. Cap phat 9 o nho dem ban do trong 8MB PSRAM
    tileMutex = xSemaphoreCreateMutex();
    for (int i = 0; i < TILE_CACHE_COUNT; i++) {
        tileCache[i].pixels = (uint16_t*)heap_caps_malloc(256 * 256 * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }

    // 3. Khoi dong GPS NEO-6MV2 tren cong UART (RX=44, TX=43)
    gps.begin();

    // 4. Khoi dong Wi-Fi + Web Server + Tac vu tai ban do tren Core 0
    if (cfgSsid.length() > 0) {
        startFallbackAP();
        connectStaWifi();
    } else {
        startFallbackAP();
        startWifiScanAsync();
    }
    setupWebRoutes();

    xTaskCreatePinnedToCore(mapTileWorkerTask, "mapWorker", 16384, nullptr, 1, nullptr, 0);
}

void loop() {
    gps.update();
    server.handleClient();
    handleWifiLifecycle();
    handleTouchInput();
    handleBootButton();

    // Pre-fetch ngam ban do Google Maps quanh vi tri xe ngay ca khi dang o Tab Toc Do / Vong Dua
    static uint32_t lastTileSyncMs = 0;
    uint32_t now = millis();
    if (now - lastTileSyncMs >= 500) {
        lastTileSyncMs = now;
        double wx = 0.0, wy = 0.0;
        latLonToWorldPx(gps.lat, gps.lon, reqZoom, wx, wy);
        reqCenterX = (int)floor(wx / 256.0);
        reqCenterY = (int)floor(wy / 256.0);
    }

    // Cap nhat giao dien 3.5" o ~25 FPS muot ma
    static uint32_t lastFrameMs = 0;
    if (now - lastFrameMs >= 40) {
        lastFrameMs = now;
        if (kbMode != KB_NONE) {
            drawKeyboardModal();
        } else {
            lcd.fillScreen(COL_BG);
            drawTopBar();
            switch (currentTab) {
                case TAB_SPEED: drawTabSpeed(); break;
                case TAB_LAP:   drawTabLap();   break;
                case TAB_MAP:   drawTabMap();   break;
                case TAB_WIFI:  drawTabWifi();  break;
            }
            drawBottomNav();
        }
        lcd.flush();
    }
}
