#include "ui_top.h"
#include "ui_common.h"   // uiDrawTextEllipsis, uiDrawMarquee, uiDrawRoundRect,
                         // uiDrawRoundRectBorder, uiDrawCoverPlaceholder,
                         // uiSnapCoord, uiFormatTime, uiDrawImageAspect
#include <cstdio>
#include <cstring>
#include <cmath>

// -----------------------------------------------------------------------
// Constantes de layout — pantalla superior 400x240
// -----------------------------------------------------------------------
static const float STATUS_H   = 14.f;   // barra de estado superior
static const float CONTENT_Y  = STATUS_H;
static const float CONTENT_H  = 240.f - STATUS_H;   // 226px

// Division izquierda/derecha del area de contenido
static const float LEFT_W     = 196.f;   // zona caratula
static const float RIGHT_X    = LEFT_W + 2.f;  // separador de 2px
static const float RIGHT_W    = 400.f - RIGHT_X;  // ~202px

// Caratula: el tamaño/radio/borde vienen del TopLayout (editor de tema).
// Solo la zona disponible es fija; la posicion se centra en el draw.

// Panel derecho: columna de texto + visualizador + barra de progreso
// Todo en x=[RIGHT_X+6 .. RIGHT_X+RIGHT_W-6]
static const float TX         = RIGHT_X + 6.f;
static const float TW         = RIGHT_W - 12.f;

// Posiciones verticales del panel derecho.
// El contenido se distribuye con gap uniforme de ~11px entre elementos.
// Margen superior e inferior: ~20px cada uno.
static const float Y_TITLE    = CONTENT_Y + 22.f;   // titulo de cancion
static const float Y_ARTIST   = CONTENT_Y + 52.f;   // artista
static const float Y_ALBUM    = CONTENT_Y + 74.f;   // album
static const float Y_FORMAT   = CONTENT_Y + 95.f;   // formato + kbps
static const float VIS_BOT    = CONTENT_Y + 152.f;  // parte inferior del visualizador
static const float VIS_H      = 40.f;               // altura maxima de barra
static const float Y_TIME     = CONTENT_Y + 163.f;  // tiempos de progreso
static const float Y_BAR      = Y_TIME + 12.f;      // barra de progreso (linea)
static const float BAR_H      = 4.f;

// Visualizador: 20 barras en el ancho del panel derecho
static const int   VIS_N      = TopVisualizer::N;
static const float VIS_GAP    = 2.f;
static const float VIS_BAR_W  = (TW - (VIS_N - 1) * VIS_GAP) / VIS_N;  // ~7.6px

// -----------------------------------------------------------------------
// Helpers locales
// -----------------------------------------------------------------------

// Rectangulo redondeado solido (wrapper de uiDrawRoundRect sin borde).
static void fillRR(float x, float y, float z,
                   float w, float h, float r, u32 col) {
    uiDrawRoundRect(x, y, z, w, h, r, col, col);
}

// Dibuja el corazon de favoritos en la esquina inferior derecha de la caratula.
// Mismas proporciones que el icono de favoritos de v1 (escala ~0.38).
static void drawHeart(float coverX, float coverY, float coverSz) {
    u32  hCol = C2D_Color32(0xCC, 0x50, 0x70, 0xFF);
    float hcx = coverX + coverSz - 12.f;
    float hcy = coverY + coverSz - 12.f;
    // Fondo oscuro para contraste sobre cualquier caratula
    C2D_DrawCircleSolid(hcx, hcy, 0.59f, 10.f, C2D_Color32(0, 0, 0, 160));
    float hx = hcx - 6.f, hy = hcy - 5.f;
    fillRR(hx,     hy, 0.60f, 7.f, 5.f, 3.f, hCol);
    fillRR(hx+6.f, hy, 0.60f, 7.f, 5.f, 3.f, hCol);
    C2D_DrawTriangle(hx-1.f, hy+3.f, hCol,
                     hx+13.f, hy+3.f, hCol,
                     hx+6.f,  hy+10.f, hCol, 0.61f);
}

