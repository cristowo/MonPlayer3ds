#include "ui_tab_player.h"
#include "ui_common.h"   // uiDrawTextEllipsis, uiDrawRoundRect,
                         // uiDrawRoundRectBorder, uiSnapCoord, uiFormatTime, uiParseText
#include <cstdio>
#include <cmath>

// -----------------------------------------------------------------------
// Constantes de layout — pestaña "Actual" (y=24..240, area=216px)
// -----------------------------------------------------------------------
static const float TAB_Y0     = 24.f;   // inicio del contenido bajo el tab bar

// Mini-header (nombre playlist + X/Y)
static const float HDR_H      = 18.f;
static const float HDR_Y      = TAB_Y0;

// Separador bajo el mini-header
static const float SEP1_Y     = HDR_Y + HDR_H;

// 6 botones en 2 filas de 3
// Margen lateral: 10px, gap entre botones: 8px
// Ancho boton: (320 - 20 - 16) / 3 = 94.67 → 94px
// Alto boton: 40px
static const float BTN_MARG   = 10.f;
static const float BTN_GAP    = 8.f;
static const float BTN_W      = 94.f;
static const float BTN_H      = 40.f;
static const float BTN_R      = 6.f;    // radio esquinas

// Fila 1 (SHF, PREV, PLAY): y=50..90
// Fila 2 (STOP, NEXT, RPT): y=100..140
static const float BTN_ROW1_Y = TAB_Y0 + 26.f;   // y=50
static const float BTN_ROW2_Y = BTN_ROW1_Y + BTN_H + 10.f;  // y=100

// Posiciones X de los 3 botones por fila
static const float BTN_X[3] = {
    BTN_MARG,                          //  10
    BTN_MARG + BTN_W + BTN_GAP,        // 112
    BTN_MARG + 2*(BTN_W + BTN_GAP)     // 214
};

// Botones inferiores (Salir + Favorito) — pegados al borde inferior
static const float BOT_BTN_H    = 26.f;
static const float BOT_BTN_Y    = 240.f - BOT_BTN_H - 4.f;   // y=210
static const float BOT_BTN_EXIT_X = 10.f;
static const float BOT_BTN_EXIT_W = 100.f;
static const float BOT_BTN_FAV_X  = 210.f;
static const float BOT_BTN_FAV_W  = 100.f;

// Seek bar (zona tactil, barra visual) — justo encima de los botones inferiores
static const float SEEK_ZONE_H  = 24.f;
static const float SEEK_ZONE_Y  = BOT_BTN_Y - SEEK_ZONE_H - 4.f;  // y=180
static const float SEEK_TEXT_Y  = SEEK_ZONE_Y + 4.f;   // y=184
static const float SEEK_BAR_Y   = SEEK_ZONE_Y + 14.f;  // y=194
static const float SEEK_BAR_H   = 4.f;
static const float SEEK_X       = 52.f;    // deja espacio para "M:SS" izq
static const float SEEK_W       = 216.f;

// -----------------------------------------------------------------------
// Helpers locales
// -----------------------------------------------------------------------

static void fillRR(float x, float y, float z,
                   float w, float h, float r, u32 col) {
    uiDrawRoundRect(x, y, z, w, h, r, col, col);
}

// Devuelve true si el punto (px,py) esta dentro del boton de la fila/columna dados.
static bool hitBtn(int px, int py, int row, int col) {
    float bx = BTN_X[col];
    float by = (row == 0) ? BTN_ROW1_Y : BTN_ROW2_Y;
    return px >= (int)bx && px < (int)(bx + BTN_W) &&
           py >= (int)by && py < (int)(by + BTN_H);
}

static void drawBtn(C2D_TextBuf buf, float x, float y,
                    const char* label, bool active, bool pressed,
                    const PlayerColors& col) {
    u32 fill   = pressed ? col.btnOnFill
               : active  ? col.btnOnFill
                          : col.btnFill;
    u32 border = pressed ? col.btnOnBorder
               : active  ? col.btnOnBorder
                          : col.btnBorder;
    uiDrawRoundRectBorder(x, y, 0.4f, BTN_W, BTN_H, BTN_R, fill, border, 1.5f);

    C2D_Text tx; C2D_TextBufClear(buf);
    C2D_TextParse(&tx, buf, label); C2D_TextOptimize(&tx);
    float tw, th; C2D_TextGetDimensions(&tx, 0.44f, 0.44f, &tw, &th);
    u32 tcol = (active || pressed) ? col.accent : col.text;
    C2D_DrawText(&tx, C2D_WithColor,
                 uiSnapCoord(x + (BTN_W - tw) * 0.5f),
                 uiSnapCoord(y + (BTN_H - th) * 0.5f),
                 0.5f, 0.44f, 0.44f, tcol);
}

