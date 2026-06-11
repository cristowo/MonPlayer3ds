#include "ui_tab_settings.h"
#include "ui_common.h"   // uiDrawTextEllipsis, uiDrawRoundRect,
                         // uiDrawRoundRectBorder, uiSnapCoord
#include "audio.h"       // AudioEngine::eqPresetName (para mostrar nombre del preset)
#include <cstdio>
#include <cmath>

// -----------------------------------------------------------------------
// Constantes de layout — pestaña "Ajustes" (y=24..240)
// -----------------------------------------------------------------------
static const float TAB_Y0  = 24.f;
static const float LIST_Y0 = TAB_Y0 + 2.f;
static const float LIST_H  = 240.f - LIST_Y0;

// Cada item de la lista tiene una altura fija.
static const float ITEM_H  = 24.f;
static const float SEP_H   = 18.f;  // alto de un separador de seccion

// -----------------------------------------------------------------------
// Descripcion de items de la lista (tipo + texto)
// -----------------------------------------------------------------------
enum class ItemKind {
    Section,   // separador de categoria (no interactivo)
    Toggle,    // ON/OFF
    Action,    // boton que lanza algo (editor de tema)
    Info,      // solo texto
    EqPreset,  // selector de preset de EQ
    Cycle,     // selector que cicla entre valores (timeout / modo de ahorro)
    Shortcut,  // fila de atajo: [combo] [descripcion]
};

struct Item {
    ItemKind    kind;
    const char* label;
    const char* detail;  // texto secundario o descripcion del atajo
};

static const Item kItems[] = {
    { ItemKind::Section,  "Reproduccion",         nullptr },
    { ItemKind::Toggle,   "Nombre de archivo",    "Muestra el nombre del archivo en lugar del tag ID3" },
    { ItemKind::Toggle,   "Reanudar con auriculares", "Reanuda al conectar auriculares" },
    { ItemKind::Toggle,   "Guardar posicion",     "Reanuda la cancion donde se dejo al salir" },
    { ItemKind::Section,  "Energia",              nullptr },
    { ItemKind::Cycle,    "Apagar pantalla",      "Tiempo de inactividad antes de ahorrar" },
    { ItemKind::Cycle,    "Modo de ahorro",       "Atenuar, apagar todo o solo la pantalla inferior" },
    { ItemKind::Toggle,   "Apagar WiFi",          "Desactiva la radio WiFi al iniciar la app" },
    { ItemKind::Toggle,   "Modo rapido New 3DS",  "804 MHz: mas fluido pero mas consumo" },
    { ItemKind::Cycle,    "FPS de la interfaz",   "Mas fps = mas fluido pero mas consumo" },
    { ItemKind::Section,  "Ecualizador",          nullptr },
    { ItemKind::EqPreset, "Preset EQ",            nullptr },
    { ItemKind::Section,  "Apariencia",           nullptr },
    { ItemKind::Cycle,    "Caratula pixelada",    "Reduce la caratula y la escala sin suavizado" },
    { ItemKind::Action,   "Editor de tema",       "Personaliza colores y tama\xc3\xb1os" },
    { ItemKind::Section,  "Atajos de teclado",    nullptr },
    { ItemKind::Shortcut, "L / R",                "Anterior / Siguiente" },
    { ItemKind::Shortcut, "A",                    "Play / Pausa" },
    { ItemKind::Shortcut, "B",                    "Volver / Salir sub-vista" },
    { ItemKind::Shortcut, "X",                    "Toggle favorito" },
    { ItemKind::Shortcut, "D-pad < >",  "Cambiar pestana" },
    { ItemKind::Shortcut, "D-pad ^ v",  "Navegar lista" },
    { ItemKind::Shortcut, "START",                "Salir de la app" },
    { ItemKind::Shortcut, "SELECT",               "Abrir editor de tema" },
    { ItemKind::Section,  "Acerca de",            nullptr },
    { ItemKind::Info,     "MonPlayer3DS v2",       "citro2d / devkitARM" },
    { ItemKind::Info,     "Formatos",              "MP3  OGG  OPUS  FLAC  WAV" },
    { ItemKind::Info,     "Playlists",             "sdmc:/3ds/MonPlayer3ds/playlists/" },
};
static const int kNItems = (int)(sizeof(kItems) / sizeof(kItems[0]));