// Icono de auriculares (14px de ancho, 12px de alto).
static void drawHeadphoneIcon(float x, float y, float z, u32 col) {
    C2D_DrawRectSolid(x+2.f, y,      z, 8.f,  2.f, col);  // arco superior
    C2D_DrawRectSolid(x,     y+1.f,  z, 2.f,  5.f, col);  // patilla izq
    C2D_DrawRectSolid(x+10.f,y+1.f,  z, 2.f,  5.f, col);  // patilla der
    C2D_DrawCircleSolid(x+2.f,  y+7.f, z, 3.f, col);      // almohadilla izq
    C2D_DrawCircleSolid(x+10.f, y+7.f, z, 3.f, col);      // almohadilla der
}

// Icono de luna creciente (disco tallado por otro disco del color de fondo).
static void drawMoonIcon(float cx, float cy, float z, float r, u32 col, u32 bg) {
    C2D_DrawCircleSolid(cx, cy, z, r, col);
    C2D_DrawCircleSolid(cx + r*0.45f, cy - r*0.35f, z+0.01f, r*0.85f, bg);
}

// Extrae el nombre de archivo sin extension de una ruta completa.
static std::string pathStem(const std::string& path) {
    size_t sl  = path.rfind('/');
    size_t dot = path.rfind('.');
    std::string fn = (sl != std::string::npos) ? path.substr(sl + 1) : path;
    if (dot != std::string::npos && dot > sl)
        fn = fn.substr(0, fn.size() - (path.size() - dot));
    return fn;
}

// -----------------------------------------------------------------------
// Barra de estado (y=0..14): auriculares + sleep timer (izq), fecha/hora
// (centro), bateria (der). Compartida por la vista normal y la de letras.
// -----------------------------------------------------------------------
static void drawStatusBar(C2D_TextBuf buf, const TopStatus& status,
                          const TopColors& colors) {
    C2D_DrawRectSolid(0, 0, 0.2f, 400.f, STATUS_H - 1.f, colors.panel);
    C2D_DrawRectSolid(0, STATUS_H - 1.f, 0.2f, 400.f, 1.f, colors.sep);

    // Izquierda: icono auriculares (solo si conectados)
    float lx = 4.f;
    if (status.headphone) {
        u32 hpCol = colors.accent & 0xCCFFFFFF;
        drawHeadphoneIcon(lx, 1.f, 0.4f, hpCol);
        lx += 18.f;
    }

    // Izquierda: sleep timer activo → luna + minutos restantes
    if (status.sleepRemainMin > 0) {
        u32 mCol = colors.accent & 0xDDFFFFFF;
        drawMoonIcon(lx + 5.f, 6.f, 0.4f, 5.f, mCol, colors.panel);
        char st[12]; snprintf(st, sizeof(st), "%dm", status.sleepRemainMin);
        uiDrawTextEllipsis(buf, st, lx + 12.f, 2.f, 40.f, 0.36f, mCol, 0.4f);
    }

    // Centro: fecha + hora
    {
        char center[32];
        snprintf(center, sizeof(center), "%s   %s", status.dateStr, status.timeStr);
        C2D_Text tc; C2D_TextBufClear(buf);
        C2D_TextParse(&tc, buf, center); C2D_TextOptimize(&tc);
        float tw, th; C2D_TextGetDimensions(&tc, 0.40f, 0.40f, &tw, &th);
        C2D_DrawText(&tc, C2D_WithColor,
                     uiSnapCoord((400.f - tw) * 0.5f), 2.f, 0.4f,
                     0.40f, 0.40f, colors.text);
    }

    // Derecha: porcentaje + icono bateria (dibujado de der a izq)
    {
        float rx = 396.f;
        char pctStr[8]; snprintf(pctStr, sizeof(pctStr), "%d%%", (int)status.battLevel);
        C2D_Text tbp; C2D_TextBufClear(buf);
        C2D_TextParse(&tbp, buf, pctStr); C2D_TextOptimize(&tbp);
        float bpw, bph; C2D_TextGetDimensions(&tbp, 0.38f, 0.38f, &bpw, &bph);
        C2D_DrawText(&tbp, C2D_WithColor, rx - bpw, 2.f, 0.4f,
                     0.38f, 0.38f, colors.dim);
        rx -= bpw + 3.f;

        // Barra de bateria simplificada (14x8px)
        float bx = rx - 15.f;
        float by = 3.f;
        fillRR(bx, by, 0.4f, 13.f, 8.f, 2.f, colors.dim & 0x66FFFFFF);
        float fill = (status.battLevel / 100.f) * 11.f;
        u32 fillCol = status.battCharging ? C2D_Color32(0x50, 0xFF, 0x80, 0xFF)
                     : (status.battLevel < 20 ? C2D_Color32(0xFF, 0x50, 0x50, 0xFF)
                                              : colors.accent);
        if (fill > 0.5f)
            fillRR(bx + 1.f, by + 1.f, 0.41f, fill, 6.f, 1.f, fillCol);
        C2D_DrawRectSolid(bx + 13.f, by + 2.f, 0.41f, 2.f, 4.f, colors.dim & 0x66FFFFFF);
    }
}

