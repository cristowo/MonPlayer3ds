#include "ui_tab_playlists.h"
#include "ui_common.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cctype>

// -----------------------------------------------------------------------
// Layout — pestaña "Playlists" (y=24..240)
// -----------------------------------------------------------------------
static const float TAB_Y0   = 24.f;
static const float HDR_H    = 20.f;
static const float HDR_Y    = TAB_Y0;
static const float LIST_Y0  = HDR_Y + HDR_H + 1.f;   // y=45
static const float LIST_H   = 240.f - LIST_Y0 - 1.f;
static const float ROW_H    = 22.f;
static const int   ROW_VIS  = (int)(LIST_H / ROW_H);
static const float SB_W     = 5.f;
static const float SB_X     = 320.f - SB_W - 1.f;    // x=314

// Columna numero/icono play
static const float COL_NUM_W = 26.f;
// Columna duracion
static const float COL_DUR_W = 34.f;

// Header sub-vista A
static const float BTN_BACK_X = 4.f,  BTN_BACK_W = 22.f;
static const float BTN_JUMP_X = 274.f, BTN_JUMP_W = 20.f;
static const float BTN_SRCH_X = 248.f, BTN_SRCH_W = 22.f;
static const float BTN_SORT_X = 222.f, BTN_SORT_W = 22.f;

// Menu contextual de cancion (modal sobre sub-vista A)
static const float MENU_X        = 30.f;
static const float MENU_W        = 260.f;
static const float MENU_Y        = 46.f;
static const float MENU_TITLE_H  = 26.f;
static const float MENU_ROW_H    = 24.f;
static const int   MENU_PICK_VIS = 6;     // filas visibles del picker
static const int   LONGPRESS_FRAMES = 30; // ~0.5s manteniendo el toque

static const char* kMenuOptions[5] = {
    "Reproducir a continuacion",
    "Copiar a otro playlist",
    "Mover a otro playlist",
    "Eliminar de la SD",
    "Cancelar",
};

// Destinos validos para copiar/mover: solo carpetas reales (ni el playlist
// virtual de favoritos ni archivos M3U, que no son carpetas).
static void songMenuDests(const PlaylistCatalog& cat, std::vector<int>& out) {
    out.clear();
    for (int i = 0; i < (int)cat.size(); ++i) {
        const PlaylistEntry* pe = cat.at((size_t)i);
        if (pe && !pe->isFavorites && !pe->isM3U) out.push_back(i);
    }
}

// -----------------------------------------------------------------------
// Helpers
// -----------------------------------------------------------------------
static void fillRR(float x, float y, float z, float w, float h, float r, u32 col) {
    uiDrawRoundRect(x, y, z, w, h, r, col, col);
}

static void drawScrollbar(float x, float y, float z, float w, float h,
                           float scroll, int total, int visible,
                           u32 trackCol, u32 thumbCol) {
    if (total <= visible) return;
    C2D_DrawRectSolid(x, y, z, w, h, trackCol);
    float thumbH = fmaxf(14.f, h * visible / (float)total);
    float maxScr  = (float)(total - visible);
    float t       = (maxScr > 0.f) ? (scroll / maxScr) : 0.f;
    if (t < 0.f) t = 0.f;
    if (t > 1.f) t = 1.f;
    fillRR(x + 1.f, y + t * (h - thumbH), z + 0.01f, w - 2.f, thumbH, 2.f, thumbCol);
}

static std::string pathStem(const std::string& path) {
    size_t sl = path.rfind('/'), dot = path.rfind('.');
    std::string fn = (sl != std::string::npos) ? path.substr(sl + 1) : path;
    if (dot != std::string::npos && dot > sl)
        fn = fn.substr(0, fn.size() - (path.size() - dot));
    return fn;
}

