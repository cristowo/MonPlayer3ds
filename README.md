# MonPlayer3ds

Reproductor de música homebrew para Nintendo 3DS, construido con citro2d / citro3d y devkitARM.

---

## Versiones

El proyecto tiene dos interfaces que comparten el mismo motor de audio y los mismos sistemas de datos (playlists, favoritos, caché de metadatos, temas):

| Versión | Carpeta | Interfaz | Estado |
|---------|---------|----------|--------|
| **v1 — Clásica** | `monplayer3dsv1/` | Pantalla inferior con columna de playlists + lista de canciones + barra de controles. Atajos `Y + dirección`. | Estable |
| **v2 — Pestañas** | `monplayer3dsv2/` | Pantalla inferior con 3 pestañas (Actual / Playlists / Ajustes). Controles explícitos, sin combos `Y+`. | En desarrollo activo |

Ambas viven en su propia carpeta dentro del repo y comparten el mismo motor de audio y los mismos sistemas de datos.

Las secciones **"Común a ambas versiones"** aplican a las dos. Después hay una sección por versión con sus pantallas y controles propios.

---

# Común a ambas versiones

## Requisitos

- Nintendo 3DS / 2DS / New 3DS (cualquier variante)
- Homebrew Launcher o Luma3DS (CFW)
- Tarjeta SD con la estructura de carpetas descrita abajo

## Estructura de archivos en la SD

```
sdmc:/3ds/MonPlayer3ds/
├── playlists/          ← carpetas de música (una carpeta = un playlist)
│   ├── Rock/
│   │   ├── cancion1.mp3
│   │   ├── cancion2.flac
│   │   ├── cover.png   ← icono opcional del playlist
│   │   └── .metacache  ← caché binaria automática de metadatos
│   ├── Jazz/
│   │   └── ...
│   └── mi_lista.m3u    ← playlist M3U (alternativa a carpeta)
├── themes/             ← archivos de tema de colores (.cfg)
│   └── default/theme.cfg
├── icons/              ← iconos de la UI (PNG, incluidos con la app)
├── favorites.txt       ← base de datos de favoritos (generado automáticamente)
├── history.txt         ← historial de reproducción, últimas 50 entradas
└── session.txt         ← sesión persistente (generado automáticamente)
```

### Formatos de audio admitidos

| Formato | Extensión |
|---------|-----------|
| MP3     | `.mp3`    |
| Ogg Vorbis | `.ogg` |
| Opus    | `.opus`   |
| FLAC    | `.flac`   |
| WAV     | `.wav`    |

### Playlists

- **Por carpeta**: cada subcarpeta dentro de `playlists/` se detecta automáticamente como un playlist. Las canciones que contiene son sus pistas.
- **Por M3U**: archivos `.m3u` dentro de `playlists/` generan playlists con rutas absolutas o relativas.
- **Favoritos**: playlist virtual que se construye a partir de las canciones marcadas con Me gusta. Siempre aparece primero en el selector.

### Icono de playlist

Coloca un archivo PNG llamado `cover.png` (u otro nombre de imagen) dentro de la carpeta del playlist para que aparezca como icono en el selector y en la lista de playlists.

## Ecualizador

Seis presets de ecualización aplicados en tiempo real, sin cortes. En v1 se ciclan con `Y + A`; en v2 hay un selector visual en la pestaña Ajustes.

| Preset | Descripción | Bandas (60 Hz, 250 Hz, 1 kHz, 4 kHz, 12 kHz) |
|--------|-------------|-----------------------------------------------|
| Plano    | Sin modificación | 0, 0, 0, 0, 0 dB |
| Bajos    | Realza graves | +6, +4, 0, −1, −2 dB |
| Agudos   | Realza agudos | −2, 0, 0, +3, +6 dB |
| V-Shape  | Graves y agudos | +4, +2, −2, +2, +4 dB |
| Clásico  | Suave calor | +3, +2, 0, 0, +2 dB |
| Pop      | Medios realzados | −1, +3, +6, +3, −1 dB |

El preset activo se muestra en la barra de estado superior (si no es Plano).

## Características técnicas

- **Gapless playback**: la siguiente pista se pre-carga cuando quedan ~3 segundos para que no haya silencio entre canciones.
- **ReplayGain**: si la canción tiene etiqueta ReplayGain, la ganancia se aplica automáticamente para normalizar el volumen entre pistas.
- **Carga asíncrona**: carátula, metadatos (título/artista/álbum) y duraciones se leen en hilos de fondo sin interrumpir la reproducción.
- **Caché de metadatos** (`.metacache`): por cada carpeta se guarda mtime + título + artista + álbum + duración + ReplayGain de cada track. Si todos los tracks están en caché, los hilos de fondo no vuelven a acceder a la SD. Se invalida automáticamente si un archivo cambia (mtime distinto) o desaparece.
- **Sesión persistente** (`session.txt`): al salir se guarda el playlist activo, la posición en la lista y el orden de shuffle. (v2 puede además restaurar la posición dentro de la canción si se activa en Ajustes.)
- **Historial** (`history.txt`): cada canción que empieza a sonar se registra con título, artista y ruta. Se conservan las últimas 50 entradas.

