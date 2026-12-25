#pragma once

/**
 * @file pond_canvas.h
 * @brief Cross-platform 2D drawing canvas abstraction for Pond UI.
 *
 * - On **ESP32-S3 (Cardputer ADV)**: `PondCanvas` is a zero-cost type alias to `M5Canvas`
 *   (0 extra bytes of SRAM, 0 virtual calls, identical codegen).
 * - On **Linux (Desktop & Cardputer Zero)**: `PondCanvas` is a fast RGB565 software
 *   framebuffer rasterizer using the exact same 5x7 pixel font (`glcdfont.h`), whose raw
 *   `uint16_t*` pixel buffer plugs directly into LVGL 9's `lv_canvas` with zero copies!
 */

#ifndef POND_PLATFORM_LINUX

#include <M5Cardputer.h>

namespace pond {
using PondCanvas = M5Canvas;
} // namespace pond

#else

#include "daw_types.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#ifndef PROGMEM
#define PROGMEM
#endif

// Exact 5x7 Adafruit/LovyanGFX bitmap font (lives in linux/src/glcdfont.h)
#include "glcdfont.h"

static constexpr uint16_t TFT_BLACK     = 0x0000;
static constexpr uint16_t TFT_WHITE     = 0xFFFF;
static constexpr uint16_t TFT_RED       = 0xF800;
static constexpr uint16_t TFT_CYAN      = 0x07FF;
static constexpr uint16_t TFT_DARKGREY  = 0x7BEF;
static constexpr uint16_t TFT_LIGHTGREY = 0xC618;

enum TextDatum : uint8_t {
    top_left      = 0,
    top_center    = 1,
    top_right     = 2,
    middle_center = 3
};

namespace pond {

/**
 * @brief RGB565 software canvas backing LVGL's `lv_canvas` on Linux Desktop & Cardputer Zero.
 *
 * API-compatible with the subset of `M5Canvas` / `LovyanGFX` primitives used by Pond's
 * `GuiManager`, `ui_widgets`, `boot_splash`, and all 7 views.
 */
class PondCanvas {
public:
    static constexpr int MAX_W = SCREEN_W;
    static constexpr int MAX_H = SCREEN_H;

    PondCanvas() = default;

    static inline uint16_t color565(uint8_t r, uint8_t g, uint8_t b) {
        return static_cast<uint16_t>(((r & 0xF8U) << 8) | ((g & 0xFCU) << 3) | (b >> 3));
    }

    void setColorDepth(uint8_t depth) { _colorDepth = depth; }

    void* createSprite(int w, int h) {
        if (w <= 0 || h <= 0 || w > MAX_W || h > MAX_H) return nullptr;
        _w = w;
        _h = h;
        clearClipRect();
        memset(_fb, 0, static_cast<size_t>(_w * _h) * sizeof(uint16_t));
        return _fb;
    }

    int width() const { return _w; }
    int height() const { return _h; }
    uint16_t* data() { return _fb; }
    const uint16_t* data() const { return _fb; }

    void startWrite() {}
    void endWrite() {}

    void setClipRect(int x, int y, int w, int h) {
        _clipX0 = std::max(0, x);
        _clipY0 = std::max(0, y);
        _clipX1 = std::min(_w, x + w);
        _clipY1 = std::min(_h, y + h);
    }

    void clearClipRect() {
        _clipX0 = 0;
        _clipY0 = 0;
        _clipX1 = _w;
        _clipY1 = _h;
    }

    inline void drawPixel(int x, int y, uint16_t c) {
        if (x < _clipX0 || x >= _clipX1 || y < _clipY0 || y >= _clipY1) return;
        _fb[y * _w + x] = quantizeColor(c);
    }

    void fillScreen(uint16_t c) {
        uint16_t q = quantizeColor(c);
        const int n = _w * _h;
        for (int i = 0; i < n; ++i) _fb[i] = q;
    }

    void fillSprite(uint16_t c) { fillScreen(c); }

