# MonPlayer3DS v2 — Plan de desarrollo

Rediseño completo de la interfaz manteniendo el motor de audio y los sistemas de datos de v1.

---

## Estructura de carpetas

```
monplayer3ds2/
├── Makefile
├── source/
│   ├── main.cpp              ← NUEVO (reescrito completo)
│   ├── audio.cpp             ← REUTILIZADO sin cambios
│   ├── metadata.cpp          ← REUTILIZADO sin cambios
│   ├── playlist.cpp          ← REUTILIZADO sin cambios
│   ├── playlist_catalog.cpp  ← REUTILIZADO sin cambios
│   ├── favorites.cpp         ← REUTILIZADO sin cambios
│   ├── theme.cpp             ← REUTILIZADO sin cambios
│   ├── image_loader.cpp      ← REUTILIZADO sin cambios
│   ├── ui_common.cpp         ← REUTILIZADO sin cambios
│   ├── ui_theme_editor.cpp   ← REUTILIZADO, adaptado al nuevo layout
│   ├── ui_top.cpp            ← NUEVO (pantalla superior completa)
│   ├── ui_tab_player.cpp     ← NUEVO (pestaña "Actual")
│   ├── ui_tab_playlists.cpp  ← NUEVO (pestaña "Playlists")
│   └── ui_tab_settings.cpp   ← NUEVO (pestaña "Ajustes")
└── include/
    ├── audio.h               ← REUTILIZADO
    ├── metadata.h            ← REUTILIZADO
    ├── playlist.h            ← REUTILIZADO
    ├── playlist_catalog.h    ← REUTILIZADO
    ├── favorites.h           ← REUTILIZADO
    ├── theme.h               ← REUTILIZADO
    ├── image_loader.h        ← REUTILIZADO
    ├── ui_common.h           ← REUTILIZADO
    ├── ui_theme_editor.h     ← REUTILIZADO
    ├── ui_top.h              ← NUEVO
    ├── ui_tab_player.h       ← NUEVO
    ├── ui_tab_playlists.h    ← NUEVO
    └── ui_tab_settings.h     ← NUEVO
```

---

## Módulos reutilizados íntegros

| Módulo | Qué hace |
|--------|----------|
| `audio.*` | Motor de reproducción, gapless, EQ, ReplayGain |
| `metadata.*` | Lectura de tags ID3/Vorbis/FLAC |
| `playlist.*` | Estructura de playlist, caché `.metacache` v4, shuffle, repeat |
| `playlist_catalog.*` | Escaneo de carpetas de playlists |
| `favorites.*` | Base de datos de favoritos |
| `theme.*` | Lectura de `theme.cfg` |
| `image_loader.*` | Carga PNG/JPEG y upload a GPU |
| `ui_common.*` | `uiDrawMarquee`, `uiDrawTextEllipsis`, `uiSnapCoord` |

### Lógica de sistema reutilizada en el nuevo `main.cpp`

- Hilos de fondo: cover, metadata, duración (misma arquitectura `LightLock` + `atomic`)
- Sesión persistente (`session.txt`)
- Historial (`history.txt`)
- Detección de tapa (`PTMU_GetShellState`)
- Detección de auriculares (`DSP_GetHeadphoneStatus`)
- Batería (`MCUHWC_GetBatteryLevel`)
- Hora y fecha (`localtime`)
- Gapless (`audio.setNext`, `audio.trackSwitched`)
- ReplayGain (`audio.setGain`)
- `logErr`, `logHistory`, `copyFile`, `fileSizeOf`
- `drawRoundRect`, `drawRoundRectBorder`, `drawScrollbar`
- Toast notifications (avisos de 3 segundos para acciones)
- Caché `.metacache` v4 (título, artista, álbum, duración, ReplayGain por track)

---

## Pantalla superior — `ui_top.cpp` (NUEVO)

### Layout (400×240)