// Altura de un item segun su tipo
static float itemHeight(const Item& it) {
    return (it.kind == ItemKind::Section) ? SEP_H : ITEM_H;
}

// Altura total de todos los items
static float totalListH() {
    float h = 0.f;
    for (int i = 0; i < kNItems; ++i) h += itemHeight(kItems[i]);
    return h;
}

static const int ITEM_IDX_SHOWFN   = 1;
static const int ITEM_IDX_RESUME   = 2;
static const int ITEM_IDX_SAVEPOS  = 3;
// seccion "Energia" = 4
static const int ITEM_IDX_SCRTIME  = 5;
static const int ITEM_IDX_SCRMODE  = 6;
static const int ITEM_IDX_WIFI     = 7;
static const int ITEM_IDX_SPEEDUP  = 8;
static const int ITEM_IDX_FPS      = 9;
// seccion "Ecualizador" = 10
static const int ITEM_IDX_EQPRESET = 11;
// seccion "Apariencia" = 12
static const int ITEM_IDX_PIXELCOV = 13;
static const int ITEM_IDX_THEME    = 14;

// Valores que cicla "Apagar pantalla" (segundos; 0 = nunca)
static const int kScrTimeouts[] = {0, 10, 30, 60, 120, 300};
static const int kNScrTimeouts  = (int)(sizeof(kScrTimeouts)/sizeof(kScrTimeouts[0]));

// Valores que cicla "FPS de la interfaz" (divisores exactos de 60Hz)
static const int kFpsOpts[]  = {15, 20, 30, 60};
static const int kNFpsOpts   = (int)(sizeof(kFpsOpts)/sizeof(kFpsOpts[0]));

static const char* fpsLabel(int fps) {
    switch (fps) {
    case 15: return "15 fps";
    case 20: return "20 fps";
    case 30: return "30 fps";
    case 60: return "60 fps";
    }
    return "15 fps";
}

// Valores que cicla "Caratula pixelada": lado en px de la miniatura.
// Divisores exactos de 180 (cover_size por defecto) para que cada pixel
// de la caratula ocupe un numero entero de pixeles en pantalla.
static const int kPixelCovOpts[] = {0, 60, 45, 30};
static const int kNPixelCovOpts  = (int)(sizeof(kPixelCovOpts)/sizeof(kPixelCovOpts[0]));

static const char* pixelCovLabel(int px) {
    switch (px) {
    case 0:  return "No";
    case 60: return "Suave (60)";
    case 45: return "Media (45)";
    case 30: return "Retro (30)";
    }
    return "No";
}

// Modos de "Modo de ahorro" al agotar el timeout de pantalla.
static const char* scrModeLabel(int m) {
    switch (m) {
    case 0: return "Atenuar";
    case 1: return "Apagar";
    case 2: return "Solo inferior";
    }
    return "Apagar";
}

static const char* timeoutLabel(int sec) {
    switch (sec) {
    case 0:   return "Nunca";
    case 10:  return "10 s";
    case 30:  return "30 s";
    case 60:  return "1 min";
    case 120: return "2 min";
    case 300: return "5 min";
    }
    return "1 min";
}

// -----------------------------------------------------------------------
static void fillRR(float x, float y, float z, float w, float h, float r, u32 col) {
    uiDrawRoundRect(x, y, z, w, h, r, col, col);
}

