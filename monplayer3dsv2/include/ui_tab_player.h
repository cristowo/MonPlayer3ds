#pragma once
#include <3ds.h>
#include <citro2d.h>
#include "playlist.h"

// -----------------------------------------------------------------------
// ui_tab_player — Pestaña "Actual" (pantalla inferior, y=24..240).
//
// Controles:
//   - Mini-header: nombre de playlist + posicion X/Y.
//   - 6 botones en 2 filas: [SHF][PREV][PLAY] / [STOP][NEXT][RPT]
//   - Seek bar interactiva (drag tactil).
//   - 2 botones inferiores: [Zzz Timer] (izq) / [♥ Favorito] (der)
//   - Botones fisicos: A = play/pausa, Y = favorito.
// -----------------------------------------------------------------------

struct TabPlayerState {
    bool  dragging        = false;   // true mientras se arrastra la seek bar
    float seekFrac        = 0.f;     // fraccion 0..1 durante el drag
    // El sleep timer ahora lo gestiona main.cpp (cuenta en cualquier pestaña
    // y con la tapa cerrada). Aqui ya no se guarda estado del timer.
};

struct PlayerColors {
    u32 bg;
    u32 panel;       // fondo mini-header
    u32 sep;         // linea separadora
    u32 text;        // texto normal
    u32 dim;         // texto secundario
    u32 accent;      // boton activo / texto activo
    u32 bar;         // seek bar relleno
    u32 barTrack;    // seek bar fondo
    u32 btnFill;     // boton inactivo relleno
    u32 btnBorder;   // boton inactivo borde
    u32 btnOnFill;   // boton activo relleno
    u32 btnOnBorder; // boton activo borde
};

struct TabPlayerResult {
    bool togglePause     = false;
    bool stop            = false;
    bool prevTrack       = false;
    bool nextTrack       = false;
    bool toggleShuffle   = false;
    bool cycleRepeat     = false;
    bool toggleLike      = false;
    bool cycleSleepTimer = false;   // usuario toco el boton del timer (main cicla)
    bool toggleLyrics    = false;   // boton [letra]: alternar la vista de letras
    bool seekDone        = false;
    float seekFrac       = 0.f;
};

TabPlayerResult uiTabPlayerUpdate(TabPlayerState&   st,
                                  u32               kDown,
                                  touchPosition     touch,
                                  bool              tJustPressed,
                                  bool              tJustReleased,
                                  bool              tActive);

// sleepRemainMin: minutos restantes del timer (0 = apagado), para el boton Zzz.
// lyricsOn: la vista de letras esta activa (resalta el boton [letra]).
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
                     bool                 lyricsOn);
