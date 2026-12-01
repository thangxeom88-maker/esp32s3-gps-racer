#pragma once
#include <Arduino.h>
#include <math.h>
#include <string.h>

// ============================================================================
// Bo xu ly GPS NEO-6MV2 (NMEA + 5Hz UBX) + Bam gio Vong dua (Lap Timer)
// Cổng UART 4 chân trên bo ES3C35P:
//   - Chân 5V  (Dây Đỏ)      -> VCC của GY-NEO6MV2
//   - Chân GND (Dây Đen)     -> GND của GY-NEO6MV2
//   - Chân RXD (IO44 - Xanh) -> TX  của GY-NEO6MV2
//   - Chân TXD (IO43 - Vàng) -> RX  của GY-NEO6MV2
// ============================================================================

#define PIN_GPS_RX   44
#define PIN_GPS_TX   43
#define GPS_BAUD     9600

#define MAX_LAPS         24
#define MAX_TRAIL_PTS    600

struct LapRecord {
    uint32_t timeMs;
    float    distM;
    float    maxKmh;
    float    avgKmh;
};

struct TrailPoint {
    float lat;
    float lon;
    uint16_t speedX10; // km/h * 10
};

class GpsRacerCore {
public:
    // Trang thai GPS thuc te
    bool     hasFix      = false;
    double   lat         = 10.776889; // Mac dinh trung tam TP.HCM truoc khi bat ve tinh
    double   lon         = 106.700806;
    float    speedKmh    = 0.0f;
    float    rawSpeedKmh = 0.0f;
    float    maxSpeedKmh = 0.0f;
    float    courseDeg   = 0.0f;
    float    altitudeM   = 0.0f;
    float    hdop        = 99.9f;
    int      satellites  = 0;
    uint32_t rxBytes     = 0;
    uint32_t validSentences = 0;
    uint32_t lastFixMs   = 0;

    // Gio Viet Nam (UTC+7) tu ve tinh GPS
    int      vnHour = 0, vnMin = 0, vnSec = 0;
    bool     timeValid = false;

    // Quang duong tich luy (Odometer)
    double   totalDistM  = 0.0;
    uint32_t movingTimeMs = 0;

    // Bo bam gio Vong dua (Lap Timer)
    bool     timerRunning = false;
    bool     autoGateMode = false; // false = Bam tay, true = Tu dong chot khi qua vach dich GPS
    bool     gateSet      = false;
    bool     gateArmed    = false; // Phai roi xa vach dich >= 30m roi quay lai moi chot vong
    double   gateLat      = 0.0;
    double   gateLon      = 0.0;
    float    gateRadiusM  = 18.0f;

    uint32_t lapStartMs     = 0;
    uint32_t pausedElapsedMs = 0;
    float    curLapDistM    = 0.0f;
    float    curLapMaxKmh   = 0.0f;

    LapRecord laps[MAX_LAPS];
    int       lapCount   = 0;
    int       bestLapIdx = -1;
    uint32_t  lastLapFlashMs = 0; // Hieu ung nhay xanh khi vua chot xong 1 vong!

    // Quy dao duong chay luu trong PSRAM
    TrailPoint* trail    = nullptr;
    int         trailCount = 0;

private:
    char     _line[128];
    int      _lineLen = 0;
    bool     _hasPrevPos = false;
    double   _prevLat = 0.0, _prevLon = 0.0;
    uint32_t _prevPosMs = 0;
    double   _lastTrailLat = 0.0, _lastTrailLon = 0.0;

    static double deg2rad(double d) { return d * 0.017453292519943295; }

public:
    static double haversineM(double lat1, double lon1, double lat2, double lon2) {
        double dLat = deg2rad(lat2 - lat1);
        double dLon = deg2rad(lon2 - lon1);
        double a = sin(dLat * 0.5) * sin(dLat * 0.5) +
                   cos(deg2rad(lat1)) * cos(deg2rad(lat2)) *
                   sin(dLon * 0.5) * sin(dLon * 0.5);
        double c = 2.0 * atan2(sqrt(a), sqrt(max(0.0, 1.0 - a)));
        return 6371000.0 * c;
    }

