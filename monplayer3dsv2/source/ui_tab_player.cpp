#include "ui_tab_player.h"
#include "ui_common.h"
#include <cstdio>
#include <cmath>

// -----------------------------------------------------------------------
// Layout — pestaña "Actual" (y=24..240)
// -----------------------------------------------------------------------
static const float TAB_Y0     = 24.f;

static const float HDR_H      = 18.f;
static const float HDR_Y      = TAB_Y0;
static const float SEP1_Y     = HDR_Y + HDR_H;

// 6 botones en 2 filas de 3
static const float BTN_MARG   = 10.f;
static const float BTN_GAP    = 8.f;
static const float BTN_W      = 94.f;
static const float BTN_H      = 40.f;
static const float BTN_R      = 6.f;
static const float BTN_ROW1_Y = TAB_Y0 + 26.f;   // y=50
static const float BTN_ROW2_Y = BTN_ROW1_Y + BTN_H + 10.f;  // y=100
static const float BTN_X[3]   = { BTN_MARG, BTN_MARG+BTN_W+BTN_GAP, BTN_MARG+2*(BTN_W+BTN_GAP) };

// 3 botones inferiores: Temporizador (izq) / Letra (centro) / Favorito (der)
static const float BOT_H       = 26.f;
static const float BOT_Y       = 240.f - BOT_H - 4.f;   // y=210
static const float BOT_W       = 100.f;
static const float BOT_TIMER_X = 4.f;                   // izquierda
static const float BOT_LYR_X   = 110.f;                 // centro
static const float BOT_FAV_X   = 320.f - BOT_W - 4.f;   // derecha (x=216)

// Seek bar — centrada verticalmente entre controles y botones inferiores
static const float SEEK_ZONE_H = 22.f;
static const float SEEK_ZONE_Y = BOT_Y - SEEK_ZONE_H - 4.f;
static const float SEEK_BAR_H  = 4.f;
static const float SEEK_CY     = SEEK_ZONE_Y + SEEK_ZONE_H * 0.5f;
static const float SEEK_TEXT_Y = SEEK_CY - 4.5f;   // texto (~9px) centrado
static const float SEEK_BAR_Y  = SEEK_CY - SEEK_BAR_H * 0.5f;  // barra centrada
static const float SEEK_X      = 52.f;
static const float SEEK_W      = 216.f;

// -----------------------------------------------------------------------
// Helpers
// -----------------------------------------------------------------------
static void fillRR(float x, float y, float z, float w, float h, float r, u32 col) {
    uiDrawRoundRect(x, y, z, w, h, r, col, col);
}

static bool hitBtn6(int px, int py, int row, int col) {
    float bx = BTN_X[col];
    float by = (row == 0) ? BTN_ROW1_Y : BTN_ROW2_Y;
    return px >= (int)bx && px < (int)(bx + BTN_W) &&
           py >= (int)by && py < (int)(by + BTN_H);
}

static bool hitBot(int px, int py, float bx) {   // bx = x del boton inferior
    return px >= (int)bx && px < (int)(bx + BOT_W) &&
           py >= (int)BOT_Y && py < (int)(BOT_Y + BOT_H);
}

// -----------------------------------------------------------------------
// Iconos procedurales (dibujados con primitivas, no dependen de la fuente).
// Todos centrados en (cx,cy), semi-tamano s, color c, profundidad z.
// -----------------------------------------------------------------------
static const float ICO_Z = 0.5f;