// Dibuja el icono de corazon (para el boton favorito).
static void drawHeartIcon(float cx, float cy, float z, u32 col) {
    float hx = cx - 6.f, hy = cy - 4.5f;
    fillRR(hx,     hy, z, 6.f, 4.f, 2.f, col);
    fillRR(hx+5.f, hy, z, 6.f, 4.f, 2.f, col);
    C2D_DrawTriangle(hx-1.f, hy+3.f, col,
                     hx+12.f, hy+3.f, col,
                     hx+5.5f, hy+9.f, col, z+0.01f);
}

// -----------------------------------------------------------------------
// uiTabPlayerUpdate — procesa input de la pestaña
// Llamado desde main.cpp en cada frame cuando la pestaña esta activa.
// -----------------------------------------------------------------------
TabPlayerResult uiTabPlayerUpdate(TabPlayerState& st,
                                  u32             kDown,
                                  touchPosition   touch,
                                  bool            tJustPressed,
                                  bool            tJustReleased,
                                  bool            tActive) {
    TabPlayerResult r{};
    int tx = (int)touch.px, ty = (int)touch.py;

    // --- Touch: inicio del gesto ---
    if (tJustPressed) {
        // Seek bar
        if (ty >= (int)SEEK_ZONE_Y && ty < (int)(SEEK_ZONE_Y + SEEK_ZONE_H)) {
            st.dragging = true;
            st.seekFrac = (float)(tx - (int)SEEK_X) / SEEK_W;
            if (st.seekFrac < 0.f) st.seekFrac = 0.f;
            if (st.seekFrac > 1.f) st.seekFrac = 1.f;
        }
        // Botones de control (fila 1: SHF PREV PLAY)
        for (int col = 0; col < 3; ++col) {
            if (hitBtn(tx, ty, 0, col)) {
                if (col == 0) r.toggleShuffle = true;
                if (col == 1) r.prevTrack     = true;
                if (col == 2) r.togglePause   = true;
            }
        }
        // Botones de control (fila 2: STOP NEXT RPT)
        for (int col = 0; col < 3; ++col) {
            if (hitBtn(tx, ty, 1, col)) {
                if (col == 0) r.stop          = true;
                if (col == 1) r.nextTrack     = true;
                if (col == 2) r.cycleRepeat   = true;
            }
        }
        // Boton Salir
        if (tx >= (int)BOT_BTN_EXIT_X && tx < (int)(BOT_BTN_EXIT_X + BOT_BTN_EXIT_W) &&
            ty >= (int)BOT_BTN_Y      && ty < (int)(BOT_BTN_Y + BOT_BTN_H))
            r.exitApp = true;
        // Boton Favorito
        if (tx >= (int)BOT_BTN_FAV_X  && tx < (int)(BOT_BTN_FAV_X + BOT_BTN_FAV_W) &&
            ty >= (int)BOT_BTN_Y       && ty < (int)(BOT_BTN_Y + BOT_BTN_H))
            r.toggleLike = true;
    }

    // --- Touch: drag sobre seek bar ---
    // Solo actualizar seekFrac cuando hay toque real (no frames de gracia).
    // En frames de gracia touch.px/py son 0,0 y causarian un salto al inicio.
    if (tActive && st.dragging) {
        bool hasTouch = (touch.px != 0 || touch.py != 0);
        if (hasTouch) {
            st.seekFrac = (float)(tx - (int)SEEK_X) / SEEK_W;
            if (st.seekFrac < 0.f) st.seekFrac = 0.f;
            if (st.seekFrac > 1.f) st.seekFrac = 1.f;
        }
    }

    // --- Touch: soltar (solo cuando habia drag activo) ---
    if (tJustReleased && st.dragging) {
        r.seekDone = true;
        r.seekFrac = st.seekFrac;
        st.dragging = false;
    }

    return r;
}

