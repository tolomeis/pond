/**
 * @file ui_widgets.cpp
 * @brief Lightweight, zero-heap OP-1 minimal UI widgets for Pond's 240x135 canvas.
 */

#include "ui_widgets.h"

#include <math.h>
#include <stdio.h>

namespace pond {
namespace ui {

namespace {

inline float clamp01(float v) {
    return (v < 0.0f) ? 0.0f : (v > 1.0f ? 1.0f : v);
}

} // namespace

// =============================================================================
// Basic Layout & Control Primitives (Flat, Hairline OP-1 Aesthetic)
// =============================================================================

void drawCard(PondCanvas& canvas, const UiPalette& pal,
              int x, int y, int w, int h, uint16_t borderCol, int radius) {
    (void)radius;
    canvas.fillRect(x, y, w, h, pal.card);
    canvas.drawRect(x, y, w, h, borderCol);
}

void drawBadge(PondCanvas& canvas, const UiPalette& pal,
               int x, int y, int w, int h, uint16_t fillCol, uint16_t textCol,
               const char* label, int textPadX) {
    (void)pal;
    canvas.fillRect(x, y, w, h, fillCol);
    canvas.setTextColor(textCol);
    canvas.drawString(label, x + textPadX, y + (h - 8) / 2);
}

void drawParamBar(PondCanvas& canvas, const UiPalette& pal,
                  int x, int y, int w, int h, float value01,
                  bool active, uint16_t fillCol, bool focused) {
    if (w < 4 || h < 3) return;
    // Minimal OP-1 slider: slim recessed track + solid fill + crisp end-cap marker
    int midY = y + h / 2;
    int trackH = (h >= 7) ? 5 : h;
    int trackY = midY - trackH / 2;

    canvas.fillRect(x, trackY, w, trackH, pal.card);
    canvas.drawFastHLine(x, midY, w, pal.border);

    int fillW = static_cast<int>(clamp01(value01) * static_cast<float>(w - 2) + 0.5f);
    if (fillW < 0) fillW = 0;
    if (fillW > w - 2) fillW = w - 2;

    if (active) {
        if (fillW > 0) {
            canvas.fillRect(x, trackY, fillW, trackH, fillCol);
        }
        // Crisp 2 px thumb cap at value position
        canvas.fillRect(x + fillW, y, 2, h, focused ? pal.text : fillCol);
    } else if (focused) {
        canvas.fillRect(x + fillW, y, 2, h, pal.muted);
    }
}

void drawLabeledParam(PondCanvas& canvas, const UiPalette& pal,
                      int x, int y, int w,
                      const char* label, const char* valueText,
                      float value01, bool active, uint16_t fillCol,
                      bool focused, int labelW, int valW) {
    uint16_t lblCol = focused ? pal.text : (active ? fillCol : pal.muted);
    canvas.setTextColor(lblCol);
    canvas.drawString(label, x, y + 1);

    int barX = x + labelW;
    int barW = w - labelW - valW - 2;
    if (barW < 10) barW = 10;
    drawParamBar(canvas, pal, barX, y + 1, barW, 7, value01, active, fillCol, focused);

    canvas.setTextColor(focused ? pal.text : (active ? pal.text : pal.muted));
    canvas.setTextDatum(top_right);
    canvas.drawString(valueText, x + w, y + 1);
    canvas.setTextDatum(top_left);
}

void drawVerticalFader(PondCanvas& canvas, const UiPalette& pal,
                       int x, int y, int w, int h, float value01, uint16_t fillCol) {
    if (w < 3 || h < 6) return;
    // Recessed channel rail with a crisp 1 px center line
    canvas.fillRect(x, y, w, h, pal.card);
    canvas.drawFastVLine(x + w / 2, y + 1, h - 2, pal.border);

    int innerH = h - 2;
    int fillH = static_cast<int>(clamp01(value01) * static_cast<float>(innerH) + 0.5f);
    if (fillH > innerH) fillH = innerH;
    int topY = y + h - 1 - fillH;
    if (fillH > 0) {
        canvas.fillRect(x + 1, topY, w - 2, fillH, fillCol);
    }
    // Minimal 2 px horizontal fader cap (only on wide faders, not slim meters)
    if (w >= 9) {
        int capY = (topY <= y) ? y : ((topY >= y + h - 2) ? (y + h - 2) : (topY - 1));
        canvas.fillRect(x - 1, capY, w + 2, 2, pal.text);
    }
}

void drawVuMini(PondCanvas& canvas, const UiPalette& pal,
                int x, int y, int w, int h, float levelL, float levelR) {
    // Borderless LED-segment VU bar (sleek, zero frame clutter)
    int barH = (h >= 7) ? 3 : 2;
    int yL = y + 1;
    int yR = y + h - barH - 1;

    auto drawBar = [&](int by, float lvl) {
        lvl = clamp01(lvl);
        int fillW = static_cast<int>(lvl * static_cast<float>(w));
        for (int px = 0; px < w; px += 2) {
            if (px < fillW) {
                float frac = static_cast<float>(px) / static_cast<float>(w);
                uint16_t col = (frac > 0.82f) ? pal.coral : (frac > 0.58f ? pal.amber : pal.mint);
                canvas.drawFastVLine(x + px, by, barH, col);
            } else {
                canvas.drawPixel(x + px, by + barH / 2, pal.border);
            }
        }
    };
    drawBar(yL, levelL);
    drawBar(yR, levelR);
}

// =============================================================================
// Synth Sound-Design Visualizers (OP-1 Oscilloscope Style ADSR & Filter Curve)
// =============================================================================

void drawAdsrGraph(PondCanvas& canvas, const UiPalette& pal,
                   int x, int y, int w, int h,
                   float attack01, float decay01, float sustain01, float release01,
                   bool active, uint16_t accentCol, int8_t selectedStage) {
    // Clean frameless plot with subtle bottom axis & corner ticks
    canvas.fillRect(x, y, w, h, pal.bg);
    canvas.drawFastHLine(x, y + h - 1, w, pal.border);
    canvas.drawFastVLine(x, y, h, pal.border);

    const int padX = 3;
    const int padY = 4;
    const int gx = x + padX;
    const int gy = y + padY;
    const int gw = w - padX * 2;
    const int gh = h - padY * 2;
    if (gw < 16 || gh < 10) return;

    const float a = clamp01(attack01);
    const float d = clamp01(decay01);
    const float s = clamp01(sustain01);
    const float r = clamp01(release01);

    const int yBase = gy + gh - 1;
    const int yTop  = gy;
    const int yMid  = gy + gh / 2;
    for (int px = gx; px < gx + gw; px += 4) {
        canvas.drawPixel(px, yMid, pal.border);
    }

    const int maxSegW = (gw * 28) / 100;
    const int minSegW = 3;
    int wA = minSegW + static_cast<int>(a * static_cast<float>(maxSegW - minSegW) + 0.5f);
    int wD = minSegW + static_cast<int>(d * static_cast<float>(maxSegW - minSegW) + 0.5f);
    int wR = minSegW + static_cast<int>(r * static_cast<float>(maxSegW - minSegW) + 0.5f);
    int wS = gw - (wA + wD + wR);
    if (wS < 6) wS = 6;

    const int x0 = gx;
    const int xA = x0 + wA;
    const int xD = xA + wD;
    const int xS = xD + wS;
    const int xR = (xS + wR < gx + gw - 1) ? (xS + wR) : (gx + gw - 1);
    const int yS = yBase - static_cast<int>(s * static_cast<float>(gh - 1) + 0.5f);

    // Subtle dotted note-off guide at sustain end
    for (int py = gy; py < yBase; py += 3) {
        canvas.drawPixel(xS, py, pal.border);
    }

    auto segColor = [&](int8_t stage) -> uint16_t {
        if (!active) return (selectedStage == stage) ? pal.muted : pal.border;
        return (selectedStage == stage) ? pal.amber : accentCol;
    };

    auto drawSeg = [&](int ax, int ay, int bx, int by, int8_t stage) {
        uint16_t col = segColor(stage);
        canvas.drawLine(ax, ay, bx, by, col);
        if (selectedStage == stage) {
            if (ay > yTop && by > yTop) {
                canvas.drawLine(ax, ay - 1, bx, by - 1, pal.text);
            } else {
                canvas.drawLine(ax, ay + 1, bx, by + 1, pal.text);
            }
        }
    };

    drawSeg(x0, yBase, xA, yTop,  0);
    drawSeg(xA, yTop,  xD, yS,    1);
    drawSeg(xD, yS,    xS, yS,    2);
    drawSeg(xS, yS,    xR, yBase, 3);

    uint16_t dotCol = active ? pal.text : pal.muted;
    canvas.fillRect(xA - 1, yTop - 1, 3, 3, (selectedStage == 0) ? pal.amber : dotCol);
    canvas.fillRect(xD - 1, yS - 1,   3, 3, (selectedStage == 1 || selectedStage == 2) ? pal.amber : dotCol);
    canvas.fillRect(xS - 1, yS - 1,   3, 3, (selectedStage == 2 || selectedStage == 3) ? pal.amber : dotCol);

    if (!active && w >= 40 && h >= 18) {
        canvas.setTextColor(pal.muted);
        canvas.drawString("PTCH", x + w - 26, y + 2);
    }
}

void drawFilterCurve(PondCanvas& canvas, const UiPalette& pal,
                     int x, int y, int w, int h,
                     FilterType type, float cutoff01, float resonance01,
                     bool active, uint16_t accentCol) {
    // Clean OP-1 frameless plot with crisp L-axes and dotted unity line
    canvas.fillRect(x, y, w, h, pal.bg);
    canvas.drawFastHLine(x, y + h - 1, w, pal.border);
    canvas.drawFastVLine(x, y, h, pal.border);

    const int padX = 3;
    const int padY = 4;
    const int gx = x + padX;
    const int gy = y + padY;
    const int gw = w - padX * 2;
    const int gh = h - padY * 2;
    if (gw < 16 || gh < 10) return;

    const float cut = clamp01(cutoff01);
    const float res = clamp01(resonance01);

    const int yBase = gy + gh - 1;
    const float passY = 0.56f;
    const int yPass = yBase - static_cast<int>(passY * static_cast<float>(gh - 1));
    for (int px = gx; px < gx + gw; px += 4) {
        canvas.drawPixel(px, yPass, pal.border);
    }

    const int cutX = gx + static_cast<int>(cut * static_cast<float>(gw - 1) + 0.5f);
    if (active && type != FLT_NONE) {
        for (int py = gy; py < yBase; py += 3) {
            canvas.drawPixel(cutX, py, pal.border);
        }
    }

    const uint16_t curveCol = (active && type != FLT_NONE) ? accentCol : pal.muted;

    int prevX = -1;
    int prevY = -1;
    for (int i = 0; i <= gw - 1; i += 2) {
        float fx = static_cast<float>(i) / static_cast<float>(gw - 1);
        float d  = fx - cut;
        float mag = passY;

        if (active && type != FLT_NONE) {
            float qWidth = 0.10f - res * 0.055f;
            float u = d / qWidth;
            float peak = (res * 0.42f) / (1.0f + u * u);

            switch (type) {
                case FLT_LPF: {
                    float atten = (d > 0.0f) ? (1.0f / (1.0f + d * d * 24.0f)) : 1.0f;
                    mag = passY * atten + peak;
                    break;
                }
                case FLT_LPF24: {
                    float atten = (d > 0.0f) ? (1.0f / (1.0f + d * d * 75.0f)) : 1.0f;
                    mag = passY * atten + peak * 1.12f;
                    break;
                }
                case FLT_HPF: {
                    float atten = (d < 0.0f) ? (1.0f / (1.0f + d * d * 36.0f)) : 1.0f;
                    mag = passY * atten + peak;
                    break;
                }
                case FLT_BPF: {
                    float bw = 0.16f - res * 0.09f;
                    float ub = d / bw;
                    mag = (passY + res * 0.36f) / (1.0f + ub * ub);
                    break;
                }
                case FLT_NOTCH: {
                    float bw = 0.12f - res * 0.06f;
                    float un = d / bw;
                    float dip = 1.0f - 0.92f / (1.0f + un * un);
                    mag = passY * dip;
                    break;
                }
                case FLT_PHASER: {
                    float notch1 = 1.0f - 0.65f / (1.0f + (d / 0.08f) * (d / 0.08f));
                    float d2 = d - 0.22f;
                    float notch2 = 1.0f - 0.55f / (1.0f + (d2 / 0.08f) * (d2 / 0.08f));
                    mag = passY * notch1 * notch2 + peak * 0.5f;
                    break;
                }
                default:
                    mag = passY;
                    break;
            }
        }

        mag = clamp01(mag);
        int px = gx + i;
        int py = yBase - static_cast<int>(mag * static_cast<float>(gh - 1) + 0.5f);
        if (prevX >= 0) {
            canvas.drawLine(prevX, prevY, px, py, curveCol);
            if (active && type != FLT_NONE && py > gy) {
                canvas.drawLine(prevX, prevY - 1, px, py - 1, curveCol);
            }
        }
        prevX = px;
        prevY = py;
    }

    // Crisp cutoff point dot on active curve
    if (active && type != FLT_NONE) {
        canvas.fillRect(cutX - 1, yBase - 2, 3, 3, pal.coral);
    } else if (!active && w >= 40 && h >= 18) {
        canvas.setTextColor(pal.muted);
        canvas.drawString("PTCH", x + w - 26, y + 2);
    }
}

// =============================================================================
// Reusable Scrollable Menu / List Widget (Flat OP-1 Rows, Left Accent Bar)
// =============================================================================

uint8_t drawMenuList(PondCanvas& canvas, const UiPalette& pal,
                     int x, int y, int w, int h,
                     const MenuItem* items, uint8_t count,
                     const MenuState& st, void* ctx,
                     uint16_t accentCol, int rowH) {
    if (!items || count == 0 || rowH < 10) return 0;

    uint8_t visible = static_cast<uint8_t>(h / rowH);
    if (visible == 0) visible = 1;

    const bool hasScroll = (count > visible);
    const int contentW = hasScroll ? (w - 5) : w;

    for (uint8_t row = 0; row < visible; ++row) {
        uint8_t idx = static_cast<uint8_t>(st.scrollTop + row);
        if (idx >= count) break;

        const MenuItem& it = items[idx];
        const bool sel = (idx == st.cursor);
        const int ry = y + row * rowH;

        if (sel) {
            canvas.fillRect(x, ry, contentW, rowH - 1, pal.card);
            canvas.fillRect(x, ry, 2, rowH - 1, accentCol);
        } else {
            canvas.drawFastHLine(x + 2, ry + rowH - 1, contentW - 4, pal.border);
        }

        const int textY = ry + (rowH - 9) / 2;
        canvas.setTextColor(sel ? pal.text : pal.muted);
        canvas.drawString(it.label ? it.label : "", x + 7, textY);

        int32_t val = it.getInt ? it.getInt(ctx) : 0;
        char valBuf[24] = {0};

        switch (it.type) {
            case MENU_TOGGLE: {
                bool on = (val != 0);
                canvas.setTextColor(on ? pal.mint : pal.muted);
                canvas.setTextDatum(top_right);
                canvas.drawString(on ? "ON" : "OFF", x + contentW - 5, textY);
                canvas.setTextDatum(top_left);
                break;
            }
            case MENU_ENUM: {
                const char* opt = (it.enumLabels && val >= 0 && val <= it.maxVal)
                    ? it.enumLabels[val]
                    : "?";
                snprintf(valBuf, sizeof(valBuf), sel ? "< %s >" : "%s", opt);
                canvas.setTextColor(sel ? accentCol : pal.text);
                canvas.setTextDatum(top_right);
                canvas.drawString(valBuf, x + contentW - 5, textY);
                canvas.setTextDatum(top_left);
                break;
            }
            case MENU_INT: {
                snprintf(valBuf, sizeof(valBuf), "%ld%s",
                         static_cast<long>(val), it.unitSuffix ? it.unitSuffix : "");
                canvas.setTextColor(sel ? pal.amber : pal.text);
                canvas.setTextDatum(top_right);
                canvas.drawString(valBuf, x + contentW - 5, textY);
                canvas.setTextDatum(top_left);
                break;
            }
            case MENU_FLOAT: {
                float norm = clamp01(static_cast<float>(val) / 100.0f);
                drawParamBar(canvas, pal, x + contentW - 68, ry + (rowH - 7) / 2, 40, 7,
                             norm, true, accentCol, sel);
                snprintf(valBuf, sizeof(valBuf), "%ld%%", static_cast<long>(val));
                canvas.setTextColor(sel ? pal.amber : pal.text);
                canvas.setTextDatum(top_right);
                canvas.drawString(valBuf, x + contentW - 4, textY);
                canvas.setTextDatum(top_left);
                break;
            }
            case MENU_ACTION: {
                canvas.setTextColor(sel ? accentCol : pal.muted);
                canvas.setTextDatum(top_right);
                canvas.drawString(sel ? ">" : "", x + contentW - 6, textY);
                canvas.setTextDatum(top_left);
                break;
            }
        }
    }

    // Razor-thin 2 px scrollbar on right edge
    if (hasScroll) {
        int sbX = x + w - 2;
        canvas.drawFastVLine(sbX, y, h - 1, pal.border);
        int thumbH = (h * visible) / count;
        if (thumbH < 8) thumbH = 8;
        int maxTop = count - visible;
        int thumbY = y + ((h - 1 - thumbH) * st.scrollTop) / (maxTop > 0 ? maxTop : 1);
        canvas.fillRect(sbX - 1, thumbY, 2, thumbH, accentCol);
    }

    return visible;
}

bool handleMenuInput(MenuState& st, const MenuItem* items, uint8_t count,
                     uint8_t visibleRows, const InputFrame& in, void* ctx) {
    if (!items || count == 0) return false;
    if (st.cursor >= count) st.cursor = count - 1;
    if (visibleRows == 0) visibleRows = 1;

    bool changed = false;

    if (in.navUp) {
        st.cursor = (st.cursor + count - 1) % count;
        changed = true;
    }
    if (in.navDown) {
        st.cursor = (st.cursor + 1) % count;
        changed = true;
    }

    if (st.cursor < st.scrollTop) {
        st.scrollTop = st.cursor;
    } else if (st.cursor >= st.scrollTop + visibleRows) {
        st.scrollTop = static_cast<uint8_t>(st.cursor - visibleRows + 1);
    }

    const MenuItem& it = items[st.cursor];
    const int32_t step = (it.step > 0) ? it.step : 1;

    switch (it.type) {
        case MENU_TOGGLE:
            if (in.enter || in.navLeft || in.navRight) {
                if (it.getInt && it.setInt) {
                    it.setInt(ctx, it.getInt(ctx) ? 0 : 1);
                    changed = true;
                }
            }
            break;

        case MENU_ENUM:
            if (it.getInt && it.setInt && it.maxVal >= 0) {
                int32_t n = it.maxVal + 1;
                int32_t v = it.getInt(ctx);
                if (in.navLeft) {
                    it.setInt(ctx, (v + n - 1) % n);
                    changed = true;
                } else if (in.navRight || in.enter) {
                    it.setInt(ctx, (v + 1) % n);
                    changed = true;
                }
            }
            break;

        case MENU_INT:
        case MENU_FLOAT:
            if (it.getInt && it.setInt) {
                int32_t v = it.getInt(ctx);
                int32_t lo = (it.type == MENU_FLOAT) ? 0 : it.minVal;
                int32_t hi = (it.type == MENU_FLOAT) ? 100 : it.maxVal;
                if (in.navLeft) {
                    v -= step;
                    if (v < lo) v = lo;
                    it.setInt(ctx, v);
                    changed = true;
                } else if (in.navRight) {
                    v += step;
                    if (v > hi) v = hi;
                    it.setInt(ctx, v);
                    changed = true;
                }
            }
            break;

        case MENU_ACTION:
            if (in.enter && it.onAction) {
                it.onAction(ctx);
                changed = true;
            }
            break;
    }

    return changed;
}

} // namespace ui
} // namespace pond