## Comportamiento con tapa y auriculares

| Situación | Acción |
|-----------|--------|
| Tapa cerrada + sin auriculares | Pausa automática |
| Tapa cerrada + auriculares conectados | Continúa reproduciendo (modo background) |
| Auriculares se desconectan (tapa abierta o cerrada) | Pausa automática |
| Auriculares conectados | Aparece el icono de auriculares en la barra de estado |

**Solo en v2** (configurable / mejorado):

- **Reanudar al conectar auriculares**: si está activado en Ajustes, al conectar auriculares se reanuda la reproducción (tapa abierta o cerrada).
- **Sleep real con la tapa cerrada**: si nada suena y no hay auriculares, la consola entra en suspensión de hardware real (gran ahorro de batería) en vez de seguir el bucle. Con auriculares sonando no se suspende, para no cortar la música.
- **Clock reducido con la tapa cerrada**: en New 3DS se baja a velocidad estándar (el decodificado MP3 va sobrado) en lugar de mantener el modo 804 MHz/L2.

## Editor de tema

Accesible con `SELECT`. Permite personalizar los colores de la interfaz:

| Clave | Descripción |
|-------|-------------|
| `color.bg_top` | Fondo pantalla superior |
| `color.bg_bottom` | Fondo pantalla inferior |
| `color.text` | Texto principal |
| `color.text_dim` | Texto secundario / atenuado |
| `color.accent` | Color de acento (botones activos, barra de progreso, etc.) |
| `color.progress` | Color de la barra de progreso |
| `color.panel` | Fondo de paneles y header |
| `color.separator` | Líneas separadoras y tracks de scrollbar |
| `color.row_active` | Fondo de la fila de canción activa |
| `color.button` | Fondo de botones inactivos |

Los temas se guardan en `sdmc:/3ds/MonPlayer3ds/themes/` como archivos `.cfg`. También se pueden configurar `layout.cover_size` y `layout.cover_radius` para el tamaño y radio de esquinas de la carátula.

## Construcción

El proyecto usa devkitARM con las librerías estándar de 3DS homebrew.

```bash
# v1
cd monplayer3dsv1 && make

# v2
cd monplayer3dsv2 && make
```

Requiere: `devkitARM`, `libctru`, `citro2d`, `citro3d`, `mpg123`, `libogg`, `libvorbis`, `libopus`, `libFLAC`.

## Licencia

Proyecto personal de homebrew. Uso y modificación libres.

---

# v1 — Interfaz clásica

La 3DS usa las dos pantallas simultáneamente.

## Pantallas

### Pantalla superior (400×240) — información de reproducción

- **Barra de estado** (franja superior):
  - Izquierda: icono de Shuffle (si activo), icono de Repeat (si activo), preset de EQ (si no es Plano), icono de auriculares (solo cuando están conectados)
  - Derecha: hora, fecha, icono de batería + porcentaje
- **Zona izquierda** (~42% del ancho): carátula de la canción actual con esquinas redondeadas. Si la canción no tiene carátula embebida, muestra la imagen por defecto. Carga asíncrona.
- **Zona derecha**: visualizador de 20 barras animadas, seguido de título (marquee si es largo), artista, álbum, formato y bitrate (ej. `MP3 • 320 kbps`), y barra de progreso con tiempo transcurrido y duración total.
- **Franja inferior**: recordatorio de atajos clave (`Y+↑ Me gusta`, `X opciones canción`, `Y+↓ ocultar Playlists`).

### Pantalla inferior (320×240) — control e interfaz táctil

- **Header**: etiqueta "Playlists" (izq.), nombre del playlist activo + posición (X/Y), botón de búsqueda (lupa), botón saltar a canción actual (`>|`).
- **Columna izquierda** (ocultable): lista de playlists con icono, nombre y conteo de canciones. Scrollbar lateral. La playlist activa se resalta.
- **Columna derecha**: lista de canciones de la playlist abierta. Número de orden (o icono play si suena), título, duración. Las canciones en favoritos tienen una barra rosada vertical.
- **Barra de seek interactiva**: tiempo actual (izq.) y duración total (der.). Arrastrable con el stylus.
- **Barra de controles** (zona inferior): cinco botones táctiles con indicador de estado activo.

