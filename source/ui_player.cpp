#include "ui_player.h"
#include "ui_common.h"
#include <cmath>
#include <cstdio>

void playerUIUpdate(PlayerUIState& st, float dt) {
    const float speed = 6.0f;
    if (st.playlistPanel < st.playlistPanelTarget) {
        st.playlistPanel += speed * dt;
        if (st.playlistPanel > st.playlistPanelTarget)
            st.playlistPanel = st.playlistPanelTarget;
    } else if (st.playlistPanel > st.playlistPanelTarget) {
        st.playlistPanel -= speed * dt;
        if (st.playlistPanel < st.playlistPanelTarget)
            st.playlistPanel = st.playlistPanelTarget;
    }
}

static void drawProgressBar(float x, float y, float z, float w, float h,
                            float frac, u32 trackCol, u32 fillCol, u32 thumbCol,
                            bool dragging, float thumbR) {
    frac = uiClampf(frac, 0.0f, 1.0f);
    uiDrawRoundRect(x, y, z, w, h, h * 0.5f, trackCol, 0);
    if (frac > 0.001f)
        uiDrawRoundRect(x, y, z + 0.01f, w * frac, h, h * 0.5f, fillCol, 0);
    C2D_DrawCircleSolid(x + w * frac, y + h * 0.5f, z + 0.02f,
                        dragging ? thumbR + 2.0f : thumbR, thumbCol);
}

static void drawVisualizer(float x, float y, float z, float w, float h,
                           int nBars, const float* vals, u32 color) {
    if (nBars <= 0) return;
    float gap = 2.0f;
    float barW = (w - gap * (nBars - 1)) / (float)nBars;
    if (barW < 2.0f) barW = 2.0f;
    float maxH = h - 4.0f;
    for (int i = 0; i < nBars; ++i) {
        float v = uiClampf(vals[i], 0.0f, 1.0f);
        float bh = 4.0f + v * maxH;
        float bx = x + i * (barW + gap);
        float by = y + h - bh;
        uiDrawRoundRect(bx, by, z, barW, bh, 1.5f, color, 0);
    }
}

static void drawStatusBadge(C2D_TextBuf buf, float x, float y, const char* label,
                            u32 bg, u32 fg) {
    C2D_Text tx;
    C2D_TextBufClear(buf);
    C2D_TextParse(&tx, buf, label);
    C2D_TextOptimize(&tx);
    float tw = 0, th = 0;
    C2D_TextGetDimensions(&tx, 0.38f, 0.38f, &tw, &th);
    float pad = 6.0f;
    uiDrawRoundRect(x, y, 0.55f, tw + pad * 2.0f, th + pad, 4.0f, bg, 0);
    C2D_DrawText(&tx, C2D_WithColor, x + pad, y + 2.0f, 0.5f, 0.38f, 0.38f, fg);
}