// -----------------------------------------------------------------------
// uiTabPlaylistsUpdate
// -----------------------------------------------------------------------
TabPlaylistsResult uiTabPlaylistsUpdate(TabPlaylistsState&     st,
                                        u32                    kDown,
                                        u32                    kHeld,
                                        touchPosition          touch,
                                        bool                   tJustPressed,
                                        bool                   tJustReleased,
                                        bool                   tActive,
                                        int                    viewPlSize,
                                        const PlaylistCatalog& catalog,
                                        int                    curSongRow) {
    TabPlaylistsResult r{};
    int tx = (int)touch.px, ty = (int)touch.py;
    int catSize = (int)catalog.size();

    // Sub-vista A puede mostrar la lista completa o los resultados de la
    // busqueda. Estas referencias apuntan al estado activo en cada caso;
    // aOrderIdx mapea una fila visible a su indice de orden real en viewPl.
    bool   aInSearch = st.searchOpen;
    int    aSize     = aInSearch ? (int)st.searchResults.size() : viewPlSize;
    float& aScrollF  = aInSearch ? st.searchScrollF : st.songScrollF;
    int&   aCursor   = aInSearch ? st.searchCursor  : st.songCursor;
    auto aOrderIdx = [&](int idx) -> int {
        return aInSearch ? st.searchResults[(size_t)idx] : idx;
    };

    // ====================================================================
    // Menu contextual de cancion: modal que captura todo el input.
    // ====================================================================
    if (st.menuOpen != 0) {
        std::vector<int> dests;
        songMenuDests(catalog, dests);

        if (st.menuOpen == 1) {
            // --- Opciones: Cola / Copiar / Mover / Eliminar / Cancelar ---
            if (kDown & KEY_DUP)   { if (st.menuCursor > 0) st.menuCursor--; }
            if (kDown & KEY_DDOWN) { if (st.menuCursor < 4) st.menuCursor++; }
            int pick = -1;
            if (kDown & KEY_A) pick = st.menuCursor;
            if (kDown & KEY_B) st.menuOpen = 0;
            if (tJustPressed) {
                float rowsY0 = MENU_Y + MENU_TITLE_H;
                float rowsY1 = rowsY0 + 5.f * MENU_ROW_H;
                bool inX = tx >= (int)MENU_X && tx < (int)(MENU_X + MENU_W);
                if (inX && ty >= (int)rowsY0 && ty < (int)rowsY1)
                    pick = (int)(((float)ty - rowsY0) / MENU_ROW_H);
                else if (!inX || ty < (int)MENU_Y || ty >= (int)rowsY1)
                    st.menuOpen = 0;   // tocar fuera del modal lo cierra
            }
            switch (pick) {
            case 0:   // reproducir a continuacion
                r.queueSong = true; r.queueSongIdx = st.menuSongIdx;
                st.menuOpen = 0; break;
            case 1:   // copiar
                st.menuIsMove = false; st.menuOpen = 2;
                st.menuPlCursor = 0; st.menuPlScroll = 0.f; break;
            case 2:   // mover
                st.menuIsMove = true; st.menuOpen = 2;
                st.menuPlCursor = 0; st.menuPlScroll = 0.f; break;
            case 3:   // eliminar: pedir confirmacion
                st.menuOpen = 3; break;
            case 4:   // cancelar
                st.menuOpen = 0; break;
            }
        }
        else if (st.menuOpen == 2) {
            // --- Selector de playlist destino (copiar/mover) ---
            int n = (int)dests.size();
            if (n == 0) {
                st.menuOpen = 1;   // no hay carpetas destino
            } else {
                if (kDown & KEY_DUP) {
                    if (st.menuPlCursor > 0) st.menuPlCursor--;
                    if (st.menuPlCursor < (int)st.menuPlScroll)
                        st.menuPlScroll = (float)st.menuPlCursor;
                }
                if (kDown & KEY_DDOWN) {
                    if (st.menuPlCursor < n - 1) st.menuPlCursor++;
                    if (st.menuPlCursor >= (int)st.menuPlScroll + MENU_PICK_VIS)
                        st.menuPlScroll = (float)(st.menuPlCursor - MENU_PICK_VIS + 1);
                }
                int pick = -1;
                if (kDown & KEY_A) pick = st.menuPlCursor;
                if (kDown & KEY_B) st.menuOpen = 1;
                if (tJustPressed) {
                    float rowsY0 = MENU_Y + MENU_TITLE_H;
                    float rowsY1 = rowsY0 + (float)MENU_PICK_VIS * MENU_ROW_H;
                    bool inX = tx >= (int)MENU_X && tx < (int)(MENU_X + MENU_W);
                    if (inX && ty >= (int)rowsY0 && ty < (int)rowsY1) {
                        int idx = (int)st.menuPlScroll
                                + (int)(((float)ty - rowsY0) / MENU_ROW_H);
                        if (idx >= 0 && idx < n) pick = idx;
                    } else if (!inX || ty < (int)MENU_Y || ty >= (int)rowsY1) {
                        st.menuOpen = 1;   // fuera: volver a opciones
                    }
                }
                if (pick >= 0 && pick < n) {
                    if (st.menuIsMove) r.moveSong = true;
                    else               r.copySong = true;
                    r.fileOpSongIdx = st.menuSongIdx;
                    r.fileOpDestIdx = dests[(size_t)pick];
                    st.menuOpen = 0;
                }
            }
        }
        else if (st.menuOpen == 3) {
            // --- Confirmar eliminacion del archivo ---
            bool confirm = false;
            if (kDown & KEY_A) confirm = true;
            if (kDown & KEY_B) st.menuOpen = 1;
            if (tJustPressed) {
                float by = MENU_Y + MENU_TITLE_H + 34.f;   // fila de botones
                if (ty >= (int)by && ty < (int)(by + 26.f)) {
                    if (tx >= 44  && tx < 154)  confirm = true;       // [Eliminar]
                    else if (tx >= 166 && tx < 276) st.menuOpen = 1;  // [Cancelar]
                } else if (tx < (int)MENU_X || tx >= (int)(MENU_X + MENU_W) ||
                           ty < (int)MENU_Y || ty >= (int)(by + 34.f)) {
                    st.menuOpen = 1;
                }
            }
            if (confirm) {
                r.deleteSong = true;
                r.fileOpSongIdx = st.menuSongIdx;
                st.menuOpen = 0;
            }
        }
        return r;
    }

    // --- Auto-repeat del D-pad arriba/abajo ---
    // Tras mantener ~0.3s (18 frames), repite cada 4 frames (~15/seg).
    u32 navHeld = kHeld & (KEY_DUP | KEY_DDOWN);
    if (navHeld != 0 && navHeld == st.dpadLastHeld) st.dpadRepeatTimer++;
    else                                            st.dpadRepeatTimer = 0;
    st.dpadLastHeld = navHeld;
    bool navRep  = (st.dpadRepeatTimer > 18) && (st.dpadRepeatTimer % 4 == 0);
    bool navUp   = (kDown & KEY_DUP)   || ((kHeld & KEY_DUP)   && navRep);
    bool navDown = (kDown & KEY_DDOWN) || ((kHeld & KEY_DDOWN) && navRep);

    // --- Inercia (sub-vista A: lista completa o resultados de busqueda) ---
    {
        int mx = aSize - ROW_VIS; if (mx < 0) mx = 0;
        aScrollF += st.songScrollV;
        st.songScrollV *= 0.90f;
        if (fabsf(st.songScrollV) < 0.005f) st.songScrollV = 0.f;
        if (aScrollF < 0.f) { aScrollF = 0.f; st.songScrollV = 0.f; }
        if (aScrollF > (float)mx) { aScrollF = (float)mx; st.songScrollV = 0.f; }
    }
    {
        int mx = catSize - ROW_VIS; if (mx < 0) mx = 0;
        st.catScrollF += st.catScrollV;
        st.catScrollV *= 0.90f;
        if (fabsf(st.catScrollV) < 0.005f) st.catScrollV = 0.f;
        if (st.catScrollF < 0.f) { st.catScrollF = 0.f; st.catScrollV = 0.f; }
        if (st.catScrollF > (float)mx) { st.catScrollF = (float)mx; st.catScrollV = 0.f; }
    }

    // --- D-pad sub-vista A (lista completa o resultados de busqueda) ---
    if (st.subView == 0) {
        if (navUp) {
            if (aCursor > 0) aCursor--;
            if (aCursor < (int)aScrollF) aScrollF = (float)aCursor;
        }
        if (navDown) {
            if (aCursor < aSize - 1) aCursor++;
            if (aCursor >= (int)aScrollF + ROW_VIS)
                aScrollF = (float)(aCursor - ROW_VIS + 1);
        }
        if ((kDown & KEY_A) && aCursor >= 0 && aCursor < aSize) {
            r.playSong = true; r.songOrderIdx = aOrderIdx(aCursor);
        }
        // Y = marcar/desmarcar como favorito la cancion seleccionada
        if ((kDown & KEY_Y) && aCursor >= 0 && aCursor < aSize) {
            r.toggleLikeSong = true; r.likeSongIdx = aOrderIdx(aCursor);
        }
        // X = encolar la cancion seleccionada ("reproducir a continuacion")
        if ((kDown & KEY_X) && aCursor >= 0 && aCursor < aSize) {
            r.queueSong = true; r.queueSongIdx = aOrderIdx(aCursor);
        }
        // B: con busqueda activa la cierra; si no, vuelve al catalogo
        if (kDown & KEY_B) {
            if (aInSearch) st.searchOpen = false;
            else st.subView = 1;
        }
    }

    // --- D-pad sub-vista B (catalogo) ---
    // else-if: evita que el mismo KEY_B que cambio a sub-vista B (arriba) se
    // procese aqui de nuevo y la cierre en el mismo frame.
    else if (st.subView == 1) {
        if (navUp) {
            if (st.catCursor > 0) st.catCursor--;
            if (st.catCursor < (int)st.catScrollF) st.catScrollF = (float)st.catCursor;
        }
        if (navDown) {
            if (st.catCursor < catSize - 1) st.catCursor++;
            if (st.catCursor >= (int)st.catScrollF + ROW_VIS)
                st.catScrollF = (float)(st.catCursor - ROW_VIS + 1);
        }
        if ((kDown & KEY_A) && st.catCursor >= 0 && st.catCursor < catSize) {
            r.openCatalogEntry = true; r.catalogIdx = st.catCursor; st.subView = 0;
        }
        if (kDown & KEY_B) st.subView = 0;
        // X = renombrar playlist seleccionado (si no es favoritos)
        if ((kDown & KEY_X) && st.catCursor >= 0 && st.catCursor < catSize) {
            r.renamePlaylist = true; r.renamePlIdx = st.catCursor;
        }
    }

    // --- Touch inicio ---
    if (tJustPressed) {
        st.touchMoved      = false;
        st.touchStartY     = (float)ty;
        st.touchLastY      = (float)ty;
        st.touchVelocity   = 0.f;
        st.touchStartRow   = -1;
        st.touchHoldFrames = 0;
        st.touchZone       = TabPlaylistsState::TouchZone::None;

        if (st.subView == 0) {
            if (ty >= (int)HDR_Y && ty < (int)(HDR_Y + HDR_H)) {
                if (tx >= (int)BTN_BACK_X && tx < (int)(BTN_BACK_X + BTN_BACK_W)) {
                    // Con busqueda activa, [...] la cierra; si no, abre catalogo
                    if (st.searchOpen) st.searchOpen = false;
                    else st.subView = 1;
                } else if (tx >= (int)BTN_JUMP_X && tx < (int)(BTN_JUMP_X + BTN_JUMP_W)) {
                    st.searchOpen = false;   // saltar a la actual sale de la busqueda
                    r.jumpToCurrent = true;
                } else if (tx >= (int)BTN_SRCH_X && tx < (int)(BTN_SRCH_X + BTN_SRCH_W)) {
                    // Toggle: si hay busqueda activa la cierra; si no, teclado
                    if (st.searchOpen) st.searchOpen = false;
                    else r.openSearch = true;
                } else if (tx >= (int)BTN_SORT_X && tx < (int)(BTN_SORT_X + BTN_SORT_W)) {
                    r.cycleSort = true;   // main cicla st.sortMode y reordena
                }
            } else if (ty >= (int)LIST_Y0 && ty < (int)(LIST_Y0 + LIST_H)) {
                if (tx >= (int)SB_X) {
                    st.touchZone = TabPlaylistsState::TouchZone::SongSB;
                    int tot = aSize;
                    if (tot > ROW_VIS) {
                        float tmH = fmaxf(14.f, LIST_H * ROW_VIS / (float)tot);
                        float t2 = ((float)ty - LIST_Y0 - tmH * 0.5f) / (LIST_H - tmH);
                        if (t2 < 0.f) t2 = 0.f;
                        if (t2 > 1.f) t2 = 1.f;
                        aScrollF = t2 * (tot - ROW_VIS);
                    }
                } else {
                    st.touchZone = TabPlaylistsState::TouchZone::SongList;
                    int row = (int)((ty - LIST_Y0) / ROW_H);
                    if (row >= 0 && row < ROW_VIS) st.touchStartRow = row;
                }
            }
        } else {
            // Sub-vista B
            if (ty >= (int)LIST_Y0 && ty < (int)(LIST_Y0 + LIST_H)) {
                if (tx >= (int)SB_X) {
                    st.touchZone = TabPlaylistsState::TouchZone::CatSB;
                } else {
                    st.touchZone = TabPlaylistsState::TouchZone::CatList;
                    int row = (int)((ty - LIST_Y0) / ROW_H);
                    if (row >= 0 && row < ROW_VIS) st.touchStartRow = row;
                }
            }
        }
    }

    // --- Arrastre (solo con toque real) ---
    if (tActive && !tJustPressed) {
        bool hasTouch = (touch.px != 0 || touch.py != 0);
        if (hasTouch) {
            float dy = (float)ty - st.touchLastY;
            st.touchLastY = (float)ty;
            float dist = fabsf((float)ty - st.touchStartY);
            if (dist > 6.f) st.touchMoved = true;

            // Long-press sobre una fila de cancion: abre el menu contextual.
            if (!st.touchMoved &&
                st.touchZone == TabPlaylistsState::TouchZone::SongList &&
                st.touchStartRow >= 0 &&
                ++st.touchHoldFrames >= LONGPRESS_FRAMES) {
                int idx = (int)aScrollF + st.touchStartRow;
                if (idx >= 0 && idx < aSize) {
                    st.menuOpen    = 1;
                    st.menuCursor  = 0;
                    st.menuSongIdx = aOrderIdx(idx);
                    aCursor        = idx;
                }
                st.touchMoved      = true;   // anular el tap al soltar
                st.touchHoldFrames = 0;
            }

            if (st.touchMoved) {
                float delta = -dy / ROW_H;
                if (st.touchZone == TabPlaylistsState::TouchZone::SongList) {
                    int mx = aSize - ROW_VIS; if (mx < 0) mx = 0;
                    aScrollF += delta;
                    if (aScrollF < 0.f) aScrollF = 0.f;
                    if (aScrollF > (float)mx) aScrollF = (float)mx;
                    st.touchVelocity = st.touchVelocity * 0.5f + delta * 0.5f;
                } else if (st.touchZone == TabPlaylistsState::TouchZone::CatList) {
                    int mx = catSize - ROW_VIS; if (mx < 0) mx = 0;
                    st.catScrollF += delta;
                    if (st.catScrollF < 0.f) st.catScrollF = 0.f;
                    if (st.catScrollF > (float)mx) st.catScrollF = (float)mx;
                    st.touchVelocity = st.touchVelocity * 0.5f + delta * 0.5f;
                } else if (st.touchZone == TabPlaylistsState::TouchZone::SongSB) {
                    int tot = aSize;
                    if (tot > ROW_VIS) {
                        float tmH = fmaxf(14.f, LIST_H * ROW_VIS / (float)tot);
                        float t2 = ((float)ty - LIST_Y0 - tmH * 0.5f) / (LIST_H - tmH);
                        if (t2 < 0.f) t2 = 0.f;
                        if (t2 > 1.f) t2 = 1.f;
                        aScrollF = t2 * (tot - ROW_VIS);
                    }
                } else if (st.touchZone == TabPlaylistsState::TouchZone::CatSB) {
                    int tot = catSize;
                    if (tot > ROW_VIS) {
                        float tmH = fmaxf(14.f, LIST_H * ROW_VIS / (float)tot);
                        float t2 = ((float)ty - LIST_Y0 - tmH * 0.5f) / (LIST_H - tmH);
                        if (t2 < 0.f) t2 = 0.f;
                        if (t2 > 1.f) t2 = 1.f;
                        st.catScrollF = t2 * (tot - ROW_VIS);
                    }
                }
            }
        }
    }

    // --- Soltar ---
    if (tJustReleased) {
        if (!st.touchMoved && st.touchStartRow >= 0) {
            if (st.touchZone == TabPlaylistsState::TouchZone::SongList) {
                int idx = (int)aScrollF + st.touchStartRow;
                if (idx >= 0 && idx < aSize) {
                    r.playSong = true; r.songOrderIdx = aOrderIdx(idx); aCursor = idx;
                }
            } else if (st.touchZone == TabPlaylistsState::TouchZone::CatList) {
                int idx = (int)st.catScrollF + st.touchStartRow;
                if (idx >= 0 && idx < catSize) {
                    r.openCatalogEntry = true; r.catalogIdx = idx;
                    st.catCursor = idx; st.subView = 0;
                }
            }
        } else if (st.touchMoved) {
            if (st.touchZone == TabPlaylistsState::TouchZone::SongList)
                st.songScrollV = st.touchVelocity;
            else if (st.touchZone == TabPlaylistsState::TouchZone::CatList)
                st.catScrollV = st.touchVelocity;
        }
        st.touchStartRow = -1;
        st.touchZone = TabPlaylistsState::TouchZone::None;
    }

    return r;
}

