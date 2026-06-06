#pragma once
#include <citro2d.h>
#include <string>
#include "theme.h"
#include "playlist.h"
#include "playlist_catalog.h"
#include "image_loader.h"
// Layout y dibujo del reproductor (tema visual por defecto).
// Sin asignaciones dinamicas en las rutas de dibujo.

struct PlayerUIState {
    // Animacion panel playlists (0 = oculto, 1 = visible).
    float playlistPanel = 1.0f;
    float playlistPanelTarget = 1.0f;

    int catalogScroll = 0;
    int songScroll = 0;

    // Boton tactil presionado (-1 ninguno) para estado "pressed".
    int pressedButton = -1;

    // Arrastre de listas (scroll vertical).
    bool draggingSongList = false;
    bool draggingCatalogList = false;
    float dragListStartY = 0.0f;
    int dragListStartScroll = 0;
};

struct PlayerUILayout {
    // Pantalla superior
    static constexpr float TOP_W = 400.0f;
    static constexpr float TOP_H = 240.0f;
    static constexpr float COVER_ZONE_W = 140.0f;   // ~35%
    static constexpr float COVER_SIZE = 108.0f;
    static constexpr int   VIZ_BARS = 24;

    // Pantalla inferior
    static constexpr float BOT_W = 320.0f;
    static constexpr float BOT_H = 240.0f;
    static constexpr float PLAYLIST_COL_W = 118.0f;
    static constexpr float BAR_AREA_H = 78.0f;
    static constexpr float CONTENT_H = BOT_H - BAR_AREA_H;
    static constexpr float LIST_LINE_H = 22.0f;
    static constexpr int   CATALOG_VISIBLE = 6;
    static constexpr int   SONG_VISIBLE = 6;

    static constexpr float BTN_Y = 38.0f;
    static constexpr float BTN_H = 34.0f;
    static constexpr float PB_Y = 10.0f;
    static constexpr float PB_H = 6.0f;
    static constexpr float PB_HIT = 18.0f;
};

// Actualiza animaciones (llamar una vez por frame).
void playerUIUpdate(PlayerUIState& st, float dt);

// Dibuja pantalla superior (now playing).
void playerUIDrawTop(C2D_TextBuf buf, const Theme& theme,
                     const PlayerUIState& st, float clock,
                     const LoadedImage& cover, bool coverOk,
                     const Track* track, bool playing,
                     float barVals[PlayerUILayout::VIZ_BARS],
                     bool shuffleOn, Playlist::Repeat repeatMode,
                     float trackPos, float trackLen, bool draggingBar, float dragFrac);

// Dibuja pantalla inferior (listas + barra de controles).
void playerUIDrawBottom(C2D_TextBuf buf, const Theme& theme,
                        const PlayerUIState& st, float clock,
                        const PlaylistCatalog& catalog, int catalogSel,
                        const Playlist& pl, bool haveMusic,
                        bool playing, bool shuffleOn, Playlist::Repeat repeatMode,
                        float trackPos, float trackLen,
                        bool draggingBar, float dragFrac, int pressedBtn);

// Geometria calculada para input (tras actualizar st.playlistPanel).
struct PlayerUIHitAreas {
    float playlistColW;
    float songColX;
    float songColW;
    float listY;
    float barAreaY;
    float barX, barY, barW, barHitH;
    float btnX[5], btnY, btnW, btnH;
};

void playerUIComputeHitAreas(const PlayerUIState& st, PlayerUIHitAreas& out);
