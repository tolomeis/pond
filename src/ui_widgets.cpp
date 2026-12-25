/**
 * @file ui_widgets.cpp
 * @brief Implementation of lightweight reusable UI widgets for Pond's 8-bit `M5Canvas`.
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
// Basic Layout & Control Primitives
// =============================================================================

void drawCard(PondCanvas& canvas, const UiPalette& pal,
              int x, int y, int w, int h, uint16_t borderCol, int radius) {
    canvas.fillRoundRect(x, y, w, h, radius, pal.card);
    canvas.drawRoundRect(x, y, w, h, radius, borderCol);
}

void drawBadge(PondCanvas& canvas, const UiPalette& pal,
               int x, int y, int w, int h, uint16_t fillCol, uint16_t textCol,
               const char* label, int textPadX) {
    (void)pal;
    canvas.fillRoundRect(x, y, w, h, 2, fillCol);
    canvas.setTextColor(textCol);
    canvas.drawString(label, x + textPadX, y + (h - 8) / 2);
}

void drawParamBar(PondCanvas& canvas, const UiPalette& pal,
                  int x, int y, int w, int h, float value01,
                  bool active, uint16_t fillCol, bool focused) {
    canvas.fillRect(x, y, w, h, pal.bg);
    canvas.drawRect(x, y, w, h, focused ? pal.text : pal.border);
    if (active) {
        int innerW = w - 2;
        int fillW = static_cast<int>(clamp01(value01) * static_cast<float>(innerW) + 0.5f);
        if (fillW > innerW) fillW = innerW;
        if (fillW > 0) {
            canvas.fillRect(x + 1, y + 1, fillW, h - 2, fillCol);
        }
    }
}

void drawLabeledParam(PondCanvas& canvas, const UiPalette& pal,
                      int x, int y, int w,
                      const char* label, const char* valueText,
                      float value01, bool active, uint16_t fillCol,
                      bool focused, int labelW, int valW) {
    // Label on the left (bright white if focused, accent if active, muted otherwise)
    uint16_t lblCol = focused ? pal.text : (active ? fillCol : pal.muted);
    canvas.setTextColor(lblCol);
    canvas.drawString(label, x, y + 1);

    // Horizontal bar in the center
    int barX = x + labelW;
    int barW = w - labelW - valW - 2;
    if (barW < 10) barW = 10;
    drawParamBar(canvas, pal, barX, y, barW, 9, value01, active, fillCol, focused);

    // Value readout on the right
    canvas.setTextColor(focused ? pal.amber : (active ? pal.text : pal.muted));
    canvas.drawString(valueText, barX + barW + 3, y + 1);
}

void drawVerticalFader(PondCanvas& canvas, const UiPalette& pal,
                       int x, int y, int w, int h, float value01, uint16_t fillCol) {
    canvas.fillRoundRect(x, y, w, h, 2, pal.bg);
    int innerH = h - 2;
    int fillH = static_cast<int>(clamp01(value01) * static_cast<float>(innerH) + 0.5f);
    if (fillH > innerH) fillH = innerH;
    if (fillH > 0) {
        canvas.fillRoundRect(x + 1, y + h - 1 - fillH, w - 2, fillH, 1, fillCol);
    }
}

void drawVuMini(PondCanvas& canvas, const UiPalette& pal,
                int x, int y, int w, int h, float levelL, float levelR) {
    canvas.fillRect(x, y, w, h, pal.bg);
    canvas.drawRect(x, y, w, h, pal.border);

    auto drawBar = [&](int by, int bh, float lvl) {
        lvl = clamp01(lvl);
        int fillW = static_cast<int>(lvl * (w - 2));
        for (int px = 0; px < fillW; px += 2) {
            float frac = static_cast<float>(px) / static_cast<float>(w - 2);
            uint16_t col = (frac > 0.82f) ? pal.coral : (frac > 0.58f ? pal.amber : pal.mint);
            canvas.drawFastVLine(x + 1 + px, by, bh, col);
        }
    };
    drawBar(y + 1, 3, levelL);
    drawBar(y + 5, 3, levelR);
}

// =============================================================================
// Synth Sound-Design Visualizers (ADSR Envelope & Filter Response)
// =============================================================================

void drawAdsrGraph(PondCanvas& canvas, const UiPalette& pal,
                   int x, int y, int w, int h,
                   float attack01, float decay01, float sustain01, float release01,
                   bool active, uint16_t accentCol, int8_t selectedStage) {
    canvas.fillRect(x, y, w, h, pal.bg);
    canvas.drawRect(x, y, w, h, pal.border);

    const int padX = 3;
    const int padY = 3;
    const int gx = x + padX;
    const int gy = y + padY;
    const int gw = w - padX * 2;
    const int gh = h - padY * 2;
    if (gw < 16 || gh < 10) return;

    const float a = clamp01(attack01);
    const float d = clamp01(decay01);
    const float s = clamp01(sustain01);
    const float r = clamp01(release01);

    // Subtle horizontal guide lines (mid & baseline)
    const int yBase = gy + gh - 1;
    const int yTop  = gy;
    const int yMid  = gy + gh / 2;
    for (int px = gx; px < gx + gw; px += 4) {
        canvas.drawPixel(px, yMid, pal.card);
    }

    // Horizontal segment budget: A (max 28%), D (max 28%), S hold (16% min), R (max 28%)
    const int maxSegW = (gw * 28) / 100;
    const int minSegW = 3;
    int wA = minSegW + static_cast<int>(a * static_cast<float>(maxSegW - minSegW) + 0.5f);
    int wD = minSegW + static_cast<int>(d * static_cast<float>(maxSegW - minSegW) + 0.5f);
    int wR = minSegW + static_cast<int>(r * static_cast<float>(maxSegW - minSegW) + 0.5f);
    int wS = gw - (wA + wD + wR);
    if (wS < 6) {
        // Compress proportionally only if rounding squeezed sustain plateau
        wS = 6;
    }

    const int x0 = gx;
    const int xA = x0 + wA;
    const int xD = xA + wD;
    const int xS = xD + wS;
    const int xR = (xS + wR < gx + gw - 1) ? (xS + wR) : (gx + gw - 1);

    const int yS = yBase - static_cast<int>(s * static_cast<float>(gh - 1) + 0.5f);

    // Vertical faint stage dividers at A peak, D end, and S end (note-off marker)
    canvas.drawFastVLine(xS, gy, gh, pal.card);

    auto segColor = [&](int8_t stage) -> uint16_t {
        if (!active) return (selectedStage == stage) ? pal.muted : pal.border;
        return (selectedStage == stage) ? pal.amber : accentCol;
    };

    auto drawSeg = [&](int ax, int ay, int bx, int by, int8_t stage) {
        uint16_t col = segColor(stage);
        canvas.drawLine(ax, ay, bx, by, col);
        if (selectedStage == stage) {
            // Double-thick highlight on the currently selected ADSR stage
            if (ay > yTop && by > yTop) {
                canvas.drawLine(ax, ay - 1, bx, by - 1, pal.text);
            } else {
                canvas.drawLine(ax, ay + 1, bx, by + 1, pal.text);
            }
        }
    };

    // Draw the 4 ADSR segments: Attack -> Decay -> Sustain -> Release
    drawSeg(x0, yBase, xA, yTop,  0);
    drawSeg(xA, yTop,  xD, yS,    1);
    drawSeg(xD, yS,    xS, yS,    2);
    drawSeg(xS, yS,    xR, yBase, 3);

    // Crisp vertex dots at breakpoints
    uint16_t dotCol = active ? pal.text : pal.muted;
    canvas.fillRect(xA - 1, yTop - 1, 3, 3, (selectedStage == 0) ? pal.amber : dotCol);
    canvas.fillRect(xD - 1, yS - 1,   3, 3, (selectedStage == 1 || selectedStage == 2) ? pal.amber : dotCol);
    canvas.fillRect(xS - 1, yS - 1,   3, 3, (selectedStage == 2 || selectedStage == 3) ? pal.amber : dotCol);

    // Subtle "PTCH" tag inside graph when factory patch envelope is untouched
    if (!active && w >= 40 && h >= 18) {
        canvas.setTextColor(pal.muted);
        canvas.drawString("PTCH", x + w - 27, y + 3);
    }
}

void drawFilterCurve(PondCanvas& canvas, const UiPalette& pal,
                     int x, int y, int w, int h,
                     FilterType type, float cutoff01, float resonance01,
                     bool active, uint16_t accentCol) {
    canvas.fillRect(x, y, w, h, pal.bg);
    canvas.drawRect(x, y, w, h, pal.border);

    const int padX = 3;
    const int padY = 3;
    const int gx = x + padX;
    const int gy = y + padY;
    const int gw = w - padX * 2;
    const int gh = h - padY * 2;
    if (gw < 16 || gh < 10) return;

    const float cut = clamp01(cutoff01);
    const float res = clamp01(resonance01);

    // Unity passband line sits at 55% height so resonance peaks rise clearly above it
    const int yBase = gy + gh - 1;
    const float passY = 0.56f;
    const int yPass = yBase - static_cast<int>(passY * static_cast<float>(gh - 1));
    for (int px = gx; px < gx + gw; px += 4) {
        canvas.drawPixel(px, yPass, pal.card);
    }

    // Vertical cutoff crosshair marker
    const int cutX = gx + static_cast<int>(cut * static_cast<float>(gw - 1) + 0.5f);
    if (active && type != FLT_NONE) {
        canvas.drawFastVLine(cutX, gy, gh, pal.card);
    }

    const uint16_t curveCol = (active && type != FLT_NONE) ? accentCol : pal.border;

    // Sample curve every 2 pixels for fast, smooth integer plotting
    int prevX = -1;
    int prevY = -1;
    for (int i = 0; i <= gw - 1; i += 2) {
        float fx = static_cast<float>(i) / static_cast<float>(gw - 1);
        float d  = fx - cut; // Signed distance from cutoff in normalized log-freq space
        float mag = passY;

        if (active && type != FLT_NONE) {
            // Smooth resonant peak bell centered at cutoff (`exp`-free rational bump)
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
        }
        prevX = px;
        prevY = py;
    }

    if (!active && w >= 40 && h >= 18) {
        canvas.setTextColor(pal.muted);
        canvas.drawString("PTCH", x + w - 27, y + 3);
    }
}

// =============================================================================
// Reusable Scrollable Menu / List Widget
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
    const int contentW = hasScroll ? (w - 6) : w;

    for (uint8_t row = 0; row < visible; ++row) {
        uint8_t idx = static_cast<uint8_t>(st.scrollTop + row);
        if (idx >= count) break;

        const MenuItem& it = items[idx];
        const bool sel = (idx == st.cursor);
        const int ry = y + row * rowH;

        canvas.fillRoundRect(x, ry, contentW, rowH - 1, 2, sel ? pal.border : pal.card);
        if (sel) {
            canvas.drawRoundRect(x, ry, contentW, rowH - 1, 2, accentCol);
        }

        const int textY = ry + (rowH - 9) / 2;
        canvas.setTextColor(sel ? pal.text : pal.muted);
        canvas.drawString(it.label ? it.label : "", x + 5, textY);

        int32_t val = it.getInt ? it.getInt(ctx) : 0;
        char valBuf[24] = {0};

        switch (it.type) {
            case MENU_TOGGLE: {
                bool on = (val != 0);
                drawBadge(canvas, pal, x + contentW - 30, ry + 2, 26, rowH - 5,
                          on ? pal.mint : pal.bg, on ? pal.bg : pal.muted,
                          on ? "ON" : "OFF", on ? 7 : 4);
                break;
            }
            case MENU_ENUM: {
                const char* opt = (it.enumLabels && val >= 0 && val <= it.maxVal)
                    ? it.enumLabels[val]
                    : "?";
                snprintf(valBuf, sizeof(valBuf), sel ? "<%s>" : "%s", opt);
                canvas.setTextColor(sel ? pal.amber : pal.text);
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
                drawParamBar(canvas, pal, x + contentW - 64, ry + (rowH - 8) / 2, 40, 7,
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
                canvas.drawString("[ENT >]", x + contentW - 5, textY);
                canvas.setTextDatum(top_left);
                break;
            }
        }
    }

    // Minimal right-edge scrollbar when list exceeds visible height
    if (hasScroll) {
        int sbX = x + w - 4;
        canvas.fillRect(sbX, y, 3, h - 1, pal.bg);
        int thumbH = (h * visible) / count;
        if (thumbH < 8) thumbH = 8;
        int maxTop = count - visible;
        int thumbY = y + ((h - 1 - thumbH) * st.scrollTop) / (maxTop > 0 ? maxTop : 1);
        canvas.fillRect(sbX, thumbY, 3, thumbH, accentCol);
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

    // Keep cursor inside the visible scroll window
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