static void icoPlay(float cx, float cy, float s, u32 c) {
    C2D_DrawTriangle(cx-s*0.7f, cy-s, c, cx-s*0.7f, cy+s, c, cx+s, cy, c, ICO_Z);
}
static void icoPause(float cx, float cy, float s, u32 c) {
    float bw = s*0.55f;
    C2D_DrawRectSolid(cx-s,      cy-s, ICO_Z, bw, 2*s, c);
    C2D_DrawRectSolid(cx+s-bw,   cy-s, ICO_Z, bw, 2*s, c);
}
static void icoStop(float cx, float cy, float s, u32 c) {
    C2D_DrawRectSolid(cx-s, cy-s, ICO_Z, 2*s, 2*s, c);
}
static void icoPrev(float cx, float cy, float s, u32 c) {
    C2D_DrawRectSolid(cx-s, cy-s, ICO_Z, s*0.45f, 2*s, c);          // barra izq
    C2D_DrawTriangle(cx+s, cy-s, c, cx+s, cy+s, c, cx-s*0.2f, cy, c, ICO_Z); // ◀
}
static void icoNext(float cx, float cy, float s, u32 c) {
    C2D_DrawTriangle(cx-s, cy-s, c, cx-s, cy+s, c, cx+s*0.2f, cy, c, ICO_Z); // ▶
    C2D_DrawRectSolid(cx+s-s*0.45f, cy-s, ICO_Z, s*0.45f, 2*s, c);  // barra der
}
static void icoShuffle(float cx, float cy, float s, u32 c) {
    // Dos diagonales cruzadas + puntas de flecha en el lado derecho.
    C2D_DrawLine(cx-s, cy+s, c, cx+s, cy-s, c, 1.8f, ICO_Z);
    C2D_DrawLine(cx-s, cy-s, c, cx+s, cy+s, c, 1.8f, ICO_Z);
    C2D_DrawTriangle(cx+s, cy-s,      c, cx+s-s*0.8f, cy-s, c, cx+s, cy-s*0.1f, c, ICO_Z);
    C2D_DrawTriangle(cx+s, cy+s,      c, cx+s-s*0.8f, cy+s, c, cx+s, cy+s*0.1f, c, ICO_Z);
}
static void icoRepeat(float cx, float cy, float s, u32 c) {
    // Loop rectangular abierto con flechas opuestas (ciclo).
    float L=cx-s, R=cx+s, T=cy-s*0.7f, B=cy+s*0.7f;
    C2D_DrawRectSolid(L, T, ICO_Z, 2*s, 1.8f, c);            // linea superior
    C2D_DrawRectSolid(L, B, ICO_Z, 2*s, 1.8f, c);            // linea inferior
    C2D_DrawRectSolid(R-1.8f, T, ICO_Z, 1.8f, s*0.7f, c);    // baja derecha
    C2D_DrawRectSolid(L, cy,    ICO_Z, 1.8f, s*0.7f, c);     // sube izquierda
    C2D_DrawTriangle(R-s*0.45f, cy, c, R+s*0.45f, cy, c, R, cy+s*0.55f, c, ICO_Z); // ▼ der
    C2D_DrawTriangle(L-s*0.45f, cy, c, L+s*0.45f, cy, c, L, cy-s*0.55f, c, ICO_Z); // ▲ izq
}
static void icoMoon(float cx, float cy, float s, u32 c, u32 bg) {
    // Disco + disco de fondo desplazado para tallar la creciente.
    C2D_DrawCircleSolid(cx, cy, ICO_Z, s, c);
    C2D_DrawCircleSolid(cx+s*0.45f, cy-s*0.35f, ICO_Z+0.01f, s*0.85f, bg);
}
static void icoHeart(float cx, float cy, float s, u32 c) {
    // Dos lobulos circulares arriba + triangulo que baja a la punta.
    float r    = s * 0.55f;          // radio de cada lobulo
    float xoff = s * 0.5f;           // separacion horizontal de los lobulos
    float yc   = cy - s * 0.25f;     // centro vertical de los lobulos
    C2D_DrawCircleSolid(cx - xoff, yc, ICO_Z, r, c);
    C2D_DrawCircleSolid(cx + xoff, yc, ICO_Z, r, c);
    C2D_DrawTriangle(cx - xoff - r, yc, c,
                     cx + xoff + r, yc, c,
                     cx,            cy + s, c, ICO_Z);
}