void playerUIDrawTop(C2D_TextBuf buf, const Theme& theme,
                     const PlayerUIState& st, float clock,
                     const LoadedImage& cover, bool coverOk,
                     const Track* track, bool playing,
                     float barVals[PlayerUILayout::VIZ_BARS],
                     bool shuffleOn, Playlist::Repeat repeatMode,
                     float trackPos, float trackLen, bool draggingBar, float dragFrac) {
    (void)st;
    (void)playing;
    Color cText  = theme.getColor("color.text",      Color(240, 240, 240));
    Color cDim   = theme.getColor("color.text_dim",  Color(140, 140, 150));
    Color cAccent= theme.getColor("color.accent",    Color(90, 200, 170));
    Color cBar   = theme.getColor("color.progress",  Color(90, 200, 170));
    u32 panelBg  = 0xFF222230;

    const float coverX = (PlayerUILayout::COVER_ZONE_W - PlayerUILayout::COVER_SIZE) * 0.5f;
    const float coverY = (PlayerUILayout::TOP_H - PlayerUILayout::COVER_SIZE) * 0.5f;

    if (coverOk)
        uiDrawImageAspect(cover, coverX, coverY, 0.3f, PlayerUILayout::COVER_SIZE);
    else
        uiDrawCoverPlaceholder(coverX, coverY, 0.3f, PlayerUILayout::COVER_SIZE,
                               panelBg, cAccent.abgr());

    const float rightX = PlayerUILayout::COVER_ZONE_W + 8.0f;
    const float rightW = PlayerUILayout::TOP_W - rightX - 8.0f;
    const float vizY = 14.0f;
    const float vizH = 72.0f;

    drawVisualizer(rightX, vizY, 0.4f, rightW, vizH,
                   PlayerUILayout::VIZ_BARS, barVals, cAccent.abgr());

    float textY = vizY + vizH + 10.0f;
    if (track) {
        // Titulo: marquee acotado al area de texto
        uiTopScissor(rightX, textY, rightW, 20.0f);
        uiDrawMarquee(buf, track->title, rightX, textY, rightW, 0.58f,
                      cText.abgr(), clock);
        uiClearScissor();
        textY += 20.0f;

        // Artista: etiqueta estatica + valor con marquee
        {
            const char* label = "Artista: ";
            C2D_Text lTx;
            float lW = 0.0f, lH = 0.0f;
            uiParseText(&lTx, buf, label);
            C2D_TextGetDimensions(&lTx, 0.46f, 0.46f, &lW, &lH);
            C2D_DrawText(&lTx, C2D_WithColor, uiSnapCoord(rightX), uiSnapCoord(textY),
                         0.5f, 0.46f, 0.46f, cAccent.abgr());
            float valX = rightX + lW;
            float valW = rightW - lW;
            std::string val = track->artist.empty() ? "\xe2\x80\x94" : track->artist;
            uiTopScissor(valX, textY, valW, 16.0f);
            uiDrawMarquee(buf, val, valX, textY, valW, 0.46f, cAccent.abgr(), clock, 30.0f);
            uiClearScissor();
        }
        textY += 17.0f;

        // Album: etiqueta estatica + valor con marquee
        {
            const char* label = "Album: ";
            C2D_Text lTx;
            float lW = 0.0f, lH = 0.0f;
            uiParseText(&lTx, buf, label);
            C2D_TextGetDimensions(&lTx, 0.43f, 0.43f, &lW, &lH);
            C2D_DrawText(&lTx, C2D_WithColor, uiSnapCoord(rightX), uiSnapCoord(textY),
                         0.5f, 0.43f, 0.43f, cDim.abgr());
            float valX = rightX + lW;
            float valW = rightW - lW;
            std::string val = track->album.empty() ? "\xe2\x80\x94" : track->album;
            uiTopScissor(valX, textY, valW, 16.0f);
            uiDrawMarquee(buf, val, valX, textY, valW, 0.43f, cDim.abgr(), clock, 30.0f);
            uiClearScissor();
        }
    } else {
        C2D_Text tx;
        C2D_TextBufClear(buf);
        C2D_TextParse(&tx, buf, "Sin cancion");
        C2D_TextOptimize(&tx);
        C2D_DrawText(&tx, C2D_WithColor, rightX, textY, 0.5f, 0.5f, 0.5f, cDim.abgr());
    }

    // Indicadores shuffle / loop (esquina superior derecha).
    float badgeX = PlayerUILayout::TOP_W - 8.0f;
    if (repeatMode != Playlist::Repeat::Off) {
        const char* lbl = (repeatMode == Playlist::Repeat::One) ? "LOOP 1" : "LOOP";
        C2D_Text tx;
        C2D_TextBufClear(buf);
        C2D_TextParse(&tx, buf, lbl);
        C2D_TextOptimize(&tx);
        float tw = 0, th = 0;
        C2D_TextGetDimensions(&tx, 0.38f, 0.38f, &tw, &th);
        badgeX -= tw + 16.0f;
        drawStatusBadge(buf, badgeX, 8.0f, lbl, cAccent.abgr(),
                        theme.getColor("color.bg_top", Color(20, 20, 28)).abgr());
        badgeX -= 6.0f;
    }
    if (shuffleOn) {
        C2D_Text tx;
        C2D_TextBufClear(buf);
        C2D_TextParse(&tx, buf, "SHUF");
        C2D_TextOptimize(&tx);
        float tw = 0, th = 0;
        C2D_TextGetDimensions(&tx, 0.38f, 0.38f, &tw, &th);
        badgeX -= tw + 16.0f;
        drawStatusBadge(buf, badgeX, 8.0f, "SHUF", cAccent.abgr(),
                        theme.getColor("color.bg_top", Color(20, 20, 28)).abgr());
    }

    // Barra de progreso inferior (ancho completo).
  if (trackLen <= 0.0f) trackLen = 1.0f;
    float showPos = draggingBar ? dragFrac * trackLen : trackPos;
    float frac = draggingBar ? dragFrac : uiClampf(trackPos / trackLen, 0.0f, 1.0f);

    char tCur[16], tTot[16];
    uiFormatTime(tCur, sizeof(tCur), showPos);
    uiFormatTime(tTot, sizeof(tTot), trackLen);

    const float pbY = 212.0f;
    const float pbX = 12.0f;
    const float pbW = PlayerUILayout::TOP_W - 24.0f;

    C2D_Text tx;
    C2D_TextBufClear(buf);
    C2D_TextParse(&tx, buf, tCur);
    C2D_TextOptimize(&tx);
    C2D_DrawText(&tx, C2D_WithColor, pbX, pbY - 16.0f, 0.5f, 0.42f, 0.42f, cDim.abgr());

    C2D_TextBufClear(buf);
    C2D_TextParse(&tx, buf, tTot);
    C2D_TextOptimize(&tx);
    float tw = 0, th = 0;
    C2D_TextGetDimensions(&tx, 0.42f, 0.42f, &tw, &th);
    C2D_DrawText(&tx, C2D_WithColor, pbX + pbW - tw, pbY - 16.0f,
                 0.5f, 0.42f, 0.42f, cDim.abgr());

    drawProgressBar(pbX, pbY, 0.5f, pbW, 5.0f, frac,
                    cDim.abgr(), cBar.abgr(), cAccent.abgr(), draggingBar, 5.0f);
}