```
┌─────────────────────────────────────────────────┐  y=0
│ 🎧            15/12   12:34         🔋 85%       │       ← status bar (14px)
├────────────────────┬────────────────────────────┤  y=14
│                    │  Nombre cancion             │
│    [CARATULA]      │  Artista                    │
│    ~190×190px      │  Album                      │
│    redondeada      │  ▁▃▅▇▅▃▁▃▅  (barras)        │
│                    │  0:42 ▓▓▓░░░░░░░ 3:21        │
└────────────────────┴────────────────────────────┘  y=240
```

### Status bar (y=0..14)

- **Izquierda**: icono de auriculares, visible solo cuando `headphoneConnected == true`
- **Centro**: fecha (`DD/MM`) y hora (`HH:MM`)
- **Derecha**: icono de batería + porcentaje

### Sección izquierda (~200px)

- Carátula centrada con esquinas redondeadas
- Si no se reproduce nada → imagen default
- Corazón en esquina inferior derecha si la canción está en favoritos
- Carga asíncrona en hilo de fondo (igual que v1)

### Sección derecha (~200px)

| Elemento | Escala | Color |
|----------|--------|-------|
| Título | 0.58 | Blanco, marquee si no cabe |
| Artista | 0.46 | Color acento del tema, marquee, sin etiqueta "Artista:" |
| Álbum | 0.43 | Gris, ellipsis |
| Formato + kbps | 0.36 | Gris tenue |
| Visualizador 20 barras | — | Color acento |
| Barra de progreso (visual) | — | Tiempo izq/der, no interactiva |

La barra de progreso interactiva (drag) está en la pestaña "Actual" de la pantalla inferior.

---

## Pantalla inferior — Sistema de 3 pestañas (NUEVO)

```
┌──────────────┬──────────────┬──────────────┐  y=0
│   Actual  ①  │  Playlists ② │  Ajustes  ③  │       ← tab bar (24px)
├──────────────┴──────────────┴──────────────┤  y=24
│                                            │
│           contenido de la pestaña         │
│                                            │
└────────────────────────────────────────────┘  y=240
```

- La pestaña activa se marca con fondo de color acento y texto resaltado
- Cambio de pestaña: toque en el tab bar, o D-pad ←/→
- Todas las secciones con lista soportan scroll táctil y con flechas

---

### Pestaña 1 — "Actual" `ui_tab_player.cpp`

```
┌────────────────────────────────────────────┐  y=24
│  [nombre playlist]                  X / Y  │  ← mini-header
├────────────────────────────────────────────┤
│                                            │
│  [SHF]  [PREV]  [▶/⏸]  [⏹]  [NEXT]  [RPT] │  ← 6 botones
│                                            │
│  0:42 ══════════════░░░░░░░ 3:21    ←drag  │  ← seek bar interactiva
│                                            │
│  [← Salir]                    [♥ Favorito] │  ← 2 botones
└────────────────────────────────────────────┘  y=240
```

#### 6 botones de control

| Botón | Acción |
|-------|--------|
| SHF | Shuffle on/off — resaltado si activo |
| PREV | Pista anterior |
| ▶/⏸ | Play / Pausa |
| ⏹ | Detener — para el audio, limpia estado, muestra carátula default en pantalla superior |
| NEXT | Pista siguiente |
| RPT | Cicla: Off → All → One — indicador visual del estado |

#### Seek bar interactiva

Drag táctil para buscar posición. Muestra tiempo actual a la izquierda y duración total a la derecha.

#### Botones inferiores

- **Salir** (izquierda): vuelve al selector de playlists o cierra si no hay sesión
- **Favorito** (derecha): toggle like/unlike de la canción actual — cambia color según estado

#### Mini-header

Muestra nombre del playlist activo y posición `X/Y`. Toque sobre él → va a pestaña 2.

---

### Pestaña 2 — "Playlists" `ui_tab_playlists.cpp`

Tiene dos sub-vistas que se alternan.