// -----------------------------------------------------------------------
// uiTopDraw — dibuja la pantalla superior completa
// Llamado desde main.cpp cada frame entre SceneBegin(top) y SceneBegin(bot).
// -----------------------------------------------------------------------
void uiTopDraw(C2D_TextBuf        buf,
               const TopStatus&   status,
               const TopColors&   colors,
               const TopLayout&   layout,
               const LoadedImage& cover,
               const Track*       cur,
               float              trackPos,
               float              trackLen,
               const TopVisualizer& vis,
               bool               showFn,
               bool               liked,
               float              clockSec) {

    // Caratula: tamaño/posicion dinamicos desde el layout (editor de tema).
    float coverSize = layout.coverSize;
    if (coverSize < 32.f)  coverSize = 32.f;
    if (coverSize > 192.f) coverSize = 192.f;   // cabe en la zona izquierda
    const float COVER_SIZE = coverSize;
    const float COVER_X    = (LEFT_W - COVER_SIZE) * 0.5f;
    const float COVER_Y    = CONTENT_Y + (CONTENT_H - COVER_SIZE) * 0.5f;
    const float COVER_R    = layout.coverRadius;

    // ---- Fondo ----
    C2D_DrawRectSolid(0, 0, 0.1f, 400.f, 240.f, colors.bg);

    drawStatusBar(buf, status, colors);

    // ================================================================
    // SEPARADOR VERTICAL izq/der (z bajo, se redibuja despues de las mascaras)
    // ================================================================
    C2D_DrawRectSolid(LEFT_W, CONTENT_Y, 0.3f, 2.f, CONTENT_H, colors.sep);

    // ================================================================
    // SECCION DERECHA — informacion de cancion (z=0.5, debajo de mascaras)
    // ================================================================
    if (cur) {
        // Titulo (z=0.5 — las mascaras de la seccion siguiente lo recortaran)
        {
            std::string title = showFn ? pathStem(cur->path) : cur->title;
            uiDrawMarquee(buf, title, TX, Y_TITLE, TW, 0.50f, colors.text, clockSec);
        }

        if (!showFn) {
            // Artista
            std::string artist = cur->artist.empty() ? "\xe2\x80\x94" : cur->artist;
            uiDrawMarquee(buf, artist, TX, Y_ARTIST, TW, 0.46f, colors.accent, clockSec);

            // Album
            std::string album = cur->album.empty() ? "\xe2\x80\x94" : cur->album;
            uiDrawTextEllipsis(buf, album, TX, Y_ALBUM, TW, 0.43f, colors.dim);
        }

        // Formato y bitrate
        {
            const char* fmt = "";
            size_t dot = cur->path.rfind('.');
            if (dot != std::string::npos) {
                std::string ext = cur->path.substr(dot + 1);
                for (auto& c : ext) c = (char)tolower((unsigned char)c);
                if      (ext == "mp3")  fmt = "MP3";
                else if (ext == "ogg")  fmt = "OGG";
                else if (ext == "opus") fmt = "OPUS";
                else if (ext == "flac") fmt = "FLAC";
                else if (ext == "wav")  fmt = "WAV";
            }
            uiDrawTextEllipsis(buf, fmt, TX, Y_FORMAT, TW, 0.36f,
                               colors.dim & 0xAAFFFFFF);
        }
    } else {
        // Sin cancion: texto placeholder centrado en el area derecha
        uiDrawTextEllipsis(buf, "Sin musica",
                           TX, CONTENT_Y + CONTENT_H * 0.4f, TW,
                           0.50f, colors.dim);
    }

    // ---- Mascaras de overflow (z=0.55) ----
    // Izquierda: cubre el marquee que se desplace hacia la zona de la caratula.
    // La caratula se dibuja despues en z=0.58, quedando encima de esta mascara.
    C2D_DrawRectSolid(0,       CONTENT_Y, 0.55f, TX,             CONTENT_H, colors.bg);
    // Derecha: cubre texto que desborde a la derecha del panel.
    C2D_DrawRectSolid(TX + TW, CONTENT_Y, 0.55f, 400.f - TX - TW, CONTENT_H, colors.bg);
    // Re-dibujar separador encima de las mascaras
    C2D_DrawRectSolid(LEFT_W, CONTENT_Y, 0.56f, 2.f, CONTENT_H, colors.sep);

    // ================================================================
    // SECCION IZQUIERDA — caratula (z=0.58, ENCIMA de las mascaras)
    // Debe dibujarse despues de las mascaras para no quedar tapada por ellas.
    // ================================================================
    if (cover.ok) {
        uiDrawGridTile(cover, COVER_X, COVER_Y, 0.58f,
                       COVER_SIZE, COVER_R,
                       colors.panel, layout.coverPad, layout.coverOutline,
                       layout.coverFillCol, layout.coverOutlineCol);
    } else {
        uiDrawCoverPlaceholder(COVER_X, COVER_Y, 0.58f, COVER_SIZE,
                               colors.panel, colors.accent);
    }

    // Corazon de favorito sobre la caratula (z > caratula)
    if (liked) {
        drawHeart(COVER_X, COVER_Y, COVER_SIZE);
    }

    // ================================================================
    // VISUALIZADOR (20 barras, debajo del album)
    // ================================================================
    for (int i = 0; i < VIS_N; ++i) {
        float h   = 4.f + vis.val[i] * (VIS_H - 4.f);
        float bx  = TX + i * (VIS_BAR_W + VIS_GAP);
        float by  = VIS_BOT - h;
        // Track (fondo oscuro)
        C2D_DrawRectSolid(bx, VIS_BOT - VIS_H, 0.4f, VIS_BAR_W, VIS_H,
                          colors.sep & 0x88FFFFFF);
        // Barra activa
        C2D_DrawRectSolid(bx, by, 0.5f, VIS_BAR_W, h, colors.bar);
    }

    // ================================================================
    // BARRA DE PROGRESO (estatica — la interactiva esta en la pestana)
    // ================================================================
    if (cur) {
        float frac = (trackLen > 0.f) ? (trackPos / trackLen) : 0.f;
        if (frac < 0.f) frac = 0.f;
        if (frac > 1.f) frac = 1.f;

        char tl[12], tr[12];
        uiFormatTime(tl, sizeof(tl), (double)trackPos);
        uiFormatTime(tr, sizeof(tr), (double)trackLen);

        // Tiempo izquierdo
        uiDrawTextEllipsis(buf, tl, TX, Y_TIME, TW * 0.45f,
                           0.38f, colors.dim, 0.6f);

        // Tiempo derecho (alineado a la derecha)
        C2D_Text tx2; C2D_TextBufClear(buf);
        if (uiParseText(&tx2, buf, tr)) {
            float tw2, th2; C2D_TextGetDimensions(&tx2, 0.38f, 0.38f, &tw2, &th2);
            C2D_DrawText(&tx2, C2D_WithColor,
                         uiSnapCoord(TX + TW - tw2), uiSnapCoord(Y_TIME),
                         0.6f, 0.38f, 0.38f, colors.dim);
        }

        // Track (riel)
        fillRR(TX, Y_BAR, 0.61f, TW, BAR_H, 2.f, colors.sep);
        // Relleno
        if (frac > 0.01f)
            fillRR(TX, Y_BAR, 0.62f, TW * frac, BAR_H, 2.f, colors.bar);
    }
}

