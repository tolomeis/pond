#pragma once

/**
 * @file M5Cardputer.h (Host-side native mock for POND screenshot renderer)
 * @brief Exact 240x135 RGB565/RGB332 software rasterizer using LovyanGFX's real 5x7 `glcdfont.h`.
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#ifndef PROGMEM
#define PROGMEM
#endif

#include "glcdfont.h"

static constexpr uint16_t TFT_BLACK    = 0x0000;
static constexpr uint16_t TFT_WHITE    = 0xFFFF;
static constexpr uint16_t TFT_RED      = 0xF800;
static constexpr uint16_t TFT_CYAN     = 0x07FF;
static constexpr uint16_t TFT_DARKGREY = 0x7BEF;
static constexpr uint16_t TFT_LIGHTGREY = 0xC618;

enum TextDatum : uint8_t {
    top_left = 0,
    top_center = 1,
    top_right = 2,
    middle_center = 3
};

extern uint32_t gMockMillis;
inline uint32_t millis() { return gMockMillis; }

class M5GFX {
public:
    static constexpr int W = 240;
    static constexpr int H = 135;

    uint32_t fb[W * H] = {0}; // 0x00RRGGBB
    uint8_t colorDepth = 16;
    uint16_t textColor = TFT_WHITE;
    uint8_t textSize = 1;
    TextDatum textDatum = top_left;
    int clipX0 = 0, clipY0 = 0, clipX1 = W, clipY1 = H;

    static inline uint16_t color565(uint8_t r, uint8_t g, uint8_t b) {
        return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    }

    inline uint32_t rgb565ToRgb888(uint16_t c) const {
        uint8_t r = static_cast<uint8_t>(((c >> 11) & 0x1F) * 255 / 31);
        uint8_t g = static_cast<uint8_t>(((c >> 5) & 0x3F) * 255 / 63);
        uint8_t b = static_cast<uint8_t>((c & 0x1F) * 255 / 31);
        if (colorDepth == 8) {
            // Simulate exact 8-bit RGB332 quantization of M5Canvas
            uint8_t r3 = r >> 5;
            uint8_t g3 = g >> 5;
            uint8_t b2 = b >> 6;
            r = static_cast<uint8_t>((r3 * 255) / 7);
            g = static_cast<uint8_t>((g3 * 255) / 7);
            b = static_cast<uint8_t>((b2 * 255) / 3);
        }
        return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b;
    }

    void setRotation(int) {}
    void setBrightness(uint8_t) {}
    void setColorDepth(uint8_t d) { colorDepth = d; }
    void* createSprite(int, int) { return fb; }
    void startWrite() {}
    void endWrite() {}
    void setClipRect(int x, int y, int w, int h) {
        clipX0 = std::max(0, x);
        clipY0 = std::max(0, y);
        clipX1 = std::min(W, x + w);
        clipY1 = std::min(H, y + h);
    }
    void clearClipRect() { clipX0 = 0; clipY0 = 0; clipX1 = W; clipY1 = H; }

    inline void drawPixel(int x, int y, uint16_t c) {
        if (x < clipX0 || x >= clipX1 || y < clipY0 || y >= clipY1) return;
        fb[y * W + x] = rgb565ToRgb888(c);
    }

    void fillScreen(uint16_t c) {
        uint32_t rgb = rgb565ToRgb888(c);
        for (int i = 0; i < W * H; ++i) fb[i] = rgb;
    }
    void fillSprite(uint16_t c) { fillScreen(c); }

    void drawFastHLine(int x, int y, int w, uint16_t c) {
        for (int i = 0; i < w; ++i) drawPixel(x + i, y, c);
    }
    void drawFastVLine(int x, int y, int h, uint16_t c) {
        for (int i = 0; i < h; ++i) drawPixel(x, y + i, c);
    }

    void fillRect(int x, int y, int w, int h, uint16_t c) {
        for (int j = 0; j < h; ++j) drawFastHLine(x, y + j, w, c);
    }

    void drawRect(int x, int y, int w, int h, uint16_t c) {
        if (w <= 0 || h <= 0) return;
        drawFastHLine(x, y, w, c);
        drawFastHLine(x, y + h - 1, w, c);
        drawFastVLine(x, y, h, c);
        drawFastVLine(x + w - 1, y, h, c);
    }

    void drawLine(int x0, int y0, int x1, int y1, uint16_t c) {
        int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
        int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        while (true) {
            drawPixel(x0, y0, c);
            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }

    void drawCircleHelper(int x0, int y0, int r, uint8_t corner, uint16_t c) {
        int f = 1 - r, ddF_x = 1, ddF_y = -2 * r, x = 0, y = r;
        while (x < y) {
            if (f >= 0) { y--; ddF_y += 2; f += ddF_y; }
            x++; ddF_x += 2; f += ddF_x;
            if (corner & 0x4) { drawPixel(x0 + x, y0 + y, c); drawPixel(x0 + y, y0 + x, c); }
            if (corner & 0x2) { drawPixel(x0 + x, y0 - y, c); drawPixel(x0 + y, y0 - x, c); }
            if (corner & 0x8) { drawPixel(x0 - y, y0 + x, c); drawPixel(x0 - x, y0 + y, c); }
            if (corner & 0x1) { drawPixel(x0 - y, y0 - x, c); drawPixel(x0 - x, y0 - y, c); }
        }
    }

    void fillCircleHelper(int x0, int y0, int r, uint8_t corners, int delta, uint16_t c) {
        int f = 1 - r, ddF_x = 1, ddF_y = -2 * r, x = 0, y = r;
        int px = x, py = y;
        delta++;
        while (x < y) {
            if (f >= 0) { y--; ddF_y += 2; f += ddF_y; }
            x++; ddF_x += 2; f += ddF_x;
            if (x < (y + 1)) {
                if (corners & 1) drawFastVLine(x0 + x, y0 - y, 2 * y + delta, c);
                if (corners & 2) drawFastVLine(x0 - x, y0 - y, 2 * y + delta, c);
            }
            if (y != py) {
                if (corners & 1) drawFastVLine(x0 + py, y0 - px, 2 * px + delta, c);
                if (corners & 2) drawFastVLine(x0 - py, y0 - px, 2 * px + delta, c);
                py = y;
            }
            px = x;
        }
    }

    void fillCircle(int x0, int y0, int r, uint16_t c) {
        drawFastVLine(x0, y0 - r, 2 * r + 1, c);
        fillCircleHelper(x0, y0, r, 3, 0, c);
    }

    void fillRoundRect(int x, int y, int w, int h, int r, uint16_t c) {
        if (w <= 0 || h <= 0) return;
        int maxR = std::min(w, h) / 2;
        if (r > maxR) r = maxR;
        if (r <= 0) { fillRect(x, y, w, h, c); return; }
        fillRect(x + r, y, w - 2 * r, h, c);
        fillCircleHelper(x + w - r - 1, y + r, r, 1, h - 2 * r - 1, c);
        fillCircleHelper(x + r, y + r, r, 2, h - 2 * r - 1, c);
    }

    void drawRoundRect(int x, int y, int w, int h, int r, uint16_t c) {
        if (w <= 0 || h <= 0) return;
        int maxR = std::min(w, h) / 2;
        if (r > maxR) r = maxR;
        if (r <= 0) { drawRect(x, y, w, h, c); return; }
        drawFastHLine(x + r, y, w - 2 * r, c);
        drawFastHLine(x + r, y + h - 1, w - 2 * r, c);
        drawFastVLine(x, y + r, h - 2 * r, c);
        drawFastVLine(x + w - 1, y + r, h - 2 * r, c);
        drawCircleHelper(x + r, y + r, r, 1, c);
        drawCircleHelper(x + w - r - 1, y + r, r, 2, c);
        drawCircleHelper(x + w - r - 1, y + h - r - 1, r, 4, c);
        drawCircleHelper(x + r, y + h - r - 1, r, 8, c);
    }

    void fillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) {
        if (y0 > y1) { std::swap(y0, y1); std::swap(x0, x1); }
        if (y1 > y2) { std::swap(y1, y2); std::swap(x1, x2); }
        if (y0 > y1) { std::swap(y0, y1); std::swap(x0, x1); }
        if (y0 == y2) {
            int a = std::min({x0, x1, x2}), b = std::max({x0, x1, x2});
            drawFastHLine(a, y0, b - a + 1, c);
            return;
        }
        int dx01 = x1 - x0, dy01 = y1 - y0;
        int dx02 = x2 - x0, dy02 = y2 - y0;
        int dx12 = x2 - x1, dy12 = y2 - y1;
        int sa = 0, sb = 0;
        int last = (y1 == y2) ? y1 : (y1 - 1);
        for (int y = y0; y <= last; ++y) {
            int a = x0 + sa / (dy01 ? dy01 : 1);
            int b = x0 + sb / (dy02 ? dy02 : 1);
            sa += dx01; sb += dx02;
            if (a > b) std::swap(a, b);
            drawFastHLine(a, y, b - a + 1, c);
        }
        sa = dx12 * (last + 1 - y1);
        sb = dx02 * (last + 1 - y0);
        for (int y = last + 1; y <= y2; ++y) {
            int a = x1 + sa / (dy12 ? dy12 : 1);
            int b = x0 + sb / (dy02 ? dy02 : 1);
            sa += dx12; sb += dx02;
            if (a > b) std::swap(a, b);
            drawFastHLine(a, y, b - a + 1, c);
        }
    }

    void setTextColor(uint16_t c) { textColor = c; }
    void setTextSize(uint8_t s) { textSize = s ? s : 1; }
    void setTextDatum(TextDatum d) { textDatum = d; }

    void drawChar(int x, int y, unsigned char ch, uint16_t c, uint8_t size) {
        const unsigned char* glyph = font + (static_cast<int>(ch) * 5);
        for (int col = 0; col < 5; ++col) {
            uint8_t line = glyph[col];
            for (int row = 0; row < 8; ++row) {
                if (line & (1U << row)) {
                    if (size == 1) drawPixel(x + col, y + row, c);
                    else fillRect(x + col * size, y + row * size, size, size, c);
                }
            }
        }
    }

    void drawString(const char* s, int x, int y) {
        if (!s) return;
        int len = static_cast<int>(strlen(s));
        int totalW = len * 6 * textSize;
        int ox = x;
        int oy = y;
        if (textDatum == top_center) ox = x - totalW / 2;
        else if (textDatum == top_right) ox = x - totalW;
        else if (textDatum == middle_center) {
            ox = x - totalW / 2;
            oy = y - (8 * textSize) / 2;
        }
        for (int i = 0; i < len; ++i) {
            drawChar(ox + i * 6 * textSize, oy, static_cast<unsigned char>(s[i]), textColor, textSize);
        }
    }

    void pushSprite(M5GFX* dst, int dx, int dy) {
        if (!dst) return;
        for (int y = dst->clipY0; y < dst->clipY1; ++y) {
            int sy = y - dy;
            if (sy < 0 || sy >= H) continue;
            for (int x = dst->clipX0; x < dst->clipX1; ++x) {
                int sx = x - dx;
                if (sx < 0 || sx >= W) continue;
                dst->fb[y * W + x] = fb[sy * W + sx];
            }
        }
    }

    bool savePpm(const char* path) const {
        FILE* f = fopen(path, "wb");
        if (!f) return false;
        fprintf(f, "P6\n%d %d\n255\n", W, H);
        for (int i = 0; i < W * H; ++i) {
            uint32_t p = fb[i];
            uint8_t rgb[3] = {
                static_cast<uint8_t>((p >> 16) & 0xFF),
                static_cast<uint8_t>((p >> 8) & 0xFF),
                static_cast<uint8_t>(p & 0xFF)
            };
            fwrite(rgb, 1, 3, f);
        }
        fclose(f);
        return true;
    }
};

using M5Canvas = M5GFX;

struct MockCardputer {
    M5GFX Display;
};

extern MockCardputer M5Cardputer;