// -----------------------------------------------------------------------
// uiTabPlaylistsDraw
// -----------------------------------------------------------------------
void uiTabPlaylistsDraw(C2D_TextBuf              buf,
                        const TabPlaylistsState& st,
                        const PlaylistsColors&   col,
                        const Playlist&          viewPl,
                        const PlaylistCatalog&   catalog,
                        const std::string&       curSongPath,
                        int                      activePlIdx,
                        const std::vector<bool>& likedCache,
                        bool                     showFilename,
                        float                    clockSec) {
    (void)clockSec;   // ya no se usa marquee en la lista (truncado con "...")

    C2D_DrawRectSolid(0, TAB_Y0, 0.1f, 320.f, 240.f - TAB_Y0, col.bg);

    // ====================================================================
    // SUB-VISTA A — lista de canciones
    // ====================================================================
    if (st.subView == 0) {
        // Header
        C2D_DrawRectSolid(0, HDR_Y, 0.2f, 320.f, HDR_H, col.panel);
        C2D_DrawRectSolid(0, HDR_Y + HDR_H, 0.25f, 320.f, 1.f, col.sep);

        // [···] volver
        uiDrawRoundRectBorder(BTN_BACK_X, HDR_Y + 3.f, 0.3f,
                              BTN_BACK_W, HDR_H - 6.f, 3.f, col.panel, col.sep, 1.f);
        uiDrawTextEllipsis(buf, "...", BTN_BACK_X + 4.f, HDR_Y + 4.f,
                           BTN_BACK_W, 0.38f, col.dim, 0.4f);

        // Nombre del playlist activo, o la busqueda activa con su nº de resultados
        {
            float nameX = BTN_BACK_X + BTN_BACK_W + 4.f;
            float nameW = BTN_SORT_X - nameX - 4.f;
            if (st.searchOpen) {
                char hdr[96];
                snprintf(hdr, sizeof(hdr), "\"%s\"  (%d)",
                         st.searchQuery.c_str(), (int)st.searchResults.size());
                uiDrawTextEllipsis(buf, hdr, nameX, HDR_Y + 4.f, nameW, 0.40f,
                                   col.accent, 0.3f);
            } else {
                const PlaylistEntry* pe = (activePlIdx >= 0) ? catalog.at(activePlIdx) : nullptr;
                const char* plName = pe ? (pe->isFavorites ? "Favoritos" : pe->folder.c_str()) : "";
                u32 nameCol = (pe && pe->isFavorites) ? C2D_Color32(0xFF,0x80,0xA0,0xFF) : col.text;
                uiDrawTextEllipsis(buf, plName, nameX, HDR_Y + 4.f, nameW, 0.40f, nameCol, 0.3f);
            }
        }

        // [AZ] ordenacion (resaltado si hay un orden distinto del original)
        {
            bool sortActive = (st.sortMode != 0);
            u32 sortBg = sortActive ? col.accent : 0xFF252535u;
            fillRR(BTN_SORT_X, HDR_Y + 3.f, 0.3f, BTN_SORT_W, HDR_H - 6.f, 3.f, sortBg);
            uiDrawTextEllipsis(buf, "AZ", BTN_SORT_X + 4.f, HDR_Y + 4.f,
                               BTN_SORT_W, 0.36f,
                               sortActive ? 0xFF101018u : col.text, 0.4f);
        }

        // [🔍]
        bool srchActive = st.searchOpen;
        u32 srchBg = srchActive ? col.accent : 0xFF252535u;
        fillRR(BTN_SRCH_X, HDR_Y + 3.f, 0.3f, BTN_SRCH_W, HDR_H - 6.f, 3.f, srchBg);
        {
            u32 ic = srchActive ? 0xFF101018u : col.text;
            float scx = BTN_SRCH_X + 7.f, scy = HDR_Y + 9.f;
            C2D_DrawCircleSolid(scx, scy, 0.4f, 4.f, ic);
            C2D_DrawCircleSolid(scx, scy, 0.41f, 2.5f, srchBg);
            C2D_DrawRectSolid(scx+2.f, scy+2.5f, 0.4f, 2.f, 5.f, ic);
        }

        // [>|]
        fillRR(BTN_JUMP_X, HDR_Y + 3.f, 0.3f, BTN_JUMP_W, HDR_H - 6.f, 3.f, 0xFF252535u);
        uiDrawTextEllipsis(buf, ">|", BTN_JUMP_X + 3.f, HDR_Y + 4.f, BTN_JUMP_W, 0.36f, col.dim, 0.4f);

        // Lista de canciones (completa, o solo los resultados de la busqueda)
        bool inSearch   = st.searchOpen;
        int songTotal   = inSearch ? (int)st.searchResults.size() : (int)viewPl.size();
        float scrollF   = inSearch ? st.searchScrollF : st.songScrollF;
        int songScroll  = (int)scrollF;
        int cursorIdx   = inSearch ? st.searchCursor : st.songCursor;

        drawScrollbar(SB_X, LIST_Y0, 0.45f, SB_W, LIST_H,
                      scrollF, songTotal, ROW_VIS, col.sep, col.accent);

        // Anchos de columnas (duracion al lado del scrollbar, titulo ocupa el resto)
        float titleX = 4.f + COL_NUM_W + 4.f;
        float titleW = SB_X - titleX - COL_DUR_W - 4.f;

        for (int row = 0; row < ROW_VIS; ++row) {
            int idx = songScroll + row;
            if (idx >= songTotal) break;
            // En busqueda, la fila idx muestra la cancion searchResults[idx]
            // de viewPl (se conserva su numero original en la lista).
            int orderIdx = inSearch ? st.searchResults[(size_t)idx] : idx;
            const Track* t = viewPl.trackAtOrder((size_t)orderIdx);
            if (!t) break;

            float ry = LIST_Y0 + row * ROW_H;
            bool isCur    = (!curSongPath.empty() && t->path == curSongPath);
            bool isCursor = (idx == cursorIdx);
            bool isLiked  = (orderIdx < (int)likedCache.size() && likedCache[(size_t)orderIdx]);

            // Fondos a z bajo; el contenido (texto/iconos) va a z alto encima.
            if (isCur)
                fillRR(1.f, ry + 1.f, 0.2f, SB_X - 2.f, ROW_H - 2.f, 3.f, col.rowActive);
            if (isCursor)
                uiDrawRoundRectBorder(1.f, ry + 1.f, 0.25f, SB_X - 2.f, ROW_H - 2.f,
                                      3.f, 0x00000000u, col.accent, 1.f);
            if (isLiked)
                C2D_DrawRectSolid(1.f, ry + 3.f, 0.3f, 2.f, ROW_H - 6.f,
                                  C2D_Color32(0xFF, 0x70, 0x90, 0xFF));

            // Numero, o triangulo de play procedural si es la cancion actual (z=0.6)
            if (isCur) {
                float pcx = 4.f + COL_NUM_W - 9.f;
                float pcy = ry + ROW_H * 0.5f;
                C2D_DrawTriangle(pcx, pcy-4.f, col.accent, pcx, pcy+4.f, col.accent,
                                 pcx+6.f, pcy, col.accent, 0.6f);
            } else {
                char num[12]; snprintf(num, sizeof(num), "%d", orderIdx + 1);
                C2D_Text nt; C2D_TextBufClear(buf);
                C2D_TextParse(&nt, buf, num);
                C2D_TextOptimize(&nt);
                float nw, nh; C2D_TextGetDimensions(&nt, 0.42f, 0.42f, &nw, &nh);
                C2D_DrawText(&nt, C2D_WithColor,
                             uiSnapCoord(4.f + COL_NUM_W - nw - 2.f),
                             uiSnapCoord(ry + (ROW_H - nh) * 0.5f),
                             0.6f, 0.42f, 0.42f, col.dim);
            }

            // Titulo: truncado con "..." (z=0.6, siempre encima del fondo).
            // Sin marquee/scissor en la lista: el scissor hace C2D_Flush en medio
            // del bucle y el depth buffer descartaba texto de forma intermitente.
            std::string dispTitle = showFilename ? pathStem(t->path) : t->title;
            uiDrawTextEllipsis(buf, dispTitle, titleX, ry + 4.f, titleW, 0.42f, col.text, 0.6f);

            // Duracion (z=0.6)
            char dur[12]; uiFormatTime(dur, sizeof(dur), (double)t->durationSec);
            C2D_Text dx; C2D_TextBufClear(buf);
            if (uiParseText(&dx, buf, dur)) {
                float dw, dh; C2D_TextGetDimensions(&dx, 0.40f, 0.40f, &dw, &dh);
                C2D_DrawText(&dx, C2D_WithColor,
                             uiSnapCoord(SB_X - dw - 3.f),
                             uiSnapCoord(ry + (ROW_H - dh) * 0.5f),
                             0.6f, 0.40f, 0.40f, isCur ? col.dim : 0xFF525260u);
            }
        }

        if (songTotal == 0)
            uiDrawTextEllipsis(buf, inSearch ? "Sin resultados" : "Lista vacia", 10.f,
                               LIST_Y0 + LIST_H * 0.4f, 300.f, 0.46f, col.dim);

        // ================================================================
        // Menu contextual de cancion (modal por encima de la lista)
        // ================================================================
        if (st.menuOpen != 0) {
            // Oscurecer el fondo de la pestaña
            C2D_DrawRectSolid(0, TAB_Y0, 0.80f, 320.f, 240.f - TAB_Y0,
                              C2D_Color32(0x00, 0x00, 0x00, 0xA0));

            // Nombre de la cancion para el titulo del modal
            std::string songName = "";
            if (st.menuSongIdx >= 0) {
                const Track* mt = viewPl.trackAtOrder((size_t)st.menuSongIdx);
                if (mt) songName = showFilename ? pathStem(mt->path)
                                  : (mt->title.empty() ? mt->filename : mt->title);
            }

            if (st.menuOpen == 1) {
                // --- Opciones ---
                float panelH = MENU_TITLE_H + 5.f * MENU_ROW_H + 6.f;
                uiDrawRoundRectBorder(MENU_X, MENU_Y, 0.85f, MENU_W, panelH,
                                      6.f, col.panel, col.accent, 1.f);
                uiDrawTextEllipsis(buf, songName, MENU_X + 10.f, MENU_Y + 6.f,
                                   MENU_W - 20.f, 0.42f, col.accent, 0.95f);
                for (int i = 0; i < 5; ++i) {
                    float ry = MENU_Y + MENU_TITLE_H + i * MENU_ROW_H;
                    if (i == st.menuCursor)
                        fillRR(MENU_X + 4.f, ry + 1.f, 0.88f,
                               MENU_W - 8.f, MENU_ROW_H - 2.f, 3.f, col.rowActive);
                    // "Eliminar de la SD" en tono rojizo de advertencia
                    u32 tcol = (i == 3) ? C2D_Color32(0xE8, 0x70, 0x70, 0xFF) : col.text;
                    uiDrawTextEllipsis(buf, kMenuOptions[i],
                                       MENU_X + 14.f, ry + 5.f,
                                       MENU_W - 28.f, 0.42f, tcol, 0.95f);
                }
            }
            else if (st.menuOpen == 2) {
                // --- Selector de playlist destino ---
                std::vector<int> dests;
                songMenuDests(catalog, dests);
                int n = (int)dests.size();
                float panelH = MENU_TITLE_H + (float)MENU_PICK_VIS * MENU_ROW_H + 6.f;
                uiDrawRoundRectBorder(MENU_X, MENU_Y, 0.85f, MENU_W, panelH,
                                      6.f, col.panel, col.accent, 1.f);
                uiDrawTextEllipsis(buf,
                                   st.menuIsMove ? "Mover a..." : "Copiar a...",
                                   MENU_X + 10.f, MENU_Y + 6.f,
                                   MENU_W - 20.f, 0.42f, col.accent, 0.95f);
                int scroll = (int)st.menuPlScroll;
                for (int row = 0; row < MENU_PICK_VIS; ++row) {
                    int idx = scroll + row;
                    if (idx >= n) break;
                    const PlaylistEntry* pe = catalog.at((size_t)dests[(size_t)idx]);
                    if (!pe) continue;
                    float ry = MENU_Y + MENU_TITLE_H + row * MENU_ROW_H;
                    if (idx == st.menuPlCursor)
                        fillRR(MENU_X + 4.f, ry + 1.f, 0.88f,
                               MENU_W - 8.f, MENU_ROW_H - 2.f, 3.f, col.rowActive);
                    uiDrawTextEllipsis(buf, pe->folder,
                                       MENU_X + 14.f, ry + 5.f,
                                       MENU_W - 28.f, 0.42f, col.text, 0.95f);
                }
                if (n == 0)
                    uiDrawTextEllipsis(buf, "No hay playlists destino",
                                       MENU_X + 14.f, MENU_Y + MENU_TITLE_H + 8.f,
                                       MENU_W - 28.f, 0.40f, col.dim, 0.95f);
            }
            else if (st.menuOpen == 3) {
                // --- Confirmar eliminacion ---
                float panelH = MENU_TITLE_H + 34.f + 26.f + 10.f;
                uiDrawRoundRectBorder(MENU_X, MENU_Y, 0.85f, MENU_W, panelH,
                                      6.f, col.panel,
                                      C2D_Color32(0xC0, 0x50, 0x50, 0xFF), 1.f);
                uiDrawTextEllipsis(buf, "Eliminar de la SD?",
                                   MENU_X + 10.f, MENU_Y + 6.f,
                                   MENU_W - 20.f, 0.42f,
                                   C2D_Color32(0xE8, 0x70, 0x70, 0xFF), 0.95f);
                uiDrawTextEllipsis(buf, songName,
                                   MENU_X + 10.f, MENU_Y + MENU_TITLE_H + 6.f,
                                   MENU_W - 20.f, 0.38f, col.text, 0.95f);
                float by = MENU_Y + MENU_TITLE_H + 34.f;
                uiDrawRoundRectBorder(44.f, by, 0.88f, 110.f, 26.f, 4.f,
                                      C2D_Color32(0x50, 0x18, 0x18, 0xFF),
                                      C2D_Color32(0xC0, 0x50, 0x50, 0xFF), 1.f);
                uiDrawTextEllipsis(buf, "Eliminar", 44.f + 28.f, by + 6.f,
                                   80.f, 0.40f, C2D_Color32(0xF0,0xB0,0xB0,0xFF), 0.95f);
                uiDrawRoundRectBorder(166.f, by, 0.88f, 110.f, 26.f, 4.f,
                                      col.panel, col.sep, 1.f);
                uiDrawTextEllipsis(buf, "Cancelar", 166.f + 26.f, by + 6.f,
                                   80.f, 0.40f, col.text, 0.95f);
            }
        }
    }

    // ====================================================================
    // SUB-VISTA B — catalogo de playlists
    // ====================================================================
    else {
        // Header
        C2D_DrawRectSolid(0, HDR_Y, 0.2f, 320.f, HDR_H, col.panel);
        C2D_DrawRectSolid(0, HDR_Y + HDR_H, 0.25f, 320.f, 1.f, col.sep);
        uiDrawTextEllipsis(buf, "Mis Playlists", 8.f, HDR_Y + 3.f,
                           300.f, 0.42f, col.accent, 0.3f);

        int catTotal  = (int)catalog.size();
        int catScroll = (int)st.catScrollF;

        drawScrollbar(SB_X, LIST_Y0, 0.45f, SB_W, LIST_H,
                      st.catScrollF, catTotal, ROW_VIS, col.sep, col.accent);

        for (int row = 0; row < ROW_VIS; ++row) {
            int idx = catScroll + row;
            if (idx >= catTotal) break;
            const PlaylistEntry* pe = catalog.at((size_t)idx);
            if (!pe) break;

            float ry = LIST_Y0 + row * ROW_H;
            bool isActive = (idx == activePlIdx);
            bool isCursor = (idx == st.catCursor);

            if (isActive)
                fillRR(1.f, ry + 1.f, 0.3f, SB_X - 2.f, ROW_H - 2.f, 3.f, col.rowActive);
            if (isCursor)
                uiDrawRoundRectBorder(1.f, ry + 1.f, 0.35f, SB_X - 2.f, ROW_H - 2.f,
                                      3.f, 0x00000000u, col.accent, 1.f);

            // Icono
            float iconX = 4.f, iconY = ry + 4.f;
            if (pe->isFavorites) {
                u32 hcol = isActive ? col.accent : C2D_Color32(0xCC,0x50,0x70,0xFF);
                fillRR(iconX,     iconY, 0.5f, 5.f, 4.f, 2.f, hcol);
                fillRR(iconX+4.f, iconY, 0.5f, 5.f, 4.f, 2.f, hcol);
                C2D_DrawTriangle(iconX-1.f, iconY+3.f, hcol,
                                 iconX+10.f,iconY+3.f, hcol,
                                 iconX+4.5f,iconY+8.f, hcol, 0.5f);
            } else if (pe->hasIcon()) {
                uiDrawImageAspect(pe->icon, iconX, iconY, 0.5f, 14.f);
            } else {
                fillRR(iconX, iconY, 0.5f, 14.f, 14.f, 3.f, col.sep);
            }

            // Nombre
            const std::string& name = pe->isFavorites ? std::string("Favoritos") : pe->folder;
            u32 nameCol = pe->isFavorites ? C2D_Color32(0xFF,0x80,0xA0,0xFF)
                         : isActive ? col.accent : col.text;
            uiDrawTextEllipsis(buf, name, iconX + 18.f, ry + 4.f,
                               SB_X - iconX - 56.f, 0.42f, nameCol, 0.5f);

            // Conteo
            char cnt[8]; snprintf(cnt, sizeof(cnt), "%d", pe->trackCount);
            C2D_Text cx; C2D_TextBufClear(buf);
            if (uiParseText(&cx, buf, cnt)) {
                float cw, ch; C2D_TextGetDimensions(&cx, 0.38f, 0.38f, &cw, &ch);
                C2D_DrawText(&cx, C2D_WithColor,
                             uiSnapCoord(SB_X - cw - 4.f),
                             uiSnapCoord(ry + (ROW_H - ch) * 0.5f),
                             0.5f, 0.38f, 0.38f, col.dim);
            }
        }

        // Hint de teclas (X=Renombrar) en el borde inferior
        {
            float hy = LIST_Y0 + LIST_H - 13.f;
            if (hy > LIST_Y0) {
                uiDrawTextEllipsis(buf, "X=Renombrar",
                                   8.f, hy, 300.f, 0.32f, col.dim & 0x88FFFFFFu, 0.5f);
            }
        }
    }
}