// -----------------------------------------------------------------------
// uiTopDrawLyrics — vista de letras (boton [letra] de la pestaña Actual).
//   - status bar normal arriba
//   - portada pequeña arriba a la DERECHA, titulo/artista a su izquierda
//   - 3 lineas de letra centradas: pasada (tenue) / actual / siguiente (tenue)
//   - barra de progreso abajo
// -----------------------------------------------------------------------
void uiTopDrawLyrics(C2D_TextBuf        buf,
                     const TopStatus&   status,
                     const TopColors&   colors,
                     const LoadedImage& cover,
                     const Track*       cur,
                     float              trackPos,
                     float              trackLen,
                     bool               showFn,
                     const char*        prevLine,
                     const char*        curLine,
                     const char*        nextLine,
                     bool               noLyrics) {
    C2D_DrawRectSolid(0, 0, 0.1f, 400.f, 240.f, colors.bg);
    drawStatusBar(buf, status, colors);

    // ---- Cabecera: portada pequeña a la derecha + titulo a su izquierda ----
    const float HDR_Y = STATUS_H + 6.f;          // y=20
    const float COV_S = 44.f;
    const float COV_X = 400.f - COV_S - 10.f;    // x=346
    if (cover.ok)
        uiDrawGridTile(cover, COV_X, HDR_Y, 0.58f, COV_S, 4.f,
                       colors.panel, 2.f, 1.f, 0xFF000000u, 0xFF4D4949u);
    else
        uiDrawCoverPlaceholder(COV_X, HDR_Y, 0.58f, COV_S,
                               colors.panel, colors.accent);

    if (cur) {
        std::string title = showFn ? pathStem(cur->path)
                            : (cur->title.empty() ? cur->filename : cur->title);
        uiDrawTextEllipsis(buf, title, 12.f, HDR_Y + 6.f, COV_X - 24.f,
                           0.50f, colors.text, 0.5f);
        if (!showFn && !cur->artist.empty())
            uiDrawTextEllipsis(buf, cur->artist, 12.f, HDR_Y + 26.f,
                               COV_X - 24.f, 0.42f, colors.accent, 0.5f);
    }

    // ---- Letra: 3 lineas centradas en la zona media ----
    // Las lineas muy largas se encogen para caber en pantalla.
    auto drawCenter = [&](const char* s, float y, float scale, u32 col) {
        if (!s || !*s) return;
        C2D_Text t; C2D_TextBufClear(buf);
        if (!uiParseText(&t, buf, s)) return;
        float tw, th;
        C2D_TextGetDimensions(&t, scale, scale, &tw, &th);
        if (tw > 384.f) {
            scale *= 384.f / tw;
            C2D_TextGetDimensions(&t, scale, scale, &tw, &th);
        }
        C2D_DrawText(&t, C2D_WithColor,
                     uiSnapCoord((400.f - tw) * 0.5f), uiSnapCoord(y),
                     0.5f, scale, scale, col);
    };

    if (noLyrics) {
        drawCenter("No hay letra para esta cancion", 116.f, 0.50f, colors.dim);
        drawCenter("(archivo .lrc con el mismo nombre que la cancion)",
                   140.f, 0.38f, colors.dim & 0x88FFFFFFu);
    } else {
        u32 dimLine = colors.text & 0x55FFFFFFu;
        drawCenter(prevLine, 102.f, 0.46f, dimLine);
        drawCenter(curLine,  128.f, 0.56f, colors.text);
        drawCenter(nextLine, 160.f, 0.46f, dimLine);
        // Antes de la primera linea con timestamp: puntos de espera.
        if (!curLine && !prevLine)
            drawCenter("...", 128.f, 0.56f, colors.dim);
    }

    // ---- Barra de progreso abajo ----
    {
        const float BAR_X = 50.f, BAR_W = 300.f;
        const float BAR_Y = 224.f, BAR_H = 4.f;
        char tcur[16], ttot[16];
        uiFormatTime(tcur, sizeof(tcur), (double)trackPos);
        uiFormatTime(ttot, sizeof(ttot), (double)trackLen);
        uiDrawTextEllipsis(buf, tcur, 10.f, BAR_Y - 4.f, 38.f,
                           0.36f, colors.dim, 0.5f);
        uiDrawTextEllipsis(buf, ttot, BAR_X + BAR_W + 6.f, BAR_Y - 4.f, 40.f,
                           0.36f, colors.dim, 0.5f);
        fillRR(BAR_X, BAR_Y, 0.4f, BAR_W, BAR_H, 2.f, colors.sep);
        float frac = (trackLen > 0.f) ? trackPos / trackLen : 0.f;
        if (frac < 0.f) frac = 0.f;
        if (frac > 1.f) frac = 1.f;
        if (frac > 0.01f)
            fillRR(BAR_X, BAR_Y, 0.45f, BAR_W * frac, BAR_H, 2.f, colors.bar);
    }
}