#### Sub-vista A — Canciones del playlist actual

```
┌──────────────────────────────────────────┐  y=24
│ [···]  Nombre playlist          [🔍] [>|] │  ← header
├──────────────────────────────────────────┤
│ ▶  1  Nombre cancion             3:21    │
│    2  Otra cancion               4:05    │
│    3  Cancion tres               2:48    │
│    ...                                   │  ← lista scroll
│                                   [ ▐ ]  │  ← scrollbar
└──────────────────────────────────────────┘  y=240
```

- `[···]` abre sub-vista B (catálogo de playlists)
- `[🔍]` abre teclado del sistema para buscar dentro del playlist
- `[>|]` centra la lista en la canción que se está reproduciendo
- Canción activa: fondo resaltado + icono ▶
- Toque o D-pad en una canción → empieza a reproducir sin salir de la pestaña
- Canciones en favoritos: barra rosa vertical en el borde izquierdo de la fila
- Si se navega a un playlist distinto al que suena → solo cambia la vista, el audio no se interrumpe
- Toque en una canción del nuevo playlist → sí inicia reproducción desde ese playlist

#### Sub-vista B — Catálogo de playlists

```
┌──────────────────────────────────────────┐  y=24
│              Mis Playlists               │
├──────────────────────────────────────────┤
│ [♥] Favoritos              12 canciones  │
│ [🖼] Rock                  34 canciones  │
│ [🖼] Jazz                   8 canciones  │
│    ...                                   │
└──────────────────────────────────────────┘
```

- Lista con icono de playlist + nombre + conteo de canciones
- Toque en un playlist → carga en sub-vista A y la abre
- El playlist que se está reproduciendo se marca visualmente

---

### Pestaña 3 — "Ajustes" `ui_tab_settings.cpp`

```
┌──────────────────────────────────────────┐  y=24
│  ─── Reproduccion ─────────────────────  │
│  Mostrar nombre archivo     [ON / OFF]   │
│  Reanudar al conectar auric.[ON / OFF]   │
│  ─── Ecualizador ───────────────────────  │
│  Preset EQ    [Plano ◄ ► Bajos Agudos]   │
│  ─── Apariencia ───────────────────────  │
│  Editor de tema              [Abrir →]   │
│  ─── Atajos de teclado ────────────────  │
│  L / R          Anterior / Siguiente     │
│  A              Play / Pausa             │
│  B              Volver / salir           │
│  X              Toggle favorito          │
│  ◄ ► (D-pad)    Cambiar pestaña         │
│  ↑ ↓ (D-pad)    Navegar lista           │
│  START          Salir de la app         │
│  SELECT         Abrir editor de tema    │
│  ─── Acerca de ────────────────────────  │
│  MonPlayer3DS v2 · citro2d · devkitARM  │
└──────────────────────────────────────────┘
```

#### Ajustes guardados en `theme.cfg`

| Clave | Tipo | Descripción |
|-------|------|-------------|
| `settings.show_filename` | 0/1 | Mostrar nombre de archivo en lugar de tag ID3 |
| `settings.resume_on_headphone` | 0/1 | Reanudar audio al conectar auriculares |

#### Selector de EQ

Lista visual de presets: Plano, Bajos, Agudos, V-Shape, Clásico, Pop.
Reemplaza el atajo `Y+A` de v1 por una interfaz explícita.

---

## Casos de auriculares (los 6 completos)

| # | Situación | Acción |
|---|-----------|--------|
| 1 | Tapa cerrada + sin auriculares | Pausar |
| 2 | Tapa cerrada + auriculares conectados | Seguir reproduciendo |
| 3 | Tapa cerrada + auriculares → se desconectan | Pausar |
| 4 | Tapa abierta + auriculares → se desconectan | Pausar |
| 5 | Tapa abierta + se conectan auriculares | Si `resume_on_headphone=ON` → reanudar; si OFF → no hacer nada |
| 6 | Tapa cerrada + se conectan auriculares (estaba pausado) | Si `resume_on_headphone=ON` → reanudar; si OFF → no hacer nada |

