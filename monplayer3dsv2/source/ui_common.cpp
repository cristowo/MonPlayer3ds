#include "ui_common.h"
#include <cmath>
#include <cstdio>

float uiClampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

float uiSmoothstep(float t) {
    t = uiClampf(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float uiSnapCoord(float v) {
    return floorf(v) + 0.5f;
}

bool uiParseText(C2D_Text* text, C2D_TextBuf buf, const std::string& str) {
    C2D_TextBufClear(buf);
    std::string work = str.empty() ? " " : str;
    work.push_back(' ');

    const char* stop = C2D_TextParse(text, buf, work.c_str());
    if (!stop)
        return false;
    C2D_TextOptimize(text);
    return (*stop == '\0');
}

void uiDrawTextLine(C2D_TextBuf buf, const std::string& text,
                    float x, float y, float z, float scale, u32 color) {
    C2D_Text txt;
    if (!uiParseText(&txt, buf, text))
        return;
    C2D_DrawText(&txt, C2D_WithColor, uiSnapCoord(x), uiSnapCoord(y), z,
                 scale, scale, color);
}

void uiDrawTextEllipsis(C2D_TextBuf buf, const std::string& text,
                        float x, float y, float maxWidth, float scale, u32 color,
                        float z) {
    if (text.empty() || maxWidth <= 1.0f) return;

    C2D_Text probe;
    if (!uiParseText(&probe, buf, text))
        return;
    float w = 0.0f, h = 0.0f;
    C2D_TextGetDimensions(&probe, scale, scale, &w, &h);
    if (w <= maxWidth + 1.0f) {
        uiDrawTextLine(buf, text, x, y, z, scale, color);
        return;
    }

    // No cortar en medio de una secuencia UTF-8 multibyte: dejaria bytes
    // sueltos que la fuente pinta como caracteres rotos/"?". snapUtf8
    // retrocede el corte hasta el inicio del caracter.
    auto snapUtf8 = [&text](size_t n) {
        while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80) --n;
        return n;
    };

    std::string ell = "...";
    size_t lo = 0, hi = text.size();
    while (lo < hi) {
        size_t mid = lo + (hi - lo + 1) / 2;
        std::string trial = text.substr(0, snapUtf8(mid)) + "...";
        if (!uiParseText(&probe, buf, trial))
            break;
        C2D_TextGetDimensions(&probe, scale, scale, &w, &h);
        if (w <= maxWidth + 1.0f)
            lo = mid;
        else
            hi = mid - 1;
    }
    if (lo > 0)
        ell = text.substr(0, snapUtf8(lo)) + "...";

    uiDrawTextLine(buf, ell, x, y, z, scale, color);
}

void uiPlaylistPanelLayout(float anim, float& widthT, float& iconT) {
    const float kIconEnd = 0.25f;
    if (anim <= kIconEnd) {
        widthT = anim / kIconEnd;
        iconT = 0.0f;
    } else {
        widthT = 1.0f;
        iconT = (anim - kIconEnd) / (1.0f - kIconEnd);
    }
    widthT = uiClampf(widthT, 0.0f, 1.0f);
    iconT = uiClampf(iconT, 0.0f, 1.0f);
}

void uiFormatTime(char* buf, size_t bufsz, double seconds) {
    if (seconds <= 0.0) {
        snprintf(buf, bufsz, "--:--");
        return;
    }
    int total = (int)seconds;
    if (total > 35999) total = 35999;
    int m = total / 60;
    int s = total % 60;
    snprintf(buf, bufsz, "%d:%02d", m, s);
}

void uiDrawRoundRect(float x, float y, float z, float w, float h,
                     float r, u32 fill, u32 border) {
    if (r > w * 0.5f) r = w * 0.5f;
    if (r > h * 0.5f) r = h * 0.5f;
    C2D_DrawRectSolid(x + r, y, z, w - 2.0f * r, h, fill);
    C2D_DrawRectSolid(x, y + r, z, w, h - 2.0f * r, fill);
    if (r > 0.5f) {
        C2D_DrawCircleSolid(x + r,     y + r,     z, r, fill);
        C2D_DrawCircleSolid(x + w - r, y + r,     z, r, fill);
        C2D_DrawCircleSolid(x + r,     y + h - r, z, r, fill);
        C2D_DrawCircleSolid(x + w - r, y + h - r, z, r, fill);
    }
    if (border) {
        float t = 1.0f;
        C2D_DrawRectSolid(x + r, y, z + 0.01f, w - 2.0f * r, t, border);
        C2D_DrawRectSolid(x + r, y + h - t, z + 0.01f, w - 2.0f * r, t, border);
        C2D_DrawRectSolid(x, y + r, z + 0.01f, t, h - 2.0f * r, border);
        C2D_DrawRectSolid(x + w - t, y + r, z + 0.01f, t, h - 2.0f * r, border);
    }
}

void uiDrawMarquee(C2D_TextBuf buf, const std::string& text,
                   float x, float y, float maxWidth, float scale,
                   u32 color, float clockSec, float speedPxSec) {
    if (text.empty()) return;
    C2D_Text txt;
    if (!uiParseText(&txt, buf, text))
        return;

    float w = 0.0f, h = 0.0f;
    C2D_TextGetDimensions(&txt, scale, scale, &w, &h);
    const float sx = uiSnapCoord(x);
    const float sy = uiSnapCoord(y);
    const float fitW = maxWidth + 4.0f;
    if (w <= fitW) {
        C2D_DrawText(&txt, C2D_WithColor, sx, sy, 0.5f, scale, scale, color);
        return;
    }
    float gap = 48.0f;
    float period = w + gap;
    float off = fmodf(clockSec * speedPxSec, period);
    C2D_DrawText(&txt, C2D_WithColor, sx - off, sy, 0.5f, scale, scale, color);
    C2D_DrawText(&txt, C2D_WithColor, sx - off + period, sy, 0.5f, scale, scale, color);
}

void uiTopScissor(float x, float y, float w, float h) {
    C2D_Flush();
    u32 lx = (u32)floorf(y);
    u32 hx = (u32)ceilf(y + h);
    u32 ly = (u32)floorf(400.0f - x - w);
    u32 hy = (u32)ceilf(400.0f - x);
    C3D_SetScissor(GPU_SCISSOR_NORMAL, lx, ly, hx, hy);
}

void uiBotScissor(float x, float y, float w, float h) {
    C2D_Flush();
    u32 lx = (u32)floorf(y);
    u32 hx = (u32)ceilf(y + h);
    u32 ly = (u32)floorf(320.0f - x - w);
    u32 hy = (u32)ceilf(320.0f - x);
    C3D_SetScissor(GPU_SCISSOR_NORMAL, lx, ly, hx, hy);
}

void uiClearScissor() {
    C2D_Flush();
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
}

void uiDrawImageAspect(const LoadedImage& img, float x, float y, float z,
                       float boxSize) {
    if (!img.ok || !img.img.subtex) {
        uiDrawCoverPlaceholder(x, y, z, boxSize, 0xFF2A2A34, 0xFF5AC8AA);
        return;
    }
    float tw = (float)img.img.subtex->width;
    float th = (float)img.img.subtex->height;
    float scale = boxSize / (tw > th ? tw : th);
    float dw = tw * scale;
    float dh = th * scale;
    float dx = x + (boxSize - dw) * 0.5f;
    float dy = y + (boxSize - dh) * 0.5f;
    C2D_DrawImageAt(img.img, dx, dy, z, nullptr, scale, scale);
}

void uiDrawCoverPlaceholder(float x, float y, float z, float size,
                            u32 bg, u32 accent) {
    uiDrawRoundRect(x, y, z, size, size, 8.0f, bg, 0xFF3A3A48);
    float cx = x + size * 0.5f;
    float cy = y + size * 0.5f;
    C2D_DrawCircleSolid(cx, cy - size * 0.08f, z + 0.01f, size * 0.22f, accent);
    C2D_DrawRectSolid(cx - size * 0.04f, cy + size * 0.02f, z + 0.01f,
                      size * 0.08f, size * 0.28f, accent);
}

void uiDrawRoundRectBorder(float x, float y, float z, float w, float h, float r,
                           u32 fillCol, u32 borderCol, float borderW) {
    if (borderW > 0.f)
        uiDrawRoundRect(x, y, z, w, h, r + borderW, borderCol, 0);
    float ir = r > borderW ? r - borderW : 0.f;
    uiDrawRoundRect(x + borderW, y + borderW, z + 0.01f,
                    w - 2.f * borderW, h - 2.f * borderW, ir, fillCol, 0);
}

void uiDrawGridTile(const LoadedImage& img, float x, float y, float z,
                    float size, float radius, u32 placeholderBg,
                    float totalPad, float borderLineW,
                    u32 frameFill, u32 frameBord) {
    uiDrawRoundRectBorder(x, y, z, size, size, radius, frameFill, frameBord, borderLineW);

    const float ix = x + totalPad;
    const float iy = y + totalPad;
    const float is = size - 2.f * totalPad;
    const float ir = radius > totalPad ? radius - totalPad : 0.f;

    if (img.ok && img.img.subtex) {
        float sx = is / (float)img.img.subtex->width;
        float sy = is / (float)img.img.subtex->height;
        C2D_DrawImageAt(img.img, ix, iy, z + 0.02f, nullptr, sx, sy);
    } else {
        uiDrawRoundRect(ix, iy, z + 0.02f, is, is, ir, placeholderBg, 0);
    }
}