static void drawControlButton(C2D_TextBuf buf, float x, float y, float w, float h,
                              const char* label, bool active, bool pressed,
                              u32 normalBg, u32 activeBg, u32 pressedBg,
                              u32 textCol) {
    u32 bg = pressed ? pressedBg : (active ? activeBg : normalBg);
    uiDrawRoundRect(x, y, 0.5f, w, h, 6.0f, bg, 0xFF4A4A58);
    C2D_Text tx;
    C2D_TextBufClear(buf);
    C2D_TextParse(&tx, buf, label);
    C2D_TextOptimize(&tx);
    float tw = 0, th = 0;
    C2D_TextGetDimensions(&tx, 0.42f, 0.42f, &tw, &th);
    C2D_DrawText(&tx, C2D_WithColor, x + (w - tw) * 0.5f, y + (h - th) * 0.5f - 1.0f,
                 0.5f, 0.42f, 0.42f, textCol);
}

void playerUIDrawBottom(C2D_TextBuf buf, const Theme& theme,
                        const PlayerUIState& st, float clock,
                        const PlaylistCatalog& catalog, int catalogSel,
                        const Playlist& pl, bool haveMusic,
                        bool playing, bool shuffleOn, Playlist::Repeat repeatMode,
                        float trackPos, float trackLen,
                        bool draggingBar, float dragFrac, int pressedBtn) {
    Color cText   = theme.getColor("color.text",      Color(240, 240, 240));
    Color cDim    = theme.getColor("color.text_dim",  Color(140, 140, 150));
    Color cAccent = theme.getColor("color.accent",    Color(90, 200, 170));
    Color cBar    = theme.getColor("color.progress",  Color(90, 200, 170));

    u32 normalBg  = 0xFF383848;
    u32 activeBg  = cAccent.abgr();
    u32 pressedBg = 0xFF2A6A58;
    u32 selBg     = 0xFF333348;
    u32 divider   = 0xFF404052;

    const float panelW = PlayerUILayout::PLAYLIST_COL_W * uiSmoothstep(st.playlistPanel);
    const float songX = 6.0f + panelW + (panelW > 1.0f ? 4.0f : 0.0f);
    const float songW = PlayerUILayout::BOT_W - songX - 6.0f;
    const float listY = 4.0f;

    // Separador vertical entre columnas.
    if (panelW > 2.0f)
        C2D_DrawRectSolid(panelW + 4.0f, listY, 0.35f, 1.0f,
                          PlayerUILayout::CONTENT_H - 8.0f, divider);

    // --- Columna playlists ---
    if (panelW > 2.0f) {
        int total = (int)catalog.size();

        for (int row = 0; row < PlayerUILayout::CATALOG_VISIBLE; ++row) {
            int idx = st.catalogScroll + row;
            if (idx >= total) break;
            const PlaylistEntry* pe = catalog.at((size_t)idx);
            if (!pe) break;

            float ly = listY + row * PlayerUILayout::LIST_LINE_H;
            bool sel = (idx == catalogSel);
            if (sel)
                uiDrawRoundRect(4.0f, ly - 1.0f, 0.38f, panelW - 6.0f,
                                PlayerUILayout::LIST_LINE_H - 2.0f, 4.0f, selBg, 0);

            float iconS = PlayerUILayout::LIST_LINE_H - 4.0f;
            float ix = 6.0f;
            float iy = ly + 1.0f;
            if (pe->hasIcon())
                uiDrawImageAspect(pe->icon, ix, iy, 0.4f, iconS);
            else
                uiDrawCoverPlaceholder(ix, iy, 0.4f, iconS, 0xFF2E2E3A, cAccent.abgr());

            float nameX = ix + iconS + 4.0f;
            float maxName = panelW - iconS - 14.0f;
            uiDrawTextEllipsis(buf, pe->folder, nameX, ly + 1.0f, maxName, 0.42f,
                               sel ? cAccent.abgr() : cText.abgr());

            char cnt[24];
            snprintf(cnt, sizeof(cnt), "%d", pe->trackCount);
            C2D_Text cntTx;
            C2D_TextBufClear(buf);
            C2D_TextParse(&cntTx, buf, cnt);
            C2D_TextOptimize(&cntTx);
            C2D_DrawText(&cntTx, C2D_WithColor, nameX, ly + 10.0f, 0.5f, 0.35f, 0.35f,
                         cDim.abgr());
        }
    }

    // --- Columna canciones ---
    {
        int total = (int)pl.size();
        int cur = haveMusic ? (int)pl.currentOrderIndex() : -1;

        for (int row = 0; row < PlayerUILayout::SONG_VISIBLE; ++row) {
            int idx = st.songScroll + row;
            if (idx >= total) break;
            const Track* t = pl.trackAtOrder((size_t)idx);
            if (!t) break;

            float ly = listY + row * PlayerUILayout::LIST_LINE_H;
            bool isCur = (idx == cur);
            if (isCur)
                uiDrawRoundRect(songX, ly - 1.0f, 0.38f, songW,
                                PlayerUILayout::LIST_LINE_H - 2.0f, 4.0f, selBg, 0);

            float titleMax = songW - 52.0f;
            uiDrawTextEllipsis(buf, t->title, songX + 4.0f, ly + 2.0f, titleMax, 0.42f,
                              isCur ? cAccent.abgr() : cText.abgr());

            char dur[16];
            int durSec = t->durationSec;
            if (durSec <= 0 && isCur && trackLen > 0.0f)
                durSec = (int)trackLen;
            if (durSec > 0)
                uiFormatTime(dur, sizeof(dur), durSec);
            else
                snprintf(dur, sizeof(dur), "--:--");

            C2D_Text dtx;
            if (uiParseText(&dtx, buf, dur)) {
                float dw = 0.f, dh = 0.f;
                C2D_TextGetDimensions(&dtx, 0.38f, 0.38f, &dw, &dh);
                C2D_DrawText(&dtx, C2D_WithColor,
                             uiSnapCoord(songX + songW - dw - 4.0f), uiSnapCoord(ly + 3.0f),
                             0.5f, 0.38f, 0.38f, cDim.abgr());
            }
        }
    }

    // --- Barra inferior (controles) ---
    const float barAreaY = PlayerUILayout::BOT_H - PlayerUILayout::BAR_AREA_H;
    C2D_DrawRectSolid(0, barAreaY, 0.45f, PlayerUILayout::BOT_W,
                      PlayerUILayout::BAR_AREA_H, 0xFF1E1E28);

    if (trackLen <= 0.0f) trackLen = 1.0f;
    float showPos = draggingBar ? dragFrac * trackLen : trackPos;
    float frac = draggingBar ? dragFrac : uiClampf(trackPos / trackLen, 0.0f, 1.0f);

    const float pbX = 12.0f;
    const float pbW = PlayerUILayout::BOT_W - 24.0f;
    char tCur[16], tTot[16];
    uiFormatTime(tCur, sizeof(tCur), showPos);
    uiFormatTime(tTot, sizeof(tTot), trackLen);

    C2D_Text tx;
    C2D_TextBufClear(buf);
    C2D_TextParse(&tx, buf, tCur);
    C2D_TextOptimize(&tx);
    C2D_DrawText(&tx, C2D_WithColor, pbX, barAreaY + PlayerUILayout::PB_Y - 2.0f,
                 0.5f, 0.4f, 0.4f, cDim.abgr());

    C2D_TextBufClear(buf);
    C2D_TextParse(&tx, buf, tTot);
    C2D_TextOptimize(&tx);
    float tw = 0, th = 0;
    C2D_TextGetDimensions(&tx, 0.4f, 0.4f, &tw, &th);
    C2D_DrawText(&tx, C2D_WithColor, pbX + pbW - tw, barAreaY + PlayerUILayout::PB_Y - 2.0f,
                 0.5f, 0.4f, 0.4f, cDim.abgr());

    drawProgressBar(pbX, barAreaY + PlayerUILayout::PB_Y, 0.5f, pbW,
                    PlayerUILayout::PB_H, frac,
                    cDim.abgr(), cBar.abgr(), cAccent.abgr(), draggingBar, 6.0f);

    const int nBtns = 5;
    const float margin = 10.0f;
    const float gap = 6.0f;
    const float totalW = PlayerUILayout::BOT_W - margin * 2.0f;
    const float btnW = (totalW - gap * (nBtns - 1)) / (float)nBtns;
    const float btnY = barAreaY + PlayerUILayout::BTN_Y;

    const char* labels[5] = { "|<", playing ? "||" : ">", ">|", "S", "R" };
    bool active[5] = { false, false, false, shuffleOn,
                       repeatMode != Playlist::Repeat::Off };

    for (int i = 0; i < nBtns; ++i) {
        float bx = margin + i * (btnW + gap);
        drawControlButton(buf, bx, btnY, btnW, PlayerUILayout::BTN_H,
                          labels[i], active[i], pressedBtn == i,
                          normalBg, activeBg, pressedBg, cText.abgr());
    }
}