## Controles físicos

### Reproductor

| Botón | Acción |
|-------|--------|
| `L` | Pista anterior |
| `R` | Pista siguiente |
| `A` | Play / Pausa (si el cursor está en la canción actual) o reproducir canción del cursor |
| `A` (foco playlists) | Abrir playlist seleccionado |
| `B` | Volver al selector de playlists |
| `X` | Abrir menú de opciones de la canción bajo el cursor |
| `D-pad ←` | Mover foco a la columna de playlists |
| `D-pad →` | Mover foco a la columna de canciones |
| `D-pad ↑ / ↓` | Navegar en la lista con foco |
| `Y + ↑` | Me gusta / Quitar me gusta de la canción actual |
| `Y + ←` | Activar / Desactivar shuffle |
| `Y + →` | Cambiar modo repeat: Off → Todo → Una → Off |
| `Y + ↓` | Mostrar / Ocultar columna de playlists |
| `Y + A` | Ciclar preset de ecualizador |
| `START` | Salir de la aplicación |

### Selector de playlists

| Botón | Acción |
|-------|--------|
| `D-pad` | Navegar el grid de playlists |
| `A` | Abrir playlist seleccionado e ir al reproductor |
| `SELECT` | Abrir editor de tema de colores |
| `START` | Salir de la aplicación |

## Controles táctiles (stylus)

| Zona | Acción |
|------|--------|
| Tap en canción de la lista | Reproducir esa canción |
| Tap en playlist de la columna | Abrir ese playlist |
| Arrastrar lista | Scroll con inercia |
| Tap en scrollbar | Salto instantáneo a esa posición |
| Arrastrar seek bar | Buscar posición en la canción |
| Tap en botones (Shuffle / Anterior / Play-Pausa / Siguiente / Repeat) | Acción correspondiente |
| Tap en `>|` (header) | Centrar la canción actual en la lista |
| Tap en lupa (header) | Abrir buscador de canciones (teclado del sistema) |

## Menú de opciones de canción (`X`)

| Opción | Descripción |
|--------|-------------|
| Agregar / Quitar de Favoritos | Alterna el estado de me gusta de esa canción |
| Copiar a otro playlist | Copia el archivo de audio a la carpeta de otro playlist |
| Mover a otro playlist | Mueve el archivo (copia + elimina origen) |
| Eliminar del playlist | Elimina el archivo de audio de la SD |
| Cancelar | Cierra el menú sin hacer nada |

Las operaciones de archivo muestran una pantalla de carga y emiten un aviso (toast) con el resultado.

## Buscador de canciones

Botón de lupa en el header. Abre el teclado del sistema; filtra por título, artista y álbum (sin distinción de mayúsculas). Los resultados se muestran en un modal con scroll; al seleccionar una canción se salta a ella y comienza la reproducción.

---

# v2 — Interfaz de pestañas

Carpeta `monplayer3dsv2/`. Mantiene el motor de audio y los sistemas de datos de v1 (reutiliza tal cual `audio`, `metadata`, `playlist`, `playlist_catalog`, `favorites`, `theme`, `image_loader`, `ui_common`), con una pantalla inferior reorganizada en 3 pestañas y controles explícitos.

## Pantalla superior (400×240)

```
┌─────────────────────────────────────────────────┐  y=0
│ 🎧            15/12   12:34         🔋 85%       │   ← status bar (14px)
├────────────────────┬────────────────────────────┤  y=14
│                    │  Nombre cancion             │
│    [CARATULA]      │  Artista                    │
│    ~190×190px      │  Album                      │
│    redondeada      │  ▁▃▅▇▅▃▁▃▅  (barras)        │
│                    │  0:42 ▓▓▓░░░░░ 3:21 (visual)│
└────────────────────┴────────────────────────────┘  y=240
```

- **Status bar**: auriculares (solo si conectados), fecha/hora, batería + porcentaje.
- **Izquierda**: carátula redondeada (o imagen default), con corazón en la esquina si la canción está en favoritos. Carga asíncrona.
- **Derecha**: título (marquee), artista (color acento), álbum, formato + kbps, visualizador de 20 barras y barra de progreso visual (no interactiva — la versión arrastrable está en la pestaña Actual).

## Pantalla inferior — 3 pestañas

```
┌──────────────┬──────────────┬──────────────┐  y=0
│   Actual     │  Playlists   │   Ajustes    │   ← tab bar (24px)
├──────────────┴──────────────┴──────────────┤  y=24
│           contenido de la pestaña          │
└────────────────────────────────────────────┘  y=240
```

Cambio de pestaña: toque en el tab bar o `D-pad ←/→`.

### Pestaña "Actual"

