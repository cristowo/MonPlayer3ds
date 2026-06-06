#pragma once
#include <string>
#include <vector>
#include "image_loader.h"

// Escanea sdmc:/music3ds/playlists/ y lista cada subcarpeta como una
// playlist disponible. Cada entrada lleva su nombre, cuantas canciones
// tiene y el icono (icon.png 128x128) ya cargado como textura para la
// cuadricula del selector.

struct PlaylistEntry {
    std::string folder;           // nombre de la carpeta (vacio para favoritos/m3u)
    std::string m3uFile;          // nombre del archivo .m3u (vacio si es carpeta)
    int trackCount = 0;           // cuantos tracks contiene
    LoadedImage icon;             // icon.png cargado (icon.ok == false si no hay)
    bool isFavorites = false;     // true solo para la entrada especial de favoritos
    bool isM3U      = false;      // true si la fuente es un archivo .m3u
    bool hasIcon() const { return icon.ok; }
};

class PlaylistCatalog {
public:
    ~PlaylistCatalog() { clear(); }

    // Escanea las carpetas. Carga los iconos a textura. Debe llamarse con
    // el GPU ya inicializado (despues de C2D_Init).
    bool scan();

    const std::vector<PlaylistEntry>& entries() const { return entries_; }
    size_t size() const { return entries_.size(); }
    bool empty() const { return entries_.empty(); }

    const PlaylistEntry* at(size_t i) const {
        return i < entries_.size() ? &entries_[i] : nullptr;
    }

    void clear();          // libera todas las texturas de iconos
    void refreshCounts();  // recuenta archivos sin recargar iconos; elimina entradas vacias
    void setFavoritesCount(int n);  // actualiza el trackCount de la entrada de favoritos

private:
    std::vector<PlaylistEntry> entries_;
    static int countAudio(const std::string& dir);
};