    void begin() {
        trail = (TrailPoint*)heap_caps_malloc(MAX_TRAIL_PTS * sizeof(TrailPoint), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!trail) trail = (TrailPoint*)malloc(MAX_TRAIL_PTS * sizeof(TrailPoint));

        Serial1.setRxBufferSize(1024);
        Serial1.begin(GPS_BAUD, SERIAL_8N1, PIN_GPS_RX, PIN_GPS_TX);
        delay(80);

        // Gui lenh UBX-CFG-RATE (200ms = 5Hz) cho u-blox NEO-6M de do toc do & vong dua muot gap 5 lan!
        static const uint8_t UBX_5HZ[] = {
            0xB5, 0x62, 0x06, 0x08, 0x06, 0x00,
            0xC8, 0x00, 0x01, 0x00, 0x01, 0x00,
            0xDE, 0x6A
        };
        Serial1.write(UBX_5HZ, sizeof(UBX_5HZ));
    }

    void update() {
        while (Serial1.available() > 0) {
            char c = (char)Serial1.read();
            rxBytes++;
            if (c == '\r') continue;
            if (c == '\n') {
                _line[_lineLen] = '\0';
                if (_lineLen > 6 && _line[0] == '$') {
                    parseNmea(_line);
                }
                _lineLen = 0;
            } else if (_lineLen < (int)sizeof(_line) - 1) {
                _line[_lineLen++] = c;
            } else {
                _lineLen = 0;
            }
        }

        // Neu mat tin hieu GPS qua 4 giay thi bao mat fix
        if (hasFix && (millis() - lastFixMs > 4500)) {
            hasFix = false;
            speedKmh = 0.0f;
        }
    }

    // ==================== DIEU KHIEN BAM GIO VONG DUA ====================

    uint32_t getCurrentLapMs() const {
        if (!timerRunning) return pausedElapsedMs;
        return pausedElapsedMs + (millis() - lapStartMs);
    }

    void startOrResume() {
        if (!timerRunning) {
            timerRunning = true;
            lapStartMs = millis();
            // Neu bat che do Tu dong GPS ma chua dat vach dich va dang co GPS Fix -> dat ngay tai cho!
            if (autoGateMode && !gateSet && hasFix) {
                setGateHere();
            }
        }
    }

    void pauseTimer() {
        if (timerRunning) {
            pausedElapsedMs += (millis() - lapStartMs);
            timerRunning = false;
        }
    }

    void recordLapAndContinue() {
        uint32_t elapsed = getCurrentLapMs();
        if (elapsed < 1500) return; // Chong cham nham < 1.5 giay

        if (lapCount < MAX_LAPS) {
            LapRecord& r = laps[lapCount];
            r.timeMs = elapsed;
            r.distM  = curLapDistM;
            r.maxKmh = curLapMaxKmh;
            r.avgKmh = (elapsed > 0) ? (curLapDistM / ((float)elapsed * 0.001f)) * 3.6f : 0.0f;

            if (bestLapIdx < 0 || r.timeMs < laps[bestLapIdx].timeMs) {
                bestLapIdx = lapCount;
            }
            lapCount++;
        } else {
            // Dich mang giu 24 vong gan nhat
            for (int i = 0; i < MAX_LAPS - 1; i++) laps[i] = laps[i + 1];
            LapRecord& r = laps[MAX_LAPS - 1];
            r.timeMs = elapsed;
            r.distM  = curLapDistM;
            r.maxKmh = curLapMaxKmh;
            r.avgKmh = (elapsed > 0) ? (curLapDistM / ((float)elapsed * 0.001f)) * 3.6f : 0.0f;
            bestLapIdx = 0;
            for (int i = 1; i < MAX_LAPS; i++) {
                if (laps[i].timeMs < laps[bestLapIdx].timeMs) bestLapIdx = i;
            }
        }

        // Reset dong ho sang vong tiep theo ngay lap tuc
        pausedElapsedMs = 0;
        lapStartMs      = millis();
        curLapDistM     = 0.0f;
        curLapMaxKmh    = speedKmh;
        gateArmed       = false;
        lastLapFlashMs  = millis();
    }