// -----------------------------------------------------------------------
// uiTabSettingsUpdate
// Llamado desde main.cpp cuando la pestaña Ajustes esta activa.
// -----------------------------------------------------------------------
TabSettingsResult uiTabSettingsUpdate(TabSettingsState&   st,
                                      const AppSettings&  cur,
                                      u32                 kDown,
                                      touchPosition       touch,
                                      bool                tJustPressed,
                                      bool                tJustReleased,
                                      bool                tActive) {
    TabSettingsResult r{};
    r.newSettings = cur;

    int ty = (int)touch.py;
    float visH = LIST_H;

    // Clamp del scroll
    float maxScroll = fmaxf(0.f, totalListH() - visH);

    // Inercia de scroll
    st.scrollF += st.scrollV;
    st.scrollV *= 0.88f;
    if (fabsf(st.scrollV) < 0.02f) st.scrollV = 0.f;
    if (st.scrollF < 0.f) { st.scrollF = 0.f; st.scrollV = 0.f; }
    if (st.scrollF > maxScroll) { st.scrollF = maxScroll; st.scrollV = 0.f; }

    // D-pad: scroll rapido
    if (kDown & KEY_DUP) {
        st.scrollV = 0.f;
        st.scrollF -= ITEM_H * 2.f;
        if (st.scrollF < 0.f) st.scrollF = 0.f;
    }
    if (kDown & KEY_DDOWN) {
        st.scrollV = 0.f;
        st.scrollF += ITEM_H * 2.f;
        if (st.scrollF > maxScroll) st.scrollF = maxScroll;
    }

    // Touch — guard hasTouch: frames de gracia tienen px/py=0,0 y causarian
    // delta espurio que convierte taps en movimientos y genera scroll spurio.
    if (tJustPressed) {
        st.touchMoved    = false;
        st.touchStartY   = (float)ty;
        st.touchLastY    = (float)ty;
        st.touchVelocity = 0.f;
        st.scrollV       = 0.f;
    }
    if (tActive && !tJustPressed) {
        bool hasTouch = (touch.px != 0 || touch.py != 0);
        if (hasTouch) {
            float dy = (float)ty - st.touchLastY;
            st.touchLastY = (float)ty;
            float dist = fabsf((float)ty - st.touchStartY);
            if (dist > 6.f) st.touchMoved = true;
            if (st.touchMoved) {
                st.scrollF -= dy;
                if (st.scrollF < 0.f) st.scrollF = 0.f;
                if (st.scrollF > maxScroll) st.scrollF = maxScroll;
                st.touchVelocity = st.touchVelocity * 0.5f + (-dy / ITEM_H) * 0.5f;
            }
        }
    }
    if (tJustReleased) {
        if (st.touchMoved) st.scrollV = st.touchVelocity;
        st.touchVelocity = 0.f;
    }
    if (tJustReleased && !st.touchMoved) {
        // Usar la posicion donde SE PRESIONO (touchStartY), no donde se soltó.
        // En el frame de tJustReleased, touch.py = 0 (frame de gracia).
        int tapY = (int)st.touchStartY;
        float acc = 0.f;
        for (int i = 0; i < kNItems; ++i) {
            float h = itemHeight(kItems[i]);
            float screenY = LIST_Y0 + acc - st.scrollF;
            if ((float)tapY >= screenY && (float)tapY < screenY + h) {
                if (i == ITEM_IDX_SHOWFN) {
                    r.newSettings.showFilename = !cur.showFilename;
                    r.settingsChanged = true;
                } else if (i == ITEM_IDX_RESUME) {
                    r.newSettings.resumeOnHeadphone = !cur.resumeOnHeadphone;
                    r.settingsChanged = true;
                } else if (i == ITEM_IDX_SAVEPOS) {
                    r.newSettings.savePlaybackPos = !cur.savePlaybackPos;
                    r.settingsChanged = true;
                } else if (i == ITEM_IDX_SCRTIME) {
                    int idx = 0;
                    for (int k = 0; k < kNScrTimeouts; ++k)
                        if (kScrTimeouts[k] == cur.screenTimeoutSec) { idx = k; break; }
                    r.newSettings.screenTimeoutSec = kScrTimeouts[(idx + 1) % kNScrTimeouts];
                    r.settingsChanged = true;
                } else if (i == ITEM_IDX_SCRMODE) {
                    r.newSettings.screenOffMode = (cur.screenOffMode + 1) % 3;
                    r.settingsChanged = true;
                } else if (i == ITEM_IDX_WIFI) {
                    r.newSettings.wifiOff = !cur.wifiOff;
                    r.settingsChanged = true;
                } else if (i == ITEM_IDX_SPEEDUP) {
                    r.newSettings.speedupEnabled = !cur.speedupEnabled;
                    r.settingsChanged = true;
                } else if (i == ITEM_IDX_FPS) {
                    int idx = 0;
                    for (int k = 0; k < kNFpsOpts; ++k)
                        if (kFpsOpts[k] == cur.renderFps) { idx = k; break; }
                    r.newSettings.renderFps = kFpsOpts[(idx + 1) % kNFpsOpts];
                    r.settingsChanged = true;
                } else if (i == ITEM_IDX_PIXELCOV) {
                    int idx = 0;
                    for (int k = 0; k < kNPixelCovOpts; ++k)
                        if (kPixelCovOpts[k] == cur.pixelCover) { idx = k; break; }
                    r.newSettings.pixelCover = kPixelCovOpts[(idx + 1) % kNPixelCovOpts];
                    r.settingsChanged = true;
                } else if (i == ITEM_IDX_EQPRESET) {
                    r.cycleEq = true;
                } else if (i == ITEM_IDX_THEME) {
                    r.openThemeEditor = true;
                }
                break;
            }
            acc += h;
        }
    }

    return r;
}

