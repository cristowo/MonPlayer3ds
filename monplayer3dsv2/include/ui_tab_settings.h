#pragma once
#include <3ds.h>
#include <citro2d.h>
#include "theme.h"
#include "ui_theme_editor.h"

// -----------------------------------------------------------------------
// ui_tab_settings — Pestaña "Ajustes" (pantalla inferior, y=24..240).
//
// Muestra una lista scrollable con secciones:
//   - Reproduccion: show_filename, resume_on_headphone
//   - Ecualizador: selector de preset (Plano/Bajos/Agudos/V-Shape/Clasico/Pop)
//   - Apariencia: boton para abrir el editor de tema (ThemeEditor)
//   - Atajos: tabla de teclas
//   - Acerca de: version y plataforma
//
// Cuando el usuario abre el editor de tema, uiTabSettingsResult.openThemeEditor
// es true y main.cpp gestiona el ciclo del editor (teUpdate/teDrawTop/teDrawBot).
//
// uiTabSettingsUpdate() procesa input y devuelve TabSettingsResult.
// uiTabSettingssDraw()  dibuja la pestaña.
// -----------------------------------------------------------------------

// Ajustes en memoria (main.cpp los lee y escribe en theme.cfg al guardar).
struct AppSettings {
    bool showFilename       = false;  // settings.show_filename
    bool resumeOnHeadphone  = false;  // settings.resume_on_headphone
    bool savePlaybackPos    = false;  // settings.save_playback_pos
    int  eqPreset           = 0;      // 0-5 (igual que AudioEngine::eqPreset)
    // Energia
    int  screenTimeoutSec   = 60;     // settings.screen_timeout (0 = nunca)
    int  screenOffMode      = 1;      // settings.screen_off_mode:
                                      //   0=atenuar, 1=apagar ambas, 2=apagar solo inferior,
                                      //   3=superior atenuada + inferior apagada
    bool wifiOff            = true;   // settings.wifi_off (apagar WiFi al iniciar)
    bool speedupEnabled     = true;   // settings.speedup (New 3DS 804MHz)
    int  renderFps          = 15;     // settings.fps (15/20/30/60)
    // Apariencia
    int  pixelCover         = 0;      // settings.pixel_cover: 0=off, o lado en px
                                      // de la caratula pixelada (60/45/30)
};

// Estado interno de la pestaña.
struct TabSettingsState {
    float scrollF       = 0.f;
    float scrollV       = 0.f;   // velocidad de inercia
    int   cursor        = 0;     // fila activa con D-pad
    bool  touchMoved    = false;
    float touchStartY   = 0.f;
    float touchLastY    = 0.f;
    float touchVelocity = 0.f;
};

// Colores del tema para esta pestaña.
struct SettingsColors {
    u32 bg;
    u32 panel;     // fondo header de seccion
    u32 sep;
    u32 text;
    u32 dim;
    u32 accent;
    u32 rowActive; // fondo del item seleccionado
};

// Acciones devueltas al main.
struct TabSettingsResult {
    bool settingsChanged   = false;   // alguna opcion fue modificada
    bool openThemeEditor   = false;   // abrir el editor de tema
    bool cycleEq           = false;   // ciclar preset de ecualizador
    AppSettings newSettings;          // valores actualizados (valido si settingsChanged)
};

TabSettingsResult uiTabSettingsUpdate(TabSettingsState&   st,
                                      const AppSettings&  cur,
                                      u32                 kDown,
                                      touchPosition       touch,
                                      bool                tJustPressed,
                                      bool                tJustReleased,
                                      bool                tActive);

void uiTabSettingsDraw(C2D_TextBuf             buf,
                       const TabSettingsState& st,
                       const SettingsColors&   col,
                       const AppSettings&      settings,
                       int                     eqPreset);