// -----------------------------------------------------------------------
// uiTabPlayerDraw — dibuja la pestaña "Actual"
// Llamado desde main.cpp en cada frame cuando la pestaña esta activa.
// -----------------------------------------------------------------------
void uiTabPlayerDraw(C2D_TextBuf          buf,
                     const TabPlayerState& st,
                     const PlayerColors&  col,
                     const char*          plName,
                     int                  posIdx,
                     int                  total,
                     bool                 playing,
                     bool                 shuffle,
                     int                  repeat,
                     float                trackPos,
                     float                trackLen,
                     bool                 liked) {

    // ---- Fondo ----
    C2D_DrawRectSolid(0, TAB_Y0, 0.1f, 320.f, 240.f - TAB_Y0, col.bg);

    // ---- Mini-header ----
    C2D_DrawRectSolid(0, HDR_Y, 0.2f, 320.f, HDR_H, col.panel);
    C2D_DrawRectSolid(0, SEP1_Y, 0.25f, 320.f, 1.f, col.sep);

    // Nombre de playlist (truncado)
    if (plName && plName[0]) {
        uiDrawTextEllipsis(buf, plName, 8.f, HDR_Y + 3.f, 240.f, 0.38f, col.dim, 0.3f);
    }
    // Posicion X/Y
    if (total > 0) {
        char pos[16]; snprintf(pos, sizeof(pos), "%d/%d", posIdx, total);
        C2D_Text tp; C2D_TextBufClear(buf);
        C2D_TextParse(&tp, buf, pos); C2D_TextOptimize(&tp);
        float pw, ph; C2D_TextGetDimensions(&tp, 0.38f, 0.38f, &pw, &ph);
        C2D_DrawText(&tp, C2D_WithColor, 320.f - pw - 6.f, HDR_Y + 3.f, 0.3f,
                     0.38f, 0.38f, col.dim);
    }

    // ---- Fila 1: SHF, PREV, PLAY/PAUSE ----
    const char* playLabel = playing ? "\xe2\x8f\xb8" : "\xe2\x96\xb6";  // ⏸ o ▶
    drawBtn(buf, BTN_X[0], BTN_ROW1_Y, "SHF",      shuffle, false, col);
    drawBtn(buf, BTN_X[1], BTN_ROW1_Y, "PREV",     false,   false, col);
    drawBtn(buf, BTN_X[2], BTN_ROW1_Y, playLabel,  playing, false, col);

    // ---- Fila 2: STOP, NEXT, RPT ----
    const char* rptLabel = repeat == 2 ? "RPT1" : "RPTA";
    drawBtn(buf, BTN_X[0], BTN_ROW2_Y, "STOP", false,       false, col);
    drawBtn(buf, BTN_X[1], BTN_ROW2_Y, "NEXT", false,       false, col);
    drawBtn(buf, BTN_X[2], BTN_ROW2_Y, rptLabel, repeat!=0, false, col);

    // ---- Seek bar ----
    C2D_DrawRectSolid(0, SEEK_ZONE_Y, 0.15f, 320.f, SEEK_ZONE_H, col.panel);

    float frac = st.dragging ? st.seekFrac
                             : (trackLen > 0.f ? trackPos / trackLen : 0.f);
    if (frac < 0.f) frac = 0.f;
    if (frac > 1.f) frac = 1.f;

    float showPos = st.dragging ? frac * trackLen : trackPos;
    char tl[12], tr[12];
    uiFormatTime(tl, sizeof(tl), (double)showPos);
    uiFormatTime(tr, sizeof(tr), (double)trackLen);

    uiDrawTextEllipsis(buf, tl, 4.f, SEEK_TEXT_Y, SEEK_X - 6.f, 0.40f, col.dim, 0.4f);

    C2D_Text tx2; C2D_TextBufClear(buf);
    if (uiParseText(&tx2, buf, tr)) {
        float tw2, th2; C2D_TextGetDimensions(&tx2, 0.40f, 0.40f, &tw2, &th2);
        C2D_DrawText(&tx2, C2D_WithColor, 320.f - tw2 - 4.f, SEEK_TEXT_Y, 0.4f,
                     0.40f, 0.40f, col.dim);
    }

    // Riel + relleno
    fillRR(SEEK_X, SEEK_BAR_Y, 0.3f, SEEK_W, SEEK_BAR_H, 2.f, col.barTrack);
    if (frac > 0.01f)
        fillRR(SEEK_X, SEEK_BAR_Y, 0.4f, SEEK_W * frac, SEEK_BAR_H, 2.f, col.bar);
    // Thumb
    C2D_DrawCircleSolid(SEEK_X + SEEK_W * frac, SEEK_BAR_Y + SEEK_BAR_H * 0.5f,
                        0.5f, st.dragging ? 7.f : 5.f, col.accent);

    // ---- Botones inferiores ----
    // Salir
    uiDrawRoundRectBorder(BOT_BTN_EXIT_X, BOT_BTN_Y, 0.3f,
                          BOT_BTN_EXIT_W, BOT_BTN_H, 5.f,
                          col.btnFill, col.btnBorder, 1.f);
    uiDrawTextEllipsis(buf, "\xe2\x86\x90 Salir",
                       BOT_BTN_EXIT_X + 8.f, BOT_BTN_Y + 6.f,
                       BOT_BTN_EXIT_W - 12.f, 0.42f, col.text, 0.4f);

    // Favorito
    u32 favFill   = liked ? (col.btnOnFill  ) : col.btnFill;
    u32 favBorder = liked ? (col.btnOnBorder) : col.btnBorder;
    uiDrawRoundRectBorder(BOT_BTN_FAV_X, BOT_BTN_Y, 0.3f,
                          BOT_BTN_FAV_W, BOT_BTN_H, 5.f, favFill, favBorder, 1.f);
    float hcx = BOT_BTN_FAV_X + BOT_BTN_FAV_W * 0.5f;
    float hcy = BOT_BTN_Y + BOT_BTN_H * 0.5f + 1.f;
    u32 heartCol = liked ? C2D_Color32(0xFF,0x60,0x80,0xFF) : (col.dim & 0xCCFFFFFF);
    drawHeartIcon(hcx, hcy, 0.4f, heartCol);
}