    void resetAllLaps() {
        timerRunning    = false;
        pausedElapsedMs = 0;
        lapStartMs      = 0;
        curLapDistM     = 0.0f;
        curLapMaxKmh    = 0.0f;
        lapCount        = 0;
        bestLapIdx      = -1;
        gateArmed       = false;
    }

    void resetTripStats() {
        maxSpeedKmh  = 0.0f;
        totalDistM   = 0.0;
        movingTimeMs = 0;
        trailCount   = 0;
    }

    void setGateHere() {
        gateLat   = lat;
        gateLon   = lon;
        gateSet   = true;
        gateArmed = false;
    }

    static void formatLapTime(uint32_t ms, char* out, size_t cap) {
        uint32_t totalCentis = (ms + 5) / 10;
        uint32_t cs   = totalCentis % 100;
        uint32_t secs = (totalCentis / 100) % 60;
        uint32_t mins = (totalCentis / 6000);
        if (mins > 99) mins = 99;
        snprintf(out, cap, "%02lu:%02lu.%02lu", (unsigned long)mins, (unsigned long)secs, (unsigned long)cs);
    }

private:
    static double parseNmeaCoord(const char* val, const char* hemi) {
        if (!val || !*val) return 0.0;
        double raw = atof(val);
        int deg = (int)(raw / 100.0);
        double mins = raw - (deg * 100.0);
        double dec = (double)deg + (mins / 60.0);
        if (hemi && (*hemi == 'S' || *hemi == 'W')) dec = -dec;
        return dec;
    }

    static bool verifyChecksum(const char* s) {
        const char* star = strchr(s, '*');
        if (!star || strlen(star) < 3) return false;
        uint8_t sum = 0;
        for (const char* p = s + 1; p < star; p++) sum ^= (uint8_t)(*p);
        uint8_t expected = (uint8_t)strtoul(star + 1, nullptr, 16);
        return sum == expected;
    }

    static int splitCsv(char* buf, char* fields[], int maxFields) {
        int n = 0;
        char* star = strchr(buf, '*');
        if (star) *star = '\0';
        fields[n++] = buf;
        for (char* p = buf; *p && n < maxFields; p++) {
            if (*p == ',') {
                *p = '\0';
                fields[n++] = p + 1;
            }
        }
        return n;
    }

    void onNewPosition(double newLat, double newLon) {
        uint32_t now = millis();
        lat = newLat;
        lon = newLon;
        hasFix = true;
        lastFixMs = now;

        // Tinh quang duong di chuyen thuc te (loc nhieu dung yen)
        if (_hasPrevPos) {
            double stepM = haversineM(_prevLat, _prevLon, lat, lon);
            uint32_t dtMs = now - _prevPosMs;
            if (stepM >= 1.2 && stepM < 250.0 && speedKmh >= 1.5f && hdop < 8.0f) {
                totalDistM += stepM;
                if (dtMs < 3000) movingTimeMs += dtMs;
                if (timerRunning) {
                    curLapDistM += (float)stepM;
                }
                _prevLat = lat;
                _prevLon = lon;
                _prevPosMs = now;
            } else if (stepM >= 250.0) {
                // Nhay vi tri lan dau khi vua bat GPS
                _prevLat = lat;
                _prevLon = lon;
                _prevPosMs = now;
            }
        } else {
            _hasPrevPos = true;
            _prevLat = lat;
            _prevLon = lon;
            _prevPosMs = now;
        }

        // Luu diem quy dao vao PSRAM moi >= 3.5 met
        if (trail) {
            if (trailCount == 0 || haversineM(_lastTrailLat, _lastTrailLon, lat, lon) >= 3.5) {
                if (trailCount >= MAX_TRAIL_PTS) {
                    // Nen bot diem cu giu nguyen hinh dang duong chay
                    int dst = 0;
                    for (int i = 0; i < trailCount; i += 2) trail[dst++] = trail[i];
                    trailCount = dst;
                }
                trail[trailCount].lat = (float)lat;
                trail[trailCount].lon = (float)lon;
                trail[trailCount].speedX10 = (uint16_t)(constrain(speedKmh, 0.0f, 999.0f) * 10.0f);
                trailCount++;
                _lastTrailLat = lat;
                _lastTrailLon = lon;
            }
        }

        // Kiem tra cong Vach Dich GPS Tu Dong (Auto Lap Gate)
        if (timerRunning && autoGateMode && gateSet) {
            double dGate = haversineM(lat, lon, gateLat, gateLon);
            if (!gateArmed) {
                // Phai chay ra khoi vach dich > 32m moi kich hoat cho don vong ve
                if (dGate > 32.0) gateArmed = true;
            } else {
                // Khi quay ve trong ban kinh 18m cua vach dich va da chay > 8 giay
                if (dGate <= gateRadiusM && getCurrentLapMs() > 8000) {
                    recordLapAndContinue();
                }
            }
        }
    }