// -----------------------------------------------------------------------
// uiTabSettingsDraw
// Llamado desde main.cpp en cada frame cuando la pestaña esta activa.
// -----------------------------------------------------------------------
void uiTabSettingsDraw(C2D_TextBuf             buf,
                       const TabSettingsState& st,
                       const SettingsColors&   col,
                       const AppSettings&      settings,
                       int                     eqPreset) {

    C2D_DrawRectSolid(0, TAB_Y0, 0.1f, 320.f, 240.f - TAB_Y0, col.bg);

    float acc = 0.f;  // acumulador Y en coordenadas de lista

    for (int i = 0; i < kNItems; ++i) {
        const Item& it = kItems[i];
        float h = itemHeight(it);
        float screenY = LIST_Y0 + acc - st.scrollF;
        acc += h;

        // Culling: no dibujar si esta fuera del area visible
        if (screenY + h < LIST_Y0 || screenY > 240.f) continue;

        if (it.kind == ItemKind::Section) {
            // Separador de seccion: fondo de panel + etiqueta de color acento
            C2D_DrawRectSolid(0, screenY, 0.2f, 320.f, h, col.panel);
            C2D_DrawRectSolid(0, screenY + h - 1.f, 0.25f, 320.f, 1.f, col.sep);
            uiDrawTextEllipsis(buf, it.label, 8.f, screenY + 3.f,
                               300.f, 0.38f, col.accent, 0.3f);
        }
        else if (it.kind == ItemKind::Toggle) {
            bool val = (i == ITEM_IDX_SHOWFN)  ? settings.showFilename
                     : (i == ITEM_IDX_RESUME)   ? settings.resumeOnHeadphone
                     : (i == ITEM_IDX_SAVEPOS)  ? settings.savePlaybackPos
                     : (i == ITEM_IDX_WIFI)     ? settings.wifiOff
                     : (i == ITEM_IDX_SPEEDUP)  ? settings.speedupEnabled
                     : false;

            C2D_DrawRectSolid(0, screenY + h - 1.f, 0.25f, 320.f, 1.f, col.sep);
            uiDrawTextEllipsis(buf, it.label, 8.f, screenY + 5.f,
                               210.f, 0.42f, col.text, 0.4f);

            // Switch ON/OFF
            float swX = 250.f, swY = screenY + 5.f;
            float swW = 52.f,  swH = 14.f;
            u32 swBg = val ? col.accent : (col.sep & 0xAAFFFFFF);
            fillRR(swX, swY, 0.3f, swW, swH, swH * 0.5f, swBg);
            float knobX = val ? swX + swW - swH : swX;
            fillRR(knobX, swY, 0.4f, swH, swH, swH * 0.5f,
                   C2D_Color32(0xFF,0xFF,0xFF,0xFF));
            const char* lbl = val ? "ON" : "OFF";
            uiDrawTextEllipsis(buf, lbl, swX + (val ? 6.f : 18.f), swY + 3.f,
                               30.f, 0.34f,
                               val ? 0xFF101018u : (col.dim & 0xCCFFFFFF), 0.4f);
        }
        else if (it.kind == ItemKind::Cycle) {
            C2D_DrawRectSolid(0, screenY + h - 1.f, 0.25f, 320.f, 1.f, col.sep);
            uiDrawTextEllipsis(buf, it.label, 8.f, screenY + 5.f,
                               140.f, 0.42f, col.text, 0.4f);
            const char* v = (i == ITEM_IDX_SCRTIME)
                            ? timeoutLabel(settings.screenTimeoutSec)
                          : (i == ITEM_IDX_FPS)
                            ? fpsLabel(settings.renderFps)
                          : (i == ITEM_IDX_PIXELCOV)
                            ? pixelCovLabel(settings.pixelCover)
                            : scrModeLabel(settings.screenOffMode);
            uiDrawTextEllipsis(buf, v, 155.f, screenY + 5.f,
                               120.f, 0.42f, col.accent, 0.4f);
            // Triangulo "clickable" procedural (la fuente no tiene flechas)
            {
                float ax = 300.f, ay = screenY + ITEM_H*0.5f;
                C2D_DrawTriangle(ax, ay-4.f, col.dim, ax, ay+4.f, col.dim,
                                 ax+5.f, ay, col.dim, 0.5f);
            }
        }
        else if (it.kind == ItemKind::EqPreset) {
            C2D_DrawRectSolid(0, screenY + h - 1.f, 0.25f, 320.f, 1.f, col.sep);
            uiDrawTextEllipsis(buf, "Preset EQ", 8.f, screenY + 5.f,
                               140.f, 0.42f, col.text, 0.4f);
            // Nombre del preset actual
            const char* pName = AudioEngine::eqPresetName(eqPreset);
            uiDrawTextEllipsis(buf, pName, 155.f, screenY + 5.f,
                               120.f, 0.42f, col.accent, 0.4f);
            // Triangulo "clickable" procedural (la fuente no tiene flechas)
            {
                float ax = 300.f, ay = screenY + ITEM_H*0.5f;
                C2D_DrawTriangle(ax, ay-4.f, col.dim, ax, ay+4.f, col.dim,
                                 ax+5.f, ay, col.dim, 0.5f);
            }
        }
        else if (it.kind == ItemKind::Action) {
            C2D_DrawRectSolid(0, screenY + h - 1.f, 0.25f, 320.f, 1.f, col.sep);
            uiDrawTextEllipsis(buf, it.label, 8.f, screenY + 5.f,
                               260.f, 0.42f, col.text, 0.4f);
            // Triangulo "abrir" procedural (acento)
            {
                float ax = 300.f, ay = screenY + ITEM_H*0.5f;
                C2D_DrawTriangle(ax, ay-4.f, col.accent, ax, ay+4.f, col.accent,
                                 ax+5.f, ay, col.accent, 0.5f);
            }
        }
        else if (it.kind == ItemKind::Shortcut) {
            C2D_DrawRectSolid(0, screenY + h - 1.f, 0.25f, 320.f, 1.f, col.sep);
            uiDrawTextEllipsis(buf, it.label,  8.f,  screenY + 5.f,
                               90.f, 0.38f, col.accent, 0.4f);
            uiDrawTextEllipsis(buf, it.detail, 104.f, screenY + 5.f,
                               210.f, 0.38f, col.text, 0.4f);
        }
        else if (it.kind == ItemKind::Info) {
            C2D_DrawRectSolid(0, screenY + h - 1.f, 0.25f, 320.f, 1.f, col.sep);
            uiDrawTextEllipsis(buf, it.label,  8.f,  screenY + 5.f,
                               100.f, 0.38f, col.dim, 0.4f);
            uiDrawTextEllipsis(buf, it.detail, 110.f, screenY + 5.f,
                               204.f, 0.38f, col.text, 0.4f);
        }
    }
}