```
┌────────────────────────────────────────────┐  y=24
│  [nombre playlist]                  X / Y  │  ← mini-header
│  [SHF]  [PREV]  [▶/⏸]  [⏹]  [NEXT]  [RPT] │  ← 6 botones
│  0:42 ══════════════░░░░░░░ 3:21    ←drag  │  ← seek bar interactiva
│  [🌙 Temporizador]            [♥ Favorito] │  ← 2 botones
└────────────────────────────────────────────┘  y=240
```

- **6 botones de control**: Shuffle, Anterior, Play/Pausa, Detener, Siguiente, Repeat (Off → All → One). Resaltan según estado.
- **Seek bar interactiva**: arrastre táctil para buscar posición.
- **Botón Temporizador** (izquierda): cicla el apagado automático 0 → 15 → 30 → 45 → 60 min. Muestra los minutos restantes.
- **Botón Favorito** (derecha): marca/desmarca la canción actual; cambia de color según estado.
- **Mini-header**: nombre del playlist + posición `X/Y`. Tocar → va a la pestaña Playlists.

### Pestaña "Playlists"

Dos sub-vistas que se alternan.

**Sub-vista A — Canciones del playlist actual**

```
┌──────────────────────────────────────────┐  y=24
│ [···]  Nombre playlist          [🔍] [>|] │  ← header
│ ▶  1  Nombre cancion             3:21    │
│    2  Otra cancion               4:05    │  ← lista scroll
│                                   [ ▐ ]  │  ← scrollbar
└──────────────────────────────────────────┘  y=240
```

- `[···]` abre el catálogo de playlists (sub-vista B); `[🔍]` busca dentro del playlist; `[>|]` centra la canción que suena.
- Canción activa: fondo resaltado + icono ▶. Canciones en favoritos: barra rosa vertical a la izquierda.
- Tocar o `A` en una canción → reproduce. `Y` → marca/desmarca esa canción como favorita.
- Si se navega a un playlist distinto al que suena, solo cambia la vista; el audio no se interrumpe hasta que se toca una canción.

**Sub-vista B — Catálogo de playlists**

```
┌──────────────────────────────────────────┐  y=24
│              Mis Playlists               │
│ [♥] Favoritos              12 canciones  │
│ [🖼] Rock                  34 canciones  │
└──────────────────────────────────────────┘
```

- Icono + nombre + conteo. Tocar o `A` → abre el playlist. `X` → renombrar la carpeta del playlist (teclado del sistema). El playlist en reproducción se marca.

### Pestaña "Ajustes"

- **Reproducción**: mostrar nombre de archivo en vez de tag, reanudar al conectar auriculares, guardar posición de reproducción.
- **Ecualizador**: selector visual de presets (reemplaza el `Y+A` de v1).
- **Apariencia**: abrir el editor de tema.
- **Atajos** y **Acerca de**: referencia rápida e info de la app.

Ajustes guardados en `theme.cfg`:

| Clave | Descripción |
|-------|-------------|
| `settings.show_filename` | Mostrar nombre de archivo en lugar de tag ID3 |
| `settings.resume_on_headphone` | Reanudar audio al conectar auriculares |
| `settings.save_playback_pos` | Guardar y restaurar la posición dentro de la canción |

## Controles físicos (v2)

| Botón | Acción |
|-------|--------|
| `L` | Pista anterior (incluso con la tapa cerrada) |
| `R` | Pista siguiente (incluso con la tapa cerrada) |
| `A` | Pestaña Actual: Play/Pausa · Listas: seleccionar/reproducir/abrir |
| `B` | Volver de sub-vista (catálogo ↔ canciones) |
| `X` | Catálogo de playlists: renombrar el seleccionado |
| `Y` | Marcar/desmarcar favorito (canción actual en Actual, o canción seleccionada en la lista) |
| `D-pad ←/→` | Cambiar pestaña activa |
| `D-pad ↑/↓` | Navegar la lista de la pestaña activa |
| `START` | Salir de la aplicación |
| `SELECT` | Abrir editor de tema (atajo rápido) |

## Controles táctiles (v2)

| Zona | Acción |
|------|--------|
| Tap en el tab bar | Cambiar de pestaña |
| Botones de la pestaña Actual | Shuffle / Prev / Play-Pausa / Stop / Next / Repeat |
| Arrastrar seek bar | Buscar posición en la canción |
| Tap en Temporizador / Favorito | Ciclar apagado automático / marcar favorito |
| Tap o arrastrar listas | Reproducir/abrir, o scroll con inercia |
| Tap en scrollbar | Salto instantáneo |
| `[···]` / `[🔍]` / `[>|]` (header) | Catálogo / buscar / centrar canción actual |
