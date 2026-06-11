#pragma once
#include <citro2d.h>
#include "playlist.h"
#include "image_loader.h"

// -----------------------------------------------------------------------
// ui_top — Pantalla superior (400x240), siempre visible.
//
// Responsabilidades:
//   - Status bar: auriculares (izq), fecha+hora (centro), bateria (der)
//   - Seccion izquierda: caratula de la cancion actual (o placeholder)
//   - Seccion derecha: titulo, artista, album, formato/kbps,
//                      visualizador de barras, barra de progreso estatica.
//
// Llamado desde main.cpp en cada frame, entre SceneBegin(top) y
// SceneBegin(bot).
// -----------------------------------------------------------------------

// Informacion de la barra de estado. Se actualiza desde main cada ~60
// frames para bateria y cada frame para auriculares.
struct TopStatus {
    bool headphone;       // true si auriculares conectados
    u8   battLevel;       // 0-100
    bool battCharging;
    char timeStr[12];     // "HH:MM\0"
    char dateStr[12];     // "DD/MM\0"
    int  sleepRemainMin = 0;  // minutos restantes del sleep timer (0 = apagado)
};

// Colores del tema necesarios para la pantalla superior.
struct TopColors {
    u32 bg;      // fondo general
    u32 panel;   // fondo status bar
    u32 sep;     // separador vertical izq/der y linea status
    u32 text;    // titulo (blanco)
    u32 accent;  // artista (color del tema)
    u32 dim;     // album, formato, tiempo transcurrido
    u32 bar;     // barra de progreso y barras de visualizador
};

// Valores de las 20 barras del visualizador (0..1 cada una).
// main.cpp las actualiza con audio.level() cada frame.
struct TopVisualizer {
    static const int N = 20;
    float val[N];   // altura normalizada
    float phase[N]; // fase de animacion
};

// Aspecto de la caratula (editable desde el editor de tema).
struct TopLayout {
    float coverSize    = 180.f;  // lado de la caratula
    float coverRadius  = 8.f;    // radio de esquinas
    float coverPad     = 4.f;    // grosor del marco (relleno entre contorno e imagen)
    float coverOutline = 1.5f;   // grosor del contorno (linea exterior)
    u32   coverFillCol = 0xFF000000;  // color del marco (relleno)
    u32   coverOutlineCol = 0xFF4D4949; // color del contorno
};

// Dibuja la pantalla superior completa.
//   buf        — TextBuf de citro2d (1024 glifos, compartido con bottom).
//   status     — informacion de status bar.
//   colors     — colores del tema activo.
//   cover      — textura de caratula ya subida a GPU (cover.ok=false => placeholder).
//   cur        — pista actual (nullptr si nada reproduce).
//   trackPos   — segundos transcurridos.
//   trackLen   — duracion total en segundos (0 = desconocida).
//   vis        — barras del visualizador.
//   showFn     — true: muestra nombre de archivo en lugar de tag ID3.
//   liked      — true: muestra corazon en esquina de caratula.
//   clockSec   — reloj global en segundos (para animacion marquee).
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
               float              clockSec);

// Vista de letras (alternativa a uiTopDraw, boton [letra] de la pestaña
// Actual): portada pequeña arriba a la derecha + titulo, tres lineas de
// letra centradas (pasada/actual/siguiente, las laterales atenuadas) y
// barra de progreso abajo. prev/cur/next pueden ser nullptr (fila vacia).
// noLyrics=true muestra el aviso de que la cancion no tiene .lrc.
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
                     bool               noLyrics);