void playerUIComputeHitAreas(const PlayerUIState& st, PlayerUIHitAreas& out) {
    out.playlistColW = PlayerUILayout::PLAYLIST_COL_W * uiSmoothstep(st.playlistPanel);
    out.songColX = 6.0f + out.playlistColW + (out.playlistColW > 1.0f ? 4.0f : 0.0f);
    out.songColW = PlayerUILayout::BOT_W - out.songColX - 6.0f;
    out.listY = 4.0f;

    out.barAreaY = PlayerUILayout::BOT_H - PlayerUILayout::BAR_AREA_H;
    out.barX = 12.0f;
    out.barW = PlayerUILayout::BOT_W - 24.0f;
    out.barY = out.barAreaY + PlayerUILayout::PB_Y - PlayerUILayout::PB_HIT * 0.5f;
    out.barHitH = PlayerUILayout::PB_HIT;

    const int nBtns = 5;
    const float margin = 10.0f;
    const float gap = 6.0f;
    const float totalW = PlayerUILayout::BOT_W - margin * 2.0f;
    out.btnW = (totalW - gap * (nBtns - 1)) / (float)nBtns;
    out.btnH = PlayerUILayout::BTN_H;
    out.btnY = out.barAreaY + PlayerUILayout::BTN_Y;
    for (int i = 0; i < nBtns; ++i)
        out.btnX[i] = margin + i * (out.btnW + gap);
}