Los casos 5 y 6 son nuevos respecto a v1. Se activan solo si el usuario habilita la opción en la pestaña de Ajustes.

---

## Atajos de teclado

| Botón | Acción |
|-------|--------|
| `L` | Pista anterior |
| `R` | Pista siguiente |
| `A` | Play/Pausa (pestaña Actual) / Seleccionar (otras pestañas) |
| `B` | Volver sub-vista / salir |
| `X` | Toggle favorito de la canción actual |
| `Y` | Reservado (sin uso definido en v2) |
| `D-pad ←/→` | Cambiar pestaña activa |
| `D-pad ↑/↓` | Navegar lista en pestaña activa |
| `START` | Salir de la app |
| `SELECT` | Abrir editor de tema (atajo rápido) |

---

## Caché de metadatos (`.metacache` v4)

El sistema de caché ya implementado en v1 se reutiliza sin cambios.

**Ruta:** `sdmc:/3ds/MonPlayer3ds/playlists/<nombre>/.metacache`

**Datos guardados por track:** mtime + título + artista + álbum + duración (segundos) + ReplayGain (dB)

**Invalidación automática:**

| Caso | Comportamiento |
|------|---------------|
| Canción nueva | No tiene entrada en caché → se escanea en segundo plano |
| Canción eliminada | `readdir` no la devuelve → no aparece en la lista |
| Canción modificada | `mtime` difiere → cache miss → se re-escanea |

**Optimización:** si todos los tracks tienen datos en caché, la cola de escaneo queda vacía y los hilos de fondo no acceden a la SD.

---

## Formato de archivos en la SD

```
sdmc:/3ds/MonPlayer3ds/
├── playlists/              ← una carpeta = un playlist
│   ├── Rock/
│   │   ├── cancion.mp3
│   │   ├── icon.png        ← icono opcional del playlist
│   │   └── .metacache      ← caché binaria automática
│   └── mi_lista.m3u        ← playlists en formato M3U
├── themes/
│   └── default/
│       └── theme.cfg       ← colores y ajustes
├── favorites.txt           ← base de datos de favoritos
├── history.txt             ← últimas 50 canciones escuchadas
└── session.txt             ← sesión persistente (playlist + posición)
```

---

## Formatos de audio admitidos

| Formato | Extensión |
|---------|-----------|
| MP3 | `.mp3` |
| Ogg Vorbis | `.ogg` |
| Opus | `.opus` |
| FLAC | `.flac` |
| WAV | `.wav` |

---

## Propuestas adicionales para v2

1. **Reanudar al conectar auriculares** — opción en Ajustes (cubre casos 5 y 6)
2. **Selector de EQ visual** — en pestaña Ajustes, reemplaza el atajo de teclado de v1
3. **Indicador de playlist diferente al que suena** — banner en sub-vista A cuando se navega a otro playlist
4. **Historial de reproducción** — sub-vista opcional en pestaña Playlists usando `history.txt` existente
5. **Ordenar playlist** — botón en header de sub-vista A: A→Z, por artista, por duración
6. **Toast notifications** — reutilizados de v1 para confirmar acciones (favorito, operaciones de archivo)
7. **Mini-header en pestaña Actual** — nombre de playlist + X/Y sin cambiar de pestaña

---

## Qué NO se lleva de v1

- Layout de pantalla inferior con columna de playlists + lista de canciones + controles
- Editor de tema integrado en la pantalla del selector
- Pantalla Selector (grid de playlists en pantalla superior) → reemplazada por sub-vista B de pestaña 2
- Atajos `Y+←`, `Y+→`, `Y+↓`, `Y+↑`, `Y+A` → reemplazados por UI explícita
- Botón `>|` en header inferior → equivalente en sub-vista A de pestaña 2
