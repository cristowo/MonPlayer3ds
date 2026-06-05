# MonPlayer3ds

Reproductor de música homebrew para Nintendo 3DS, construido con citro2d / citro3d y devkitARM.

---

## Requisitos

- Nintendo 3DS / 2DS / New 3DS (cualquier variante)
- Homebrew Launcher o Luma3DS (CFW)
- Tarjeta SD con estructura de carpetas descrita a continuación

---

## Estructura de archivos en la SD

```
sdmc:/3ds/MonPlayer3ds/
├── playlists/          ← carpetas de música (una carpeta = un playlist)
│   ├── Rock/
│   │   ├── cancion1.mp3
│   │   ├── cancion2.flac
│   │   └── cover.png   ← icono opcional del playlist
│   ├── Jazz/
│   │   └── ...
│   └── mi_lista.m3u    ← playlist M3U (alternativa a carpeta)
├── themes/             ← archivos de tema de colores (.cfg)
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

Coloca un archivo PNG llamado `cover.png` (u otro nombre de imagen) dentro de la carpeta del playlist para que aparezca como icono en el grid del selector y en la columna de playlists.

---

## Pantallas

La 3DS usa las dos pantallas simultáneamente.

### Pantalla superior (400×240) — información de reproducción

- **Barra de estado** (franja superior):
  - Izquierda: icono de Shuffle (si activo), icono de Repeat (si activo), preset de EQ (si no es Plano), icono de auriculares (solo cuando están conectados)
  - Derecha: hora, fecha, icono de batería + porcentaje

- **Zona izquierda** (~42% del ancho): carátula de la canción actual con esquinas redondeadas. Si la canción no tiene carátula embebida, muestra la imagen por defecto. La carga es asíncrona (no bloquea la UI).

- **Zona derecha**: visualizador de audio de 20 barras animadas, seguido de:
  - Título (texto en marquee si es largo)
  - Artista
  - Álbum
  - Formato y bitrate (ej. `MP3 • 320 kbps`)
  - Barra de progreso con tiempo transcurrido y duración total

- **Franja inferior**: recordatorio de atajos clave (`Y+↑ Me gusta`, `X opciones canción`, `Y+↓ ocultar Playlists`)

### Pantalla inferior (320×240) — control e interfaz táctil

- **Header**: etiqueta "Playlists" (izq.), nombre del playlist activo + posición actual (X/Y), botón de búsqueda (lupa), botón saltar a canción actual (`>|`)

- **Columna izquierda** (ocultable): lista de playlists con icono, nombre y conteo de canciones. Scrollbar lateral. La playlist activa se resalta.

- **Columna derecha**: lista de canciones de la playlist abierta. Muestra número de orden (o icono play si está sonando), título, duración. Las canciones en favoritos tienen una barra rosada vertical. La canción en reproducción se resalta.

- **Barra de seek interactiva**: muestra tiempo actual (izq.) y duración total (der.). Se puede arrastrar con el stylus para saltar a cualquier posición.

- **Barra de controles** (zona inferior, al ras de la pantalla): cinco botones táctiles con indicador visual de estado activo.

---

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
| `Y + →` | Cambiar modo repeat: Desactivado → Todo → Una → Desactivado |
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

---

## Controles táctiles (stylus)

| Zona | Acción |
|------|--------|
| Tap en canción de la lista | Reproducir esa canción |
| Tap en playlist de la columna | Abrir ese playlist |
| Arrastrar lista | Scroll con inercia (desliza y suelta para continuar) |
| Tap en scrollbar | Salto instantáneo a esa posición |
| Arrastrar seek bar | Buscar posición en la canción |
| Tap en botón Shuffle | Activar / Desactivar shuffle |
| Tap en botón Anterior | Pista anterior |
| Tap en botón Play/Pausa | Alternar reproducción |
| Tap en botón Siguiente | Pista siguiente |
| Tap en botón Repeat | Ciclar modo repeat |
| Tap en `>|` (header) | Hacer scroll para centrar la canción actual en la lista |
| Tap en lupa (header) | Abrir buscador de canciones (teclado del sistema) |

---

## Menú de opciones de canción (`X`)

Al pulsar `X` con el cursor sobre una canción (o desde el toque táctil), se abre un modal con las siguientes opciones:

| Opción | Descripción |
|--------|-------------|
| Agregar / Quitar de Favoritos | Alterna el estado de me gusta de esa canción |
| Copiar a otro playlist | Copia el archivo de audio a la carpeta de otro playlist |
| Mover a otro playlist | Mueve el archivo (copia + elimina origen) |
| Eliminar del playlist | Elimina el archivo de audio de la SD |
| Cancelar | Cierra el menú sin hacer nada |

Las operaciones de archivo muestran una pantalla de carga mientras se ejecutan y emiten un aviso (toast) con el resultado al terminar.

---

## Buscador de canciones

Accesible con el botón de lupa en el header o tocando su zona táctil. Abre el teclado del sistema para escribir un término. La búsqueda filtra por título, artista y álbum (sin distinción de mayúsculas). Los resultados se muestran en un modal con scroll; al seleccionar una canción se salta directamente a ella y comienza la reproducción.

---

## Ecualizador

Se cicla con `Y + A` durante la reproducción. Los presets disponibles son:

| Preset | Descripción | Bandas (60 Hz, 250 Hz, 1 kHz, 4 kHz, 12 kHz) |
|--------|-------------|-----------------------------------------------|
| Plano    | Sin modificación | 0, 0, 0, 0, 0 dB |
| Bajos    | Realza graves | +6, +4, 0, −1, −2 dB |
| Agudos   | Realza agudos | −2, 0, 0, +3, +6 dB |
| V-Shape  | Graves y agudos | +4, +2, −2, +2, +4 dB |
| Clásico  | Suave calor | +3, +2, 0, 0, +2 dB |
| Pop      | Medios realzados | −1, +3, +6, +3, −1 dB |

El preset activo se muestra en la barra de estado superior (si no es Plano). El cambio es en tiempo real sin cortes.

---

## Características técnicas

### Reproducción

- **Gapless playback**: la siguiente pista se pre-carga cuando quedan ~3 segundos para que no haya silencio entre canciones.
- **ReplayGain**: si la canción tiene etiqueta ReplayGain, la ganancia se aplica automáticamente para normalizar el volumen entre pistas.
- **Carga asíncrona**: la carátula, los metadatos (título/artista/álbum) y las duraciones se leen en hilos de fondo sin interrumpir la reproducción.

### Comportamiento con tapa y auriculares

- **Tapa cerrada sin auriculares**: pausa automática la reproducción.
- **Tapa cerrada con auriculares**: continúa reproduciendo (modo background).
- **Auriculares desconectados** (tapa abierta o cerrada): pausa automática.
- **Auriculares conectados**: el icono de auriculares aparece en la barra de estado superior.

### Sesión persistente

Al salir de la aplicación se guarda automáticamente el estado actual (playlist activo, posición en la lista, orden de shuffle). Al volver a abrir la app, el playlist se recuerda pero la navegación empieza en el selector, no en el reproductor.

### Historial

Cada vez que comienza a sonar una canción, se registra en `history.txt` con título, artista y ruta. Se conservan las últimas 50 entradas.

---

## Editor de tema

Accesible desde el selector con `SELECT`. Permite personalizar los colores de la interfaz:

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

---

## Construcción

El proyecto usa devkitARM con las librerías estándar de 3DS homebrew.

```bash
make
```

Requiere: `devkitARM`, `libctru`, `citro2d`, `citro3d`, `mpg123`, `libogg`, `libvorbis`, `libopus`, `libFLAC`.

---

## Licencia

Proyecto personal de homebrew. Uso y modificación libres.
