#pragma once
#include <3ds.h>
#include <citro2d.h>
#include <vector>
#include "playlist.h"
#include "playlist_catalog.h"
#include "image_loader.h"

// -----------------------------------------------------------------------
// ui_tab_playlists — Pestaña "Playlists" (pantalla inferior, y=24..240).
//
// Tiene dos sub-vistas que se alternan:
//
//   Sub-vista A — Lista de canciones del playlist visible (viewPl):
//     Header: [···] nombre_playlist [🔍] [>|]
//     Lista de tracks con scroll (touch + D-pad ↑↓).
//     Track activo resaltado. Tocar una cancion la reproduce.
//
//   Sub-vista B — Catalogo de todos los playlists:
//     Lista de entradas de PlaylistCatalog con scroll.
//     Tocar una entrada carga ese playlist en sub-vista A.
//
// uiTabPlaylistsUpdate() procesa input y devuelve TabPlaylistsResult.
// uiTabPlaylistsDraw()   dibuja la sub-vista activa.
// Ambas se llaman desde main.cpp en cada frame cuando la pestaña esta activa.
// -----------------------------------------------------------------------

// Estado interno de la pestaña.
struct TabPlaylistsState {
    int   subView       = 0;     // 0=lista canciones, 1=catalogo playlists

    // Sub-vista A (lista de canciones)
    float songScrollF   = 0.f;
    float songScrollV   = 0.f;
    int   songCursor    = 0;     // fila resaltada con D-pad

    // Sub-vista B (catalogo)
    float catScrollF    = 0.f;
    float catScrollV    = 0.f;
    int   catCursor     = 0;

    // Busqueda (modal superpuesto en sub-vista A)
    bool  searchOpen    = false;
    std::string searchQuery;
    std::vector<int> searchResults;  // indices de orden en viewPl que coinciden
    float searchScrollF = 0.f;
    int   searchCursor  = 0;

    // Orden de la lista (boton del header, lo aplica main)
    int   sortMode      = 0;     // 0=original 1=titulo 2=artista 3=duracion

    // Menu contextual de cancion (long-press sobre una fila)
    //   0=cerrado · 1=opciones · 2=elegir playlist destino · 3=confirmar borrado
    int   menuOpen      = 0;
    int   menuSongIdx   = -1;    // indice de orden en viewPl de la cancion
    int   menuCursor    = 0;     // opcion activa del modal de opciones
    bool  menuIsMove    = false; // el picker es para mover (true) o copiar
    float menuPlScroll  = 0.f;   // scroll del picker de playlists
    int   menuPlCursor  = 0;     // cursor del picker (indice en la lista elegible)

    // Touch
    bool  touchMoved    = false;
    float touchStartY   = 0.f;
    float touchLastY    = 0.f;
    float touchVelocity = 0.f;
    int   touchStartRow = -1;    // fila tocada al inicio del gesto
    int   touchHoldFrames = 0;   // frames manteniendo el toque (long-press)
    enum class TouchZone { None, SongList, SongSB, CatList, CatSB,
                           BtnBack, BtnSearch, BtnJump } touchZone = TouchZone::None;

    // Auto-repeat del D-pad: al mantener arriba/abajo, repite tras una pausa.
    int   dpadRepeatTimer = 0;   // frames manteniendo la misma direccion
    u32   dpadLastHeld    = 0;
};

// Colores del tema para esta pestaña.
struct PlaylistsColors {
    u32 bg;
    u32 panel;     // fondo header y fondo busqueda
    u32 sep;
    u32 text;
    u32 dim;
    u32 accent;
    u32 rowActive; // fondo fila cancion actual
    u32 rowCursor; // borde fila cursor D-pad
};

// Acciones solicitadas al main.
struct TabPlaylistsResult {
    bool     openCatalogEntry = false; // abrir playlist del catalogo
    int      catalogIdx       = -1;    // indice de catalog.at() a abrir
    bool     playSong         = false; // reproducir cancion de viewPl
    int      songOrderIdx     = -1;    // indice de orden en viewPl
    bool     jumpToCurrent    = false; // centrar en la cancion actual
    bool     openSearch       = false; // abrir teclado de sistema
    bool     toggleLikeSong   = false; // Y en lista → favorito de la cancion
    int      likeSongIdx      = -1;    // indice de orden en viewPl
    // Cola de reproduccion
    bool     queueSong        = false; // X en lista → reproducir a continuacion
    int      queueSongIdx     = -1;    // indice de orden en viewPl
    // Ordenacion
    bool     cycleSort        = false; // boton de orden → main aplica st.sortMode
    // Operaciones de archivo (menu contextual de cancion)
    bool     copySong         = false; // copiar fileOpSongIdx → fileOpDestIdx
    bool     moveSong         = false; // mover fileOpSongIdx → fileOpDestIdx
    bool     deleteSong       = false; // eliminar fileOpSongIdx de la SD
    int      fileOpSongIdx    = -1;    // indice de orden en viewPl
    int      fileOpDestIdx    = -1;    // indice de catalogo destino (copy/move)
    // Gestion de playlists
    bool     renamePlaylist   = false; // X en catalogo → teclado → rename
    int      renamePlIdx      = -1;
};

// Procesa input. viewPlSize se usa para clamping de scroll.
//   st          — estado interno.
//   kDown       — teclas recien pulsadas.
//   touch       — posicion tactil.
//   tJustP/R/A  — gestion del toque.
//   viewPlSize  — numero de tracks en viewPl (para bounds check).
//   catSize     — numero de entradas en el catalogo.
//   curSongRow  — fila del track actual en viewPl (-1 si no esta).
TabPlaylistsResult uiTabPlaylistsUpdate(TabPlaylistsState&      st,
                                        u32                     kDown,
                                        u32                     kHeld,
                                        touchPosition           touch,
                                        bool                    tJustPressed,
                                        bool                    tJustReleased,
                                        bool                    tActive,
                                        int                     viewPlSize,
                                        const PlaylistCatalog&  catalog,
                                        int                     curSongRow);

// Dibuja la sub-vista activa.
//   buf           — TextBuf compartido.
//   st            — estado interno.
//   col           — colores.
//   viewPl        — playlist visible (sub-vista A).
//   catalog       — catalogo de playlists (sub-vista B).
//   curSongPath   — ruta de la cancion en reproduccion (para resaltar fila).
//   activePlIdx   — indice del playlist que reproduce (resaltado en catalogo).
//   likedCache    — vector<bool> por order-index indicando si esta en favoritos.
//   showFilename  — mostrar nombre de archivo en lugar de tag.
//   clockSec      — para marquee del nombre de cancion activo.
void uiTabPlaylistsDraw(C2D_TextBuf              buf,
                        const TabPlaylistsState& st,
                        const PlaylistsColors&   col,
                        const Playlist&          viewPl,
                        const PlaylistCatalog&   catalog,
                        const std::string&       curSongPath,
                        int                      activePlIdx,
                        const std::vector<bool>& likedCache,
                        bool                     showFilename,
                        float                    clockSec);