    void drawFastHLine(int x, int y, int w, uint16_t c) {
        if (w <= 0 || y < _clipY0 || y >= _clipY1) return;
        int x0 = std::max(_clipX0, x);
        int x1 = std::min(_clipX1, x + w);
        if (x0 >= x1) return;
        uint16_t q = quantizeColor(c);
        uint16_t* row = _fb + y * _w;
        for (int i = x0; i < x1; ++i) row[i] = q;
    }

    void drawFastVLine(int x, int y, int h, uint16_t c) {
        if (h <= 0 || x < _clipX0 || x >= _clipX1) return;
        int y0 = std::max(_clipY0, y);
        int y1 = std::min(_clipY1, y + h);
        if (y0 >= y1) return;
        uint16_t q = quantizeColor(c);
        for (int j = y0; j < y1; ++j) _fb[j * _w + x] = q;
    }

    void fillRect(int x, int y, int w, int h, uint16_t c) {
        if (w <= 0 || h <= 0) return;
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
        int dx = std::abs(x1 - x0), sx = (x0 < x1) ? 1 : -1;
        int dy = -std::abs(y1 - y0), sy = (y0 < y1) ? 1 : -1;
        int err = dx + dy;
        while (true) {
            drawPixel(x0, y0, c);
            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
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
            int a = std::min({x0, x1, x2});
            int b = std::max({x0, x1, x2});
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
            sa += dx01;
            sb += dx02;
            if (a > b) std::swap(a, b);
            drawFastHLine(a, y, b - a + 1, c);
        }
        sa = dx12 * (last + 1 - y1);
        sb = dx02 * (last + 1 - y0);
        for (int y = last + 1; y <= y2; ++y) {
            int a = x1 + sa / (dy12 ? dy12 : 1);
            int b = x0 + sb / (dy02 ? dy02 : 1);
            sa += dx12;
            sb += dx02;
            if (a > b) std::swap(a, b);
            drawFastHLine(a, y, b - a + 1, c);
        }
    }

    void setTextColor(uint16_t c) { _textColor = c; }
    void setTextSize(uint8_t s) { _textSize = s ? s : 1; }
    void setTextDatum(TextDatum d) { _textDatum = d; }

    void drawString(const char* s, int x, int y) {
        if (!s) return;
        int len = static_cast<int>(strlen(s));
        int totalW = len * 6 * _textSize;
        int ox = x;
        int oy = y;
        if (_textDatum == top_center) {
            ox = x - totalW / 2;
        } else if (_textDatum == top_right) {
            ox = x - totalW;
        } else if (_textDatum == middle_center) {
            ox = x - totalW / 2;
            oy = y - (8 * _textSize) / 2;
        }
        for (int i = 0; i < len; ++i) {
            drawChar(ox + i * 6 * _textSize, oy, static_cast<unsigned char>(s[i]), _textColor, _textSize);
        }
    }

private:
    inline uint16_t quantizeColor(uint16_t c) const {
        if (_colorDepth != 8) return c;
        // Match Cardputer ADV's 8-bit RGB332 palette quantization faithfully
        uint8_t r = static_cast<uint8_t>((((c >> 11) & 0x1FU) * 255U) / 31U);
        uint8_t g = static_cast<uint8_t>((((c >> 5) & 0x3FU) * 255U) / 63U);
        uint8_t b = static_cast<uint8_t>(((c & 0x1FU) * 255U) / 31U);
        r = static_cast<uint8_t>(((r >> 5) * 255U) / 7U);
        g = static_cast<uint8_t>(((g >> 5) * 255U) / 7U);
        b = static_cast<uint8_t>(((b >> 6) * 255U) / 3U);
        return color565(r, g, b);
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

    uint16_t _fb[MAX_W * MAX_H] = {0};
    int _w = MAX_W;
    int _h = MAX_H;
    uint8_t _colorDepth = 16;
    uint16_t _textColor = TFT_WHITE;
    uint8_t _textSize = 1;
    TextDatum _textDatum = top_left;
    int _clipX0 = 0, _clipY0 = 0, _clipX1 = MAX_W, _clipY1 = MAX_H;
};

} // namespace pond

#endif // POND_PLATFORM_LINUX