// Dibuja solo el fondo de un boton de control (fila 1/2).
static void drawBtnBg(float x, float y, bool active, bool pressed,
                      const PlayerColors& col) {
    u32 fill   = (pressed || active) ? col.btnOnFill   : col.btnFill;
    u32 border = (pressed || active) ? col.btnOnBorder : col.btnBorder;
    uiDrawRoundRectBorder(x, y, 0.4f, BTN_W, BTN_H, BTN_R, fill, border, 1.5f);
}

// Fondo de un boton inferior + color de contenido devuelto por referencia.
static u32 drawBotBg(float bx, bool active, bool pressed, const PlayerColors& col) {
    u32 fill   = (pressed || active) ? col.btnOnFill   : col.btnFill;
    u32 border = (pressed || active) ? col.btnOnBorder : col.btnBorder;
    uiDrawRoundRectBorder(bx, BOT_Y, 0.4f, BOT_W, BOT_H, 5.f, fill, border, 1.f);
    return (active || pressed) ? col.accent : col.text;
}

// -----------------------------------------------------------------------
// uiTabPlayerUpdate
// -----------------------------------------------------------------------
TabPlayerResult uiTabPlayerUpdate(TabPlayerState& st,
                                  u32             kDown,
                                  touchPosition   touch,
                                  bool            tJustPressed,
                                  bool            tJustReleased,
                                  bool            tActive) {
    TabPlayerResult r{};
    int tx = (int)touch.px, ty = (int)touch.py;

    // --- Botones fisicos: A = play/pausa, Y = favorito ---
    if (kDown & KEY_A) r.togglePause = true;
    if (kDown & KEY_Y) r.toggleLike  = true;

    // --- Toque inicial ---
    if (tJustPressed) {
        // Seek bar
        if (ty >= (int)SEEK_ZONE_Y && ty < (int)(SEEK_ZONE_Y + SEEK_ZONE_H)) {
            st.dragging = true;
            st.seekFrac = (float)(tx - (int)SEEK_X) / SEEK_W;
            if (st.seekFrac < 0.f) st.seekFrac = 0.f;
            if (st.seekFrac > 1.f) st.seekFrac = 1.f;
        }
        // 6 botones de control
        // Fila 0: PREV | PLAY | NEXT
        // Fila 1: SHF  | STOP | RPT
        for (int col = 0; col < 3; ++col) {
            if (hitBtn6(tx, ty, 0, col)) {
                if (col == 0) r.prevTrack     = true;
                if (col == 1) r.togglePause   = true;
                if (col == 2) r.nextTrack     = true;
            }
            if (hitBtn6(tx, ty, 1, col)) {
                if (col == 0) r.toggleShuffle = true;
                if (col == 1) r.stop          = true;
                if (col == 2) r.cycleRepeat   = true;
            }
        }
        // 3 botones inferiores: Temporizador (izq) / Letra (centro) / Favorito (der)
        if (hitBot(tx, ty, BOT_TIMER_X)) r.cycleSleepTimer = true;  // main cicla el timer
        if (hitBot(tx, ty, BOT_LYR_X))   r.toggleLyrics = true;
        if (hitBot(tx, ty, BOT_FAV_X))   r.toggleLike = true;
    }

    // --- Drag seek bar: solo con toque real ---
    if (tActive && st.dragging) {
        bool hasTouch = (touch.px != 0 || touch.py != 0);
        if (hasTouch) {
            st.seekFrac = (float)(tx - (int)SEEK_X) / SEEK_W;
            if (st.seekFrac < 0.f) st.seekFrac = 0.f;
            if (st.seekFrac > 1.f) st.seekFrac = 1.f;
        }
    }

    // --- Soltar seek bar ---
    if (tJustReleased && st.dragging) {
        r.seekDone  = true;
        r.seekFrac  = st.seekFrac;
        st.dragging = false;
    }

    return r;
}

