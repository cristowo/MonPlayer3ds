#pragma once
#include <string>
#include <vector>

// Una playlist = una carpeta en sdmc:/music3ds/playlists/<nombre>/
// que contiene archivos de audio y, opcionalmente, "icon.png".
// Como pediste: la foto de la playlist es un icon.png dentro de la carpeta.

struct Track {
    std::string path;       // ruta completa en la SD
    std::string title;      // titulo a mostrar (ID3 TIT2, o nombre de archivo)
    std::string artist;     // ID3 TPE1 (vacio si no hay tag)
    std::string album;      // ID3 TALB (vacio si no hay tag)
    std::string filename;   // nombre de archivo sin extension (fallback)
    int      durationSec  = 0;    // duracion en segundos (0 = desconocida)
    uint32_t mtime        = 0;    // st_mtime del archivo (para validar cache)
    uint32_t fsize        = 0;    // tamano en bytes (valida cache si mtime=0 en SD)
    float    replayGainDb = 0.0f; // dB de ajuste (0 = sin ajuste)
    bool     metaCached   = false; // true si titulo/duracion/rgain vienen de cache
};

class Playlist {
public:
    // Escanea la carpeta de la playlist. Llena tracks y detecta icon.png.
    bool load(const std::string& folderName);

    // Carga desde una lista explícita de rutas completas (para Favoritos).
    // Ignora silenciosamente rutas que no existan en disco.
    bool loadFromPaths(const std::string& displayName,
                       const std::vector<std::string>& paths);

    // Carga desde un archivo .m3u / .m3u8.
    bool loadFromM3U(const std::string& m3uPath);

    // Restaura un orden de reproduccion guardado (para shuffle persistente).
    void setOrder(const std::vector<size_t>& order, size_t pos);
    const std::vector<size_t>& order() const { return order_; }

    const std::string& name() const { return name_; }
    const std::string& iconPath() const { return iconPath_; } // "" si no hay
    bool hasIcon() const { return !iconPath_.empty(); }

    size_t size() const { return tracks_.size(); }
    bool empty() const { return tracks_.empty(); }

    // --- Controles ---
    enum class Repeat { Off, All, One };   // bucle de la playlist (All) o una
    void setRepeat(Repeat r) { repeat_ = r; }
    Repeat repeat() const { return repeat_; }

    // Shuffle con semilla NUEVA cada vez que se activa: el orden es
    // distinto en cada sesion. No es el "shuffle fijo" de Spotify.
    void setShuffle(bool on);
    bool shuffle() const { return shuffle_; }

    const Track* current() const;
    const Track* peekNext() const;   // sin avanzar (para vista superior)
    const Track* peekPrev() const;   // sin retroceder

    // Devuelven el nuevo track actual (o nullptr si la playlist acaba).
    const Track* next();   // respeta repeat/shuffle
    const Track* prev();

    // Para que el tema dibuje varias previas/siguientes.
    // offset negativo = anteriores, positivo = siguientes, 0 = actual.
    const Track* peekRelative(int offset) const;

    // Acceso por posicion dentro del orden de reproduccion actual
    // (0..size-1). Util para dibujar la lista de la pantalla inferior.
    const Track* trackAtOrder(size_t orderIndex) const;

    // Indice de orden de la cancion que suena ahora (para resaltar/scroll).
    size_t currentOrderIndex() const { return pos_; }

    // Salta directo a una posicion del orden (al tocar una cancion).
    // Devuelve el nuevo track actual.
    const Track* jumpToOrder(size_t orderIndex);

    // Actualiza la duracion cacheada (p. ej. cuando el motor de audio la calcula).
    void setDurationForPath(const std::string& path, int sec);

    // Actualiza titulo/artista/album de un track (llamado desde el hilo de metadatos).
    void setMetaForPath(const std::string& path,
                        const std::string& title,
                        const std::string& artist,
                        const std::string& album,
                        float replayGainDb = 0.0f);

    // Guarda metadatos actuales en cache para carga rapida en la proxima sesion.
    void saveMetaCache() const;

    // Acceso por indice estable (orden en carpeta, no el shuffle).
    const Track* trackAtIndex(size_t index) const;

private:
    std::string name_;
    std::string iconPath_;
    std::vector<Track> tracks_;     // orden original
    std::vector<size_t> order_;     // orden de reproduccion (shuffle lo cambia)
    size_t pos_ = 0;                // indice dentro de order_

    Repeat repeat_ = Repeat::All;
    bool shuffle_ = false;

    void rebuildOrder();            // regenera order_ segun shuffle_
};
