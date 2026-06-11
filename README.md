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

### Comparativa rápida

| Aspecto | v1 — Clásica | v2 — Pestañas |
|---------|--------------|---------------|
| Pantalla inferior | Columnas: playlists + canciones + controles a la vez | 3 pestañas: Actual / Playlists / Ajustes |
| Navegación principal | Combos `Y + dirección` + foco con D-pad | Pestañas (`D-pad ←/→` o táctil) + botones explícitos |
| Play / Pausa | `A` (contextual) | `A` (pestaña Actual) o botón táctil |
| Favorito | `Y + ↑` | `Y` o botón ♥ |
| Shuffle / Repeat | `Y + ←` / `Y + →` | Botones táctiles `SHF` / `RPT` |
| Ecualizador | Ciclar con `Y + A` | Selector visual en Ajustes |
| Selector de playlists | Pantalla aparte (grid en pantalla superior) | Sub-vista "catálogo" dentro de la pestaña Playlists |
| Renombrar playlist | — | `X` en el catálogo |
| Copiar / mover / eliminar canción | Menú `X` (modal) | Menú contextual (mantener pulsada una canción) |
| Cola de reproducción ("a continuación") | — | `X` sobre una canción, o desde el menú contextual |
| Ordenar la lista | — | Botón `AZ`: Original / Título / Artista / Duración |
| Temporizador de apagado | — | Botón en la pestaña Actual |
| Guardar posición dentro de la canción | — | Opción en Ajustes |
| Reanudar al conectar auriculares | — | Opción en Ajustes |
| Ahorro de batería (tapa cerrada) | Pausa/reproduce según auriculares | + sleep real y clock reducido |
| Ahorro de batería (tapa abierta) | — | Timeout de pantalla: atenuar / apagar / solo inferior / tenue + inferior |
| FPS de la interfaz | 60 fijos | Configurable: 15 / 20 / 30 / 60 |
| Apagar WiFi al iniciar | — | Opción en Ajustes |
| Modo rápido New 3DS (804 MHz) | Siempre activo | Conmutable en Ajustes |
| Carátula pixelada (pixel art) | — | Opción en Ajustes (3 niveles) |
| Letras sincronizadas (.lrc) | — | Botón Letra en la pestaña Actual |
| Buscador de canciones | ✅ (lupa) | ✅ (lupa, con vista de resultados filtrada) |
| Editor de tema | ✅ (`SELECT`) | ✅ (`SELECT` o pestaña Ajustes) |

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
│   │   ├── cancion1.lrc ← letra sincronizada opcional (v2, mismo nombre)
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

Seis presets de ecualización aplicados en tiempo real, sin cortes. El motor es idéntico en ambas versiones; lo único que cambia es cómo se accede:

- **v1**: ciclar con `Y + A` durante la reproducción.
- **v2**: selector visual en la pestaña Ajustes.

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

El motor de reproducción y los sistemas de datos son los mismos en ambas versiones. La tabla marca dónde está disponible cada función:

| Característica | v1 | v2 | Detalle |
|---------------|----|----|---------|
| Gapless playback | ✅ | ✅ | La siguiente pista se pre-carga ~3 s antes para que no haya silencio entre canciones. |
| ReplayGain | ✅ | ✅ | Si la canción tiene etiqueta ReplayGain, la ganancia se aplica para normalizar el volumen entre pistas. |
| Carga asíncrona | ✅ | ✅ | Carátula, metadatos (título/artista/álbum) y duraciones se leen en hilos de fondo sin cortar el audio. |
| Caché de metadatos (`.metacache`) | ✅ | ✅ | Por carpeta: mtime + título + artista + álbum + duración + ReplayGain por track. Si todo está en caché, no se vuelve a tocar la SD. Se invalida si un archivo cambia o desaparece. |
| Sesión persistente (`session.txt`) | ✅ | ✅ | Al salir guarda playlist activo, posición en la lista y orden de shuffle. |
| Restaurar posición dentro de la canción | — | ✅ | Solo v2, como opción en Ajustes (`save_playback_pos`): reanuda el segundo exacto de la última canción. |
| Historial (`history.txt`) | ✅ | ✅ | Cada canción que empieza a sonar se registra (título, artista, ruta). Últimas 50 entradas. En v2 se mantiene en memoria y se vuelca a la SD cada 5 pistas y al salir (menos escrituras = menos batería). |
| Sleep real + clock reducido (tapa cerrada) | — | ✅ | Solo v2 — ver [Comportamiento con tapa y auriculares](#comportamiento-con-tapa-y-auriculares). |
| Timeout de pantalla (tapa abierta) | — | ✅ | Tras N segundos sin tocar nada: atenuar el brillo, apagar ambas pantallas o solo la inferior. Configurable en Ajustes → Energía. |
| Letras sincronizadas (.lrc) | — | ✅ | Vista de letras en la pantalla superior, sincronizada con la posición real del audio. Formato LRC estándar. |
| Cola de reproducción | — | ✅ | "Reproducir a continuación" con `X` o desde el menú contextual; se insertan tras la canción actual y persisten en la sesión. |
| Orden de playlist estable | — | ✅ | Las carpetas conservan el orden conocido entre sesiones (vía `.metacache`); las canciones nuevas (copiadas o añadidas desde el PC) entran al final. |
| Render a fps configurables | — | ✅ | La interfaz se dibuja a 15/20/30/60 fps; la lógica y el input siguen a 60 Hz, así que el táctil responde igual. Menos fps = menos GPU = más batería. |
| Apagar WiFi | — | ✅ | Desactiva la radio WiFi al iniciar (mismo interruptor que el menú HOME; persiste al salir). |
| Carátula pixelada | — | ✅ | Reduce la carátula a una rejilla de 60/45/30 px (box filter) y la escala en GPU con nearest-neighbor: pixel art nítido, sin coste extra. |

## Comportamiento con tapa y auriculares

La lógica base es la misma; v2 añade ahorro de batería y reanudación configurable.

| Situación | v1 | v2 |
|-----------|----|----|
| Tapa cerrada + sin auriculares | Pausa | Pausa **+ sleep real de hardware** (gran ahorro de batería) |
| Tapa cerrada + con auriculares | Sigue sonando (modo background) | Sigue sonando, **con el clock reducido** (268 MHz; MP3 va sobrado) |
| Auriculares se desconectan (tapa abierta o cerrada) | Pausa | Pausa |
| Se conectan auriculares | Sin acción automática | Reanuda si `resume_on_headphone` está activado en Ajustes |
| Auriculares conectados | Icono en la barra de estado | Icono en la barra de estado |

**Detalle del ahorro en v2** (no existe en v1):

- **Sleep real con la tapa cerrada**: si nada suena y no hay auriculares, la consola entra en suspensión de hardware real en vez de seguir girando el bucle. Con auriculares sonando no se suspende, para no cortar la música.
- **Clock reducido con la tapa cerrada**: en New 3DS se baja a velocidad estándar en lugar de mantener el modo 804 MHz/L2.
- **Compromiso**: mientras la consola duerme de verdad (sin auriculares), conectar auriculares no la despierta hasta abrir la tapa.

**Timeout de pantalla con la tapa abierta** (v2, Ajustes → Energía):

Tras el tiempo configurado sin tocar nada (10 s – 5 min, o Nunca), se aplica el modo de ahorro elegido:

| Modo | Qué hace |
|------|----------|
| **Atenuar** | Baja ambas pantallas al brillo mínimo del backlight. Al despertar restaura el brillo exacto (New 3DS) o el nivel 3 del menú HOME (Old 3DS, donde el brillo no es legible). |
| **Apagar** | Apaga la retroiluminación de ambas pantallas y entra en el mismo régimen de bajo consumo que la tapa cerrada (sin render, clock bajo, hilos de SD aparcados). La música sigue. |
| **Solo inferior** | Apaga solo la pantalla táctil; arriba se sigue viendo carátula y progreso. La GPU deja de dibujar la pantalla apagada. |
| **Tenue + inferior** | Combinación de los dos anteriores: la superior se atenúa al mínimo (la carátula se sigue viendo) y la táctil se apaga del todo. El segundo modo que más ahorra, sin quedarte a oscuras. |

Comportamiento al despertar: cualquier botón o toque reenciende la pantalla y **se consume** (no ejecuta acciones sobre la UI invisible). `L`/`R` son controles "a ciegas": cambian de canción sin encender la pantalla. `START` con pantalla apagada despierta en vez de salir. Abrir la tapa siempre despierta. El temporizador de apagado sigue contando en todos los modos.

## Editor de tema

Mismo editor en ambas versiones. **Acceso:** v1 → `SELECT` desde el selector de playlists; v2 → `SELECT` en cualquier pestaña, o desde la pestaña Ajustes. Permite personalizar los colores de la interfaz:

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
│  [🌙 Temporizador]  [≡ Letra] [♥ Favorito] │  ← 3 botones
└────────────────────────────────────────────┘  y=240
```

- **6 botones de control**: Shuffle, Anterior, Play/Pausa, Detener, Siguiente, Repeat (Off → All → One). Resaltan según estado.
- **Seek bar interactiva**: arrastre táctil para buscar posición.
- **Botón Temporizador** (izquierda): cicla el apagado automático 0 → 15 → 30 → 45 → 60 min. Muestra los minutos restantes.
- **Botón Letra** (centro): alterna la vista de letras sincronizadas en la pantalla superior (ver abajo).
- **Botón Favorito** (derecha): marca/desmarca la canción actual; cambia de color según estado.
- **Mini-header**: nombre del playlist + posición `X/Y`. Tocar → va a la pestaña Playlists.

### Letras sincronizadas (.lrc)

Coloca junto a cada canción un archivo **`.lrc` con el mismo nombre** (`cancion.mp3` → `cancion.lrc`) en formato LRC estándar (`[mm:ss.xx]Texto`; se admiten varios timestamps por línea y el tag `[offset:ms]`). Al activar el botón Letra, la pantalla superior cambia a:

```
┌─────────────────────────────────────────────────┐
│ 🎧              15/12  12:34            🔋 85%   │  ← status bar
│  Nombre cancion                          ┌────┐ │
│  Artista                                 │COVER│ │  ← portada mini (44px)
│                                          └────┘ │
│              linea que ya paso (tenue)          │
│           LINEA QUE ESTA SONANDO                │  ← opacidad completa
│             linea siguiente (tenue)             │
│                                                 │
│  0:42  ═══════════════════░░░░░░░░░░░  3:21     │  ← barra de progreso
└─────────────────────────────────────────────────┘
```

- La línea actual se sincroniza con la posición real del audio (los seeks la actualizan al instante); las líneas muy largas se encogen para caber.
- Si la canción no tiene `.lrc`, se muestra "No hay letra para esta canción".
- La vista persiste al cambiar de canción (carga la letra de la nueva automáticamente) y combina bien con el modo de ahorro "Solo inferior" o "Tenue + inferior".

**De dónde sacar los `.lrc`**: [lrclib.net](https://lrclib.net) (base de datos libre, descarga directa, sin registro) para canciones sueltas, o **LRCGET** (app open source de escritorio) para descargar en lote los `.lrc` de una carpeta de música entera con el nombre correcto. Busca siempre letras "synced"/"synchronized" — las "plain" no llevan timestamps y se ignoran. Para crear una a mano: LRC Maker (web). UTF-8 con o sin BOM, tildes incluidas.

### Pestaña "Playlists"

Dos sub-vistas que se alternan.

**Sub-vista A — Canciones del playlist actual**

```
┌──────────────────────────────────────────┐  y=24
│ [···]  Nombre playlist     [AZ] [🔍] [>|] │  ← header
│ ▶  1  Nombre cancion             3:21    │
│    2  Otra cancion               4:05    │  ← lista scroll
│                                   [ ▐ ]  │  ← scrollbar
└──────────────────────────────────────────┘  y=240
```

- `[···]` abre el catálogo de playlists (sub-vista B); `[AZ]` cicla el orden de la lista; `[🔍]` busca dentro del playlist; `[>|]` centra la canción que suena.
- Canción activa: fondo resaltado + icono ▶. Canciones en favoritos: barra rosa vertical a la izquierda.
- Tocar o `A` en una canción → reproduce. `Y` → marca/desmarca esa canción como favorita. `X` → la encola para reproducirse a continuación.
- **Mantener pulsada una canción** (~0,5 s) abre su menú contextual: Reproducir a continuación / Copiar a otro playlist / Mover a otro playlist / Eliminar de la SD (con confirmación) / Cancelar.
- Si se navega a un playlist distinto al que suena, solo cambia la vista; el audio no se interrumpe hasta que se toca una canción.

**Cola de reproducción**: `X` (o la primera opción del menú) inserta la canción justo después de la actual en el orden de reproducción; varias seguidas se apilan en el orden en que se encolan. La lista visible no se reordena. Solo funciona sobre el playlist en reproducción.

**Ordenar** (`[AZ]`): cicla Original → Título → Artista → Duración. Si el playlist visible es el que suena, el orden de reproducción también cambia (la canción actual sigue sonando). Ordenar desactiva el shuffle, y activar shuffle vuelve a "Original".

**Copiar / Mover / Eliminar**: la copia se verifica por tamaño antes de dar por buena (al mover, el origen solo se borra si el destino quedó bien escrito). Los favoritos siguen a la canción al moverla y se limpian al eliminarla. Si la canción afectada es la que suena, se detiene y se reanuda con la siguiente; durante una copia la música solo se pausa un momento y continúa donde estaba. Mientras se copia/mueve se muestra una **barra de progreso** con el nombre del archivo, y la canción **se añade al final** del playlist destino (el orden de cada playlist es estable entre sesiones: lo nuevo siempre entra al final).

**Buscador** (`[🔍]`): abre el teclado del sistema y filtra la lista para mostrar **solo las coincidencias** (título, artista, álbum y nombre de archivo, sin distinguir mayúsculas). El encabezado muestra la búsqueda y el número de resultados; cada canción conserva su número original en el playlist. Dentro de los resultados funciona todo igual (tocar/`A` reproduce, `Y` favorito, scroll). Para salir: `B`, tocar de nuevo `[🔍]`, o `[···]`. Al cambiar de playlist la búsqueda se descarta.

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
- **Energía**: timeout de pantalla (Nunca / 10 s / 30 s / 1 min / 2 min / 5 min), modo de ahorro (Atenuar / Apagar / Solo inferior / Tenue + inferior), apagar WiFi al iniciar, modo rápido New 3DS (804 MHz) y FPS de la interfaz (15 / 20 / 30 / 60).
- **Ecualizador**: selector visual de presets (reemplaza el `Y+A` de v1).
- **Apariencia**: carátula pixelada (No / Suave 60 px / Media 45 px / Retro 30 px) y abrir el editor de tema.
- **Atajos** y **Acerca de**: referencia rápida e info de la app.

Todos los cambios se aplican al instante (sin reiniciar) y se guardan en `theme.cfg`:

| Clave | Descripción |
|-------|-------------|
| `settings.show_filename` | Mostrar nombre de archivo en lugar de tag ID3 |
| `settings.resume_on_headphone` | Reanudar audio al conectar auriculares |
| `settings.save_playback_pos` | Guardar y restaurar la posición dentro de la canción |
| `settings.screen_timeout` | Segundos de inactividad antes del ahorro de pantalla (0 = nunca) |
| `settings.screen_off_mode` | 0 = atenuar · 1 = apagar ambas · 2 = apagar solo la inferior · 3 = superior tenue + inferior apagada |
| `settings.wifi_off` | Desactivar la radio WiFi al iniciar la app |
| `settings.speedup` | Modo rápido de New 3DS (804 MHz + L2) con la tapa abierta |
| `settings.fps` | FPS de la interfaz: 15, 20, 30 o 60 |
| `settings.pixel_cover` | Carátula pixelada: 0 = off, o lado de la rejilla (60 / 45 / 30) |

Los valores fuera de rango (p. ej. un `theme.cfg` editado a mano) se corrigen automáticamente al cargar.

## Controles físicos (v2)

| Botón | Acción |
|-------|--------|
| `L` | Pista anterior (incluso con la tapa cerrada o la pantalla apagada, sin encenderla) |
| `R` | Pista siguiente (incluso con la tapa cerrada o la pantalla apagada, sin encenderla) |
| `A` | Pestaña Actual: Play/Pausa · Listas: seleccionar/reproducir/abrir |
| `B` | Volver de sub-vista (catálogo ↔ canciones) · cerrar la búsqueda · cerrar el menú de canción |
| `X` | Lista de canciones: encolar "a continuación" · Catálogo: renombrar el seleccionado |
| `Y` | Marcar/desmarcar favorito (canción actual en Actual, o canción seleccionada en la lista) |
| `D-pad ←/→` | Cambiar pestaña activa |
| `D-pad ↑/↓` | Navegar la lista de la pestaña activa |
| `START` | Salir de la aplicación (con la pantalla apagada por inactividad, solo la despierta) |
| `SELECT` | Abrir editor de tema (atajo rápido) |

Con la pantalla apagada por el timeout de Energía, cualquier botón o toque (salvo `L`/`R`) la reenciende sin ejecutar nada más.

## Controles táctiles (v2)

| Zona | Acción |
|------|--------|
| Tap en el tab bar | Cambiar de pestaña |
| Botones de la pestaña Actual | Shuffle / Prev / Play-Pausa / Stop / Next / Repeat |
| Arrastrar seek bar | Buscar posición en la canción |
| Tap en Temporizador / Letra / Favorito | Ciclar apagado automático / vista de letras / marcar favorito |
| Tap o arrastrar listas | Reproducir/abrir, o scroll con inercia |
| Mantener pulsada una canción (~0,5 s) | Abrir el menú contextual (cola / copiar / mover / eliminar) |
| Tap en scrollbar | Salto instantáneo |
| `[···]` / `[AZ]` / `[🔍]` / `[>|]` (header) | Catálogo / ciclar orden / buscar (toggle) / centrar canción actual |
