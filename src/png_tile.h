#pragma once
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <string.h>

// ============================================================================
// Bo giai ma anh PNG 256x256 nhe, tu chu 100% (RFC-1951 Inflate + PNG Unfilter)
// Chuyen doi truc tiep tile ban do Google Maps / OpenStreetMap sang RGB565
// trong PSRAM ma khong phu thuoc bat ky thu vien ngoai nao.
// ============================================================================

namespace PngTile {

struct HuffTable {
    uint16_t counts[16];
    uint16_t symbols[288];
};

static bool buildHuff(HuffTable& h, const uint8_t* lengths, int numSyms) {
    memset(h.counts, 0, sizeof(h.counts));
    for (int i = 0; i < numSyms; i++) {
        if (lengths[i] > 15) return false;
        if (lengths[i] > 0) h.counts[lengths[i]]++;
    }
    uint16_t offs[16];
    uint16_t sum = 0;
    offs[0] = 0;
    for (int bits = 1; bits <= 15; bits++) {
        offs[bits] = sum;
        sum += h.counts[bits];
    }
    for (int i = 0; i < numSyms; i++) {
        uint8_t len = lengths[i];
        if (len != 0) {
            h.symbols[offs[len]++] = (uint16_t)i;
        }
    }
    return true;
}

struct BitStream {
    const uint8_t* src;
    size_t len;
    size_t bytePos;
    uint64_t bitBuf;
    int bitCnt;

    void init(const uint8_t* s, size_t l) {
        src = s; len = l; bytePos = 0; bitBuf = 0; bitCnt = 0;
    }

    inline bool fill(int need) {
        while (bitCnt < need) {
            if (bytePos >= len) return false;
            bitBuf |= ((uint64_t)src[bytePos++]) << bitCnt;
            bitCnt += 8;
        }
        return true;
    }

    inline uint32_t getBits(int n) {
        if (n == 0) return 0;
        if (!fill(n)) return 0;
        uint32_t v = (uint32_t)(bitBuf & ((1ULL << n) - 1ULL));
        bitBuf >>= n;
        bitCnt -= n;
        return v;
    }

    void alignByte() {
        int drop = bitCnt & 7;
        bitBuf >>= drop;
        bitCnt -= drop;
    }