// -----------------------------------------------------------------------
// uiTabPlayerDraw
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
                     bool                 liked,
                     int                  sleepRemainMin,
                     bool                 lyricsOn) {

    C2D_DrawRectSolid(0, TAB_Y0, 0.1f, 320.f, 240.f - TAB_Y0, col.bg);

    // Mini-header
    C2D_DrawRectSolid(0, HDR_Y, 0.2f, 320.f, HDR_H, col.panel);
    C2D_DrawRectSolid(0, SEP1_Y, 0.25f, 320.f, 1.f, col.sep);
    if (plName && plName[0])
        uiDrawTextEllipsis(buf, plName, 8.f, HDR_Y + 3.f, 240.f, 0.38f, col.dim, 0.3f);
    if (total > 0) {
        char pos[16]; snprintf(pos, sizeof(pos), "%d/%d", posIdx, total);
        C2D_Text tp; C2D_TextBufClear(buf);
        C2D_TextParse(&tp, buf, pos); C2D_TextOptimize(&tp);
        float pw, ph; C2D_TextGetDimensions(&tp, 0.38f, 0.38f, &pw, &ph);
        C2D_DrawText(&tp, C2D_WithColor, 320.f - pw - 6.f, HDR_Y + 3.f, 0.3f,
                     0.38f, 0.38f, col.dim);
    }

    // Centro de un boton de control dadas su columna y fila.
    auto bcx = [](int coli){ return BTN_X[coli] + BTN_W * 0.5f; };
    auto bcy = [](float rowY){ return rowY + BTN_H * 0.5f; };
    const float IS = 8.f;   // semi-tamano de icono en botones grandes

    // Fila 1: PREV | PLAY/PAUSE | NEXT
    drawBtnBg(BTN_X[0], BTN_ROW1_Y, false,   false, col);
    icoPrev(bcx(0), bcy(BTN_ROW1_Y), IS, col.text);
    drawBtnBg(BTN_X[1], BTN_ROW1_Y, playing, false, col);
    if (playing) icoPause(bcx(1), bcy(BTN_ROW1_Y), IS, col.accent);
    else         icoPlay (bcx(1), bcy(BTN_ROW1_Y), IS, col.text);
    drawBtnBg(BTN_X[2], BTN_ROW1_Y, false,   false, col);
    icoNext(bcx(2), bcy(BTN_ROW1_Y), IS, col.text);

    // Fila 2: SHF | STOP | RPT (RPT1 muestra un "1" pequeno)
    drawBtnBg(BTN_X[0], BTN_ROW2_Y, shuffle, false, col);
    icoShuffle(bcx(0), bcy(BTN_ROW2_Y), IS, shuffle ? col.accent : col.text);
    drawBtnBg(BTN_X[1], BTN_ROW2_Y, false,   false, col);
    icoStop(bcx(1), bcy(BTN_ROW2_Y), IS*0.85f, col.text);
    drawBtnBg(BTN_X[2], BTN_ROW2_Y, repeat != 0, false, col);
    {
        u32 rc = (repeat != 0) ? col.accent : col.text;
        // El icono se desplaza a la izquierda si hay que mostrar el "1".
        float rcx = (repeat == 2) ? bcx(2) - 6.f : bcx(2);
        icoRepeat(rcx, bcy(BTN_ROW2_Y), IS, rc);
        if (repeat == 2) {
            C2D_Text o; C2D_TextBufClear(buf);
            C2D_TextParse(&o, buf, "1"); C2D_TextOptimize(&o);
            float ow, oh; C2D_TextGetDimensions(&o, 0.42f, 0.42f, &ow, &oh);
            C2D_DrawText(&o, C2D_WithColor,
                         uiSnapCoord(rcx + IS + 1.f),
                         uiSnapCoord(bcy(BTN_ROW2_Y) - oh*0.5f),
                         0.5f, 0.42f, 0.42f, rc);
        }
    }

    // Seek bar
    C2D_DrawRectSolid(0, SEEK_ZONE_Y, 0.15f, 320.f, SEEK_ZONE_H, col.panel);
    {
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
        fillRR(SEEK_X, SEEK_BAR_Y, 0.3f, SEEK_W, SEEK_BAR_H, 2.f, col.barTrack);
        if (frac > 0.01f)
            fillRR(SEEK_X, SEEK_BAR_Y, 0.4f, SEEK_W * frac, SEEK_BAR_H, 2.f, col.bar);
        C2D_DrawCircleSolid(SEEK_X + SEEK_W * frac, SEEK_CY, 0.5f,
                            st.dragging ? 7.f : 5.f, col.accent);
    }

    // -- 2 botones inferiores: Temporizador (izq) + Favorito (der) --
    auto botCY = BOT_Y + BOT_H * 0.5f;

    // Temporizador (luna + tiempo restante)
    {
        bool on = (sleepRemainMin > 0);
        u32 fill = on ? col.btnOnFill : col.btnFill;
        u32 cc   = drawBotBg(BOT_TIMER_X, on, false, col);
        if (on) {
            char mins[16];
            int remaining = sleepRemainMin;
            if (remaining > 999) remaining = 999;
            snprintf(mins, sizeof(mins), "%dm", remaining);
            C2D_Text t; C2D_TextBufClear(buf);
            C2D_TextParse(&t, buf, mins); C2D_TextOptimize(&t);
            float tw, th; C2D_TextGetDimensions(&t, 0.40f, 0.40f, &tw, &th);
            float grp = 16.f + tw;
            float gx  = BOT_TIMER_X + (BOT_W - grp) * 0.5f;
            icoMoon(gx + 6.f, botCY, 6.f, cc, fill);
            C2D_DrawText(&t, C2D_WithColor, uiSnapCoord(gx + 16.f),
                         uiSnapCoord(botCY - th*0.5f), 0.5f, 0.40f, 0.40f, cc);
        } else {
            // Solo la luna centrada (timer apagado)
            icoMoon(BOT_TIMER_X + BOT_W*0.5f, botCY, 6.f, cc, fill);
        }
    }

    // Letra (icono de tres lineas de texto; resaltado con la vista activa)
    {
        u32 fill   = lyricsOn ? col.btnOnFill   : col.btnFill;
        u32 border = lyricsOn ? col.btnOnBorder : col.btnBorder;
        uiDrawRoundRectBorder(BOT_LYR_X, BOT_Y, 0.4f, BOT_W, BOT_H, 5.f, fill, border, 1.f);
        u32 cc = lyricsOn ? col.accent : (col.dim & 0xCCFFFFFF);
        float cx = BOT_LYR_X + BOT_W * 0.5f;
        C2D_DrawRectSolid(cx - 8.f, botCY - 5.f, 0.5f, 16.f, 2.f, cc);
        C2D_DrawRectSolid(cx - 8.f, botCY - 1.f, 0.5f, 12.f, 2.f, cc);
        C2D_DrawRectSolid(cx - 8.f, botCY + 3.f, 0.5f, 16.f, 2.f, cc);
    }

    // Favorito (corazon centrado)
    {
        u32 fill   = liked ? col.btnOnFill   : col.btnFill;
        u32 border = liked ? col.btnOnBorder : col.btnBorder;
        uiDrawRoundRectBorder(BOT_FAV_X, BOT_Y, 0.4f, BOT_W, BOT_H, 5.f, fill, border, 1.f);
        u32 hcol = liked ? C2D_Color32(0xFF, 0x60, 0x80, 0xFF) : (col.dim & 0xCCFFFFFF);
        icoHeart(BOT_FAV_X + BOT_W*0.5f, botCY, 6.f, hcol);
    }
}