    void updateFilteredSpeed(float kmh) {
        rawSpeedKmh = kmh;
        // Chong nhay so ao khi xe dung yen (< 1.3 km/h hoac HDOP qua xau)
        if (!hasFix || kmh < 1.3f || hdop > 9.0f) {
            speedKmh = 0.0f;
        } else {
            // Lam muot nhe EMA giup so hien thi cuc em nhung van nhay 5Hz
            speedKmh = speedKmh * 0.35f + kmh * 0.65f;
            if (speedKmh > maxSpeedKmh) maxSpeedKmh = speedKmh;
            if (timerRunning && speedKmh > curLapMaxKmh) curLapMaxKmh = speedKmh;
        }
    }

    void parseNmea(char* rawLine) {
        if (!verifyChecksum(rawLine)) return;
        validSentences++;

        char buf[128];
        strncpy(buf, rawLine, sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = '\0';

        char* f[20];
        int nf = splitCsv(buf, f, 20);
        if (nf < 2) return;

        const char* tag = f[0] + 3; // Bo "$GP" hoac "$GN"

        if (strcmp(tag, "RMC") == 0 && nf >= 9) {
            // $GPRMC,hhmmss.ss,A,llll.ll,N,yyyyy.yy,E,spdKnots,cog,ddmmyy,...
            if (strlen(f[1]) >= 6) {
                int utcH = (f[1][0] - '0') * 10 + (f[1][1] - '0');
                vnMin    = (f[1][2] - '0') * 10 + (f[1][3] - '0');
                vnSec    = (f[1][4] - '0') * 10 + (f[1][5] - '0');
                vnHour   = (utcH + 7) % 24;
                timeValid = true;
            }
            bool active = (f[2][0] == 'A');
            if (active && *f[3] && *f[5]) {
                double nLat = parseNmeaCoord(f[3], f[4]);
                double nLon = parseNmeaCoord(f[5], f[6]);
                if (*f[7]) {
                    float knots = (float)atof(f[7]);
                    updateFilteredSpeed(knots * 1.852f);
                }
                if (*f[8]) courseDeg = (float)atof(f[8]);
                if (fabs(nLat) > 0.0001 && fabs(nLon) > 0.0001) {
                    onNewPosition(nLat, nLon);
                }
            } else {
                hasFix = false;
                speedKmh = 0.0f;
            }
        } else if (strcmp(tag, "GGA") == 0 && nf >= 10) {
            // $GPGGA,hhmmss.ss,lat,N,lon,E,fixQual,numSat,hdop,alt,M,...
            int fixQ = atoi(f[6]);
            satellites = atoi(f[7]);
            if (*f[8]) hdop = (float)atof(f[8]);
            if (*f[9]) altitudeM = (float)atof(f[9]);
            if (fixQ > 0 && *f[2] && *f[4]) {
                double nLat = parseNmeaCoord(f[2], f[3]);
                double nLon = parseNmeaCoord(f[4], f[5]);
                if (fabs(nLat) > 0.0001 && fabs(nLon) > 0.0001) {
                    onNewPosition(nLat, nLon);
                }
            }
        } else if (strcmp(tag, "VTG") == 0 && nf >= 8) {
            // $GPVTG,cog,T,,M,knots,N,kmh,K
            if (*f[1]) courseDeg = (float)atof(f[1]);
            if (*f[7] && hasFix) {
                updateFilteredSpeed((float)atof(f[7]));
            }
        }
    }
};