    int decodeSym(const HuffTable& h) {
        int code = 0, first = 0, index = 0;
        for (int bits = 1; bits <= 15; bits++) {
            if (!fill(1)) return -1;
            code |= (int)(bitBuf & 1U);
            bitBuf >>= 1;
            bitCnt--;
            int count = h.counts[bits];
            if (code - count < first) {
                return h.symbols[index + (code - first)];
            }
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        return -1;
    }
};

static size_t inflateZlib(const uint8_t* zdata, size_t zlen, uint8_t* out, size_t outCap) {
    if (zlen < 6) return 0;
    uint8_t cmf = zdata[0];
    uint8_t flg = zdata[1];
    if ((cmf & 0x0F) != 8) return 0;
    size_t startOff = (flg & 0x20) ? 6 : 2;
    if (startOff >= zlen) return 0;

    static const uint16_t LEN_BASE[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
        35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static const uint8_t LEN_EXTRA[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,
        3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static const uint16_t DIST_BASE[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
        257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static const uint8_t DIST_EXTRA[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,
        7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };
    static const uint8_t CL_ORDER[19] = {
        16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
    };

    BitStream bs;
    bs.init(zdata + startOff, zlen - startOff);

    HuffTable* litHuff  = (HuffTable*)malloc(sizeof(HuffTable));
    HuffTable* distHuff = (HuffTable*)malloc(sizeof(HuffTable));
    HuffTable* clHuff   = (HuffTable*)malloc(sizeof(HuffTable));
    uint8_t*   lengths  = (uint8_t*)malloc(320);
    if (!litHuff || !distHuff || !clHuff || !lengths) {
        free(litHuff); free(distHuff); free(clHuff); free(lengths);
        return 0;
    }

    size_t outPos = 0;
    bool ok = true;
    uint32_t bfinal = 0;

    while (!bfinal && ok) {
        if (!bs.fill(3)) { ok = false; break; }
        bfinal = bs.getBits(1);
        uint32_t btype = bs.getBits(2);

        if (btype == 0) {
            bs.alignByte();
            if (!bs.fill(32)) { ok = false; break; }
            uint16_t blkLen  = (uint16_t)bs.getBits(16);
            uint16_t nblkLen = (uint16_t)bs.getBits(16);
            if ((uint16_t)(~nblkLen) != blkLen) { ok = false; break; }
            for (uint16_t i = 0; i < blkLen; i++) {
                if (!bs.fill(8) || outPos >= outCap) { ok = false; break; }
                out[outPos++] = (uint8_t)bs.getBits(8);
            }
        } else if (btype == 1 || btype == 2) {
            if (btype == 1) {
                for (int i = 0; i <= 143; i++)   lengths[i] = 8;
                for (int i = 144; i <= 255; i++) lengths[i] = 9;
                for (int i = 256; i <= 279; i++) lengths[i] = 7;
                for (int i = 280; i <= 287; i++) lengths[i] = 8;
                buildHuff(*litHuff, lengths, 288);
                for (int i = 0; i < 30; i++) lengths[i] = 5;
                buildHuff(*distHuff, lengths, 30);
            } else {
                int hlit  = (int)bs.getBits(5) + 257;
                int hdist = (int)bs.getBits(5) + 1;
                int hclen = (int)bs.getBits(4) + 4;
                if (hlit > 286 || hdist > 30) { ok = false; break; }
                uint8_t clLens[19] = {0};
                for (int i = 0; i < hclen; i++) clLens[CL_ORDER[i]] = (uint8_t)bs.getBits(3);
                if (!buildHuff(*clHuff, clLens, 19)) { ok = false; break; }

                int idx = 0, total = hlit + hdist;
                while (idx < total) {
                    int sym = bs.decodeSym(*clHuff);
                    if (sym < 0) { ok = false; break; }
                    if (sym < 16) {
                        lengths[idx++] = (uint8_t)sym;
                    } else {
                        uint8_t repVal = 0;
                        int repCnt = 0;
                        if (sym == 16) {
                            if (idx == 0) { ok = false; break; }
                            repVal = lengths[idx - 1];
                            repCnt = 3 + (int)bs.getBits(2);
                        } else if (sym == 17) {
                            repCnt = 3 + (int)bs.getBits(3);
                        } else {
                            repCnt = 11 + (int)bs.getBits(7);
                        }
                        if (idx + repCnt > total) { ok = false; break; }
                        while (repCnt-- > 0) lengths[idx++] = repVal;
                    }
                }
                if (!ok) break;
                if (!buildHuff(*litHuff, lengths, hlit)) { ok = false; break; }
                if (!buildHuff(*distHuff, lengths + hlit, hdist)) { ok = false; break; }
            }

            while (true) {
                int sym = bs.decodeSym(*litHuff);
                if (sym < 0) { ok = false; break; }
                if (sym < 256) {
                    if (outPos >= outCap) { ok = false; break; }
                    out[outPos++] = (uint8_t)sym;
                } else if (sym == 256) {
                    break;
                } else {
                    sym -= 257;
                    if (sym >= 29) { ok = false; break; }
                    int copyLen = LEN_BASE[sym] + (int)bs.getBits(LEN_EXTRA[sym]);
                    int dsym = bs.decodeSym(*distHuff);
                    if (dsym < 0 || dsym >= 30) { ok = false; break; }
                    size_t dist = DIST_BASE[dsym] + bs.getBits(DIST_EXTRA[dsym]);
                    if (dist == 0 || dist > outPos || outPos + copyLen > outCap) { ok = false; break; }
                    for (int k = 0; k < copyLen; k++) {
                        out[outPos] = out[outPos - dist];
                        outPos++;
                    }
                }
            }
        } else {
            ok = false;
        }
    }

    free(litHuff); free(distHuff); free(clHuff); free(lengths);
    return ok ? outPos : 0;
}

static inline uint8_t paethPred(int a, int b, int c) {
    int p = a + b - c;
    int pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    if (pa <= pb && pa <= pc) return (uint8_t)a;
    return (pb <= pc) ? (uint8_t)b : (uint8_t)c;
}

static inline uint32_t rdBe32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

// Giai ma file PNG (toi da 256x256) thang vao mang RGB565 256x256
static bool decodeTile256(const uint8_t* png, size_t pngLen, uint16_t* dstRgb565) {
    static const uint8_t SIG[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (!png || pngLen < 33 || memcmp(png, SIG, 8) != 0) return false;

    uint32_t w = 0, h = 0;
    uint8_t bitDepth = 0, colorType = 0, interlace = 0;
    uint8_t palette[256][3];
    uint8_t alphaPal[256];
    memset(palette, 0, sizeof(palette));
    memset(alphaPal, 255, sizeof(alphaPal));

    uint8_t* zbuf = (uint8_t*)heap_caps_malloc(pngLen, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!zbuf) zbuf = (uint8_t*)malloc(pngLen);
    if (!zbuf) return false;
    size_t zlen = 0;

    size_t pos = 8;
    while (pos + 12 <= pngLen) {
        uint32_t cLen = rdBe32(png + pos);
        const uint8_t* cType = png + pos + 4;
        const uint8_t* cData = png + pos + 8;
        if (pos + 12 + cLen > pngLen) break;

        if (memcmp(cType, "IHDR", 4) == 0 && cLen >= 13) {
            w = rdBe32(cData);
            h = rdBe32(cData + 4);
            bitDepth  = cData[8];
            colorType = cData[9];
            interlace = cData[12];
        } else if (memcmp(cType, "PLTE", 4) == 0) {
            int n = min((uint32_t)256, cLen / 3);
            for (int i = 0; i < n; i++) {
                palette[i][0] = cData[i * 3 + 0];
                palette[i][1] = cData[i * 3 + 1];
                palette[i][2] = cData[i * 3 + 2];
            }
        } else if (memcmp(cType, "tRNS", 4) == 0 && colorType == 3) {
            int n = min((uint32_t)256, cLen);
            for (int i = 0; i < n; i++) alphaPal[i] = cData[i];
        } else if (memcmp(cType, "IDAT", 4) == 0) {
            if (zlen + cLen <= pngLen) {
                memcpy(zbuf + zlen, cData, cLen);
                zlen += cLen;
            }
        } else if (memcmp(cType, "IEND", 4) == 0) {
            break;
        }
        pos += 12 + cLen;
    }

    if (w != 256 || h != 256 || interlace != 0 || zlen == 0) {
        free(zbuf);
        return false;
    }

    int channels = 1;
    if (colorType == 2) channels = 3;
    else if (colorType == 4) channels = 2;
    else if (colorType == 6) channels = 4;
    else if (colorType != 0 && colorType != 3) { free(zbuf); return false; }

    size_t stride = ((size_t)w * channels * bitDepth + 7) / 8;
    int bpp = max(1, (channels * (int)bitDepth + 7) / 8);
    size_t rawNeed = (stride + 1) * h;

    uint8_t* raw = (uint8_t*)heap_caps_malloc(rawNeed + 64, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!raw) raw = (uint8_t*)malloc(rawNeed + 64);
    if (!raw) { free(zbuf); return false; }

    size_t got = inflateZlib(zbuf, zlen, raw, rawNeed + 32);
    free(zbuf);
    if (got < rawNeed) {
        free(raw);
        return false;
    }

    // Unfilter tung hang va chuyen sang RGB565
    for (uint32_t y = 0; y < h; y++) {
        uint8_t  filt = raw[y * (stride + 1)];
        uint8_t* cur  = &raw[y * (stride + 1) + 1];
        uint8_t* prev = (y > 0) ? &raw[(y - 1) * (stride + 1) + 1] : nullptr;

        for (size_t i = 0; i < stride; i++) {
            int a = (i >= (size_t)bpp) ? cur[i - bpp] : 0;
            int b = prev ? prev[i] : 0;
            int c = (prev && i >= (size_t)bpp) ? prev[i - bpp] : 0;
            switch (filt) {
                case 1: cur[i] = (uint8_t)(cur[i] + a); break;
                case 2: cur[i] = (uint8_t)(cur[i] + b); break;
                case 3: cur[i] = (uint8_t)(cur[i] + ((a + b) >> 1)); break;
                case 4: cur[i] = (uint8_t)(cur[i] + paethPred(a, b, c)); break;
                default: break;
            }
        }

        uint16_t* dstRow = &dstRgb565[y * 256];
        for (uint32_t x = 0; x < 256; x++) {
            uint8_t r = 240, g = 238, b = 232;
            if (colorType == 3) {
                uint8_t idx = 0;
                if (bitDepth == 8) idx = cur[x];
                else if (bitDepth == 4) idx = (cur[x >> 1] >> ((1 - (x & 1)) * 4)) & 0x0F;
                else if (bitDepth == 2) idx = (cur[x >> 2] >> ((3 - (x & 3)) * 2)) & 0x03;
                else if (bitDepth == 1) idx = (cur[x >> 3] >> (7 - (x & 7))) & 0x01;
                uint8_t a = alphaPal[idx];
                r = (palette[idx][0] * a + 242 * (255 - a)) >> 8;
                g = (palette[idx][1] * a + 239 * (255 - a)) >> 8;
                b = (palette[idx][2] * a + 233 * (255 - a)) >> 8;
            } else if (colorType == 2 && bitDepth == 8) {
                r = cur[x * 3 + 0];
                g = cur[x * 3 + 1];
                b = cur[x * 3 + 2];
            } else if (colorType == 6 && bitDepth == 8) {
                uint8_t a = cur[x * 4 + 3];
                r = (cur[x * 4 + 0] * a + 242 * (255 - a)) >> 8;
                g = (cur[x * 4 + 1] * a + 239 * (255 - a)) >> 8;
                b = (cur[x * 4 + 2] * a + 233 * (255 - a)) >> 8;
            } else if (colorType == 0) {
                uint8_t v = (bitDepth == 8) ? cur[x] : 128;
                r = g = b = v;
            }
            dstRow[x] = ((uint16_t)(r & 0xF8) << 8) | ((uint16_t)(g & 0xFC) << 3) | (b >> 3);
        }
    }

    free(raw);
    return true;
}

} // namespace PngTile
