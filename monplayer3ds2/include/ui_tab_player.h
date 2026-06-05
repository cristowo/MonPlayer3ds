#pragma once
#include <3ds.h>
#include <citro2d.h>
#include "playlist.h"

// -----------------------------------------------------------------------
// ui_tab_player — Pestaña "Actual" (pantalla inferior, y=24..240).
//
// Muestra los controles de reproduccion:
//   - Mini-header: nombre de playlist + posicion X/Y.
//   - 6 botones en 2 filas: [SHF][PREV][PLAY] / [STOP][NEXT][RPT]
//   - Seek bar interactiva (drag tactil).
//   - 2 botones inferiores: [← Salir] y [♥ Favorito].
//
// uiTabPlayerUpdate() procesa el input y devuelve un TabPlayerResult.
// uiTabPlayerDraw()   dibuja el estado actual.
// Ambas se llaman desde main.cpp en cada frame.
// -----------------------------------------------------------------------

// Estado interno de la pestaña (scrolling de seek, drag, etc.).
struct TabPlayerState {
    bool  dragging  = false;   // true mientras se arrastra la seek bar
    float seekFrac  = 0.f;     // fraccion 0..1 durante el drag
};

// Colores del tema para esta pestaña.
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

// Acciones solicitadas en un frame. main.cpp las ejecuta tras recibir el resultado.
struct TabPlayerResult {
    bool togglePause   = false;
    bool stop          = false;   // detiene audio y limpia la cancion actual
    bool prevTrack     = false;
    bool nextTrack     = false;
    bool toggleShuffle = false;
    bool cycleRepeat   = false;
    bool toggleLike    = false;   // toggle favorito de la cancion actual
    bool exitApp       = false;   // volver al selector de playlists
    bool seekDone      = false;   // usuario soltó la seek bar
    float seekFrac     = 0.f;     // fraccion del seek al soltar (valida si seekDone)
};

// Procesa input de la pestaña y actualiza su estado interno.
// Devuelve las acciones a ejecutar.
//   st      — estado interno (drag, etc.), modificado in-place.
//   kDown   — botones recien presionados (hidKeysDown).
//   touch   — posicion tactil del frame.
//   tJustP  — toque recien iniciado este frame.
//   tJustR  — toque recien soltado este frame.
//   tActive — hay un toque activo (con tolerancia a microcortes).
// tRaw: true solo cuando el hardware reporta toque real (no frames de gracia).
// Usar para no procesar posiciones 0,0 de los frames de gracia al soltar.
TabPlayerResult uiTabPlayerUpdate(TabPlayerState&   st,
                                  u32               kDown,
                                  touchPosition     touch,
                                  bool              tJustPressed,
                                  bool              tJustReleased,
                                  bool              tActive);

// Dibuja la pestaña.
//   buf       — TextBuf compartido.
//   st        — estado interno (para mostrar seek en drag).
//   col       — colores del tema.
//   plName    — nombre del playlist activo ("" si ninguno).
//   posIdx    — posicion actual en el playlist (1-based).
//   total     — total de canciones en el playlist.
//   playing   — true si el audio esta sonando (no pausado).
//   shuffle   — true si shuffle esta activo.
//   repeat    — 0=Off 1=All 2=One.
//   trackPos  — segundos transcurridos.
//   trackLen  — duracion total en segundos.
//   liked     — true si la cancion actual esta en favoritos.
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
                     bool                 liked);
