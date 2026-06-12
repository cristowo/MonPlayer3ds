#include "playlist_catalog.h"
#include "metadata.h"   // SdLockGuard: serializa el acceso a la SD
#include <dirent.h>
#include <sys/stat.h>
#include <algorithm>
#include <cstring>

static bool isAudioFile(const std::string& f) {
    auto ends = [&](const char* e){
        size_t n = strlen(e);
        if (f.size() < n) return false;
        return strcasecmp(f.c_str() + f.size() - n, e) == 0;
    };
    return ends(".mp3") || ends(".ogg") || ends(".opus") ||
           ends(".flac") || ends(".wav");
}

static bool isM3UFile(const std::string& f) {
    auto ends = [&](const char* e){
        size_t n = strlen(e);
        if (f.size() < n) return false;
        return strcasecmp(f.c_str() + f.size() - n, e) == 0;
    };
    return ends(".m3u") || ends(".m3u8");
}

// Cuenta archivos de audio recursivamente (incluyendo subdirectorios).
// Usa d_type de readdir en lugar de stat(): en la FAT de la SD del 3DS cada
// stat() es lento (varios ms), y aqui solo necesitamos saber el TIPO de cada
// entrada, no sus metadatos. Esto acelera mucho el arranque.
int PlaylistCatalog::countAudio(const std::string& dir) {
    SdLockGuard _sd;
    DIR* d = opendir(dir.c_str());
    if (!d) return 0;
    int n = 0;
    struct dirent* e;
    while ((e = readdir(d)) != nullptr) {
        if (e->d_name[0] == '.') continue;
        if (e->d_type == DT_DIR) {
            n += countAudio(dir + "/" + e->d_name);
        } else if (e->d_type == DT_REG) {
            if (isAudioFile(e->d_name)) ++n;
        } else {
            // DT_UNKNOWN: algunos FS no rellenan d_type → fallback a stat
            std::string full = dir + "/" + e->d_name;
            struct stat st;
            if (stat(full.c_str(), &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) n += countAudio(full);
            else if (isAudioFile(e->d_name)) ++n;
        }
    }
    closedir(d);
    return n;
}

// Cuenta lineas de audio en un archivo .m3u
static int countM3UTracks(const std::string& path) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return 0;
    int n = 0; char buf[512];
    while (fgets(buf, sizeof(buf), f)) {
        size_t len = strlen(buf);
        while (len > 0 && (buf[len-1]=='\n'||buf[len-1]=='\r')) buf[--len]='\0';
        if (len > 0 && buf[0] != '#') ++n;
    }
    fclose(f);
    return n;
}

void PlaylistCatalog::clear() {
    for (auto& e : entries_) e.icon.free();
    entries_.clear();
}

void PlaylistCatalog::refreshCounts() {
    SdLockGuard _sd;
    const std::string base = "sdmc:/3ds/MonPlayer3ds/playlists";
    for (auto& e : entries_) {
        if (e.isFavorites) continue;  // gestionado externamente por FavoritesDB
        e.trackCount = countAudio(base + "/" + e.folder);
    }
    // Eliminar entradas normales que ya no tienen canciones; nunca la de favoritos.
    // Liberar el icono ANTES de borrar: PlaylistEntry no tiene destructor que
    // libere la textura, asi que erase() a secas fugaba la C3D_Tex en GPU.
    for (auto& e : entries_)
        if (!e.isFavorites && e.trackCount == 0) e.icon.free();
    entries_.erase(
        std::remove_if(entries_.begin(), entries_.end(),
                       [](const PlaylistEntry& e){
                           return !e.isFavorites && e.trackCount == 0;
                       }),
        entries_.end());
}

void PlaylistCatalog::setFavoritesCount(int n) {
    if (!entries_.empty() && entries_[0].isFavorites)
        entries_[0].trackCount = n;
}

bool PlaylistCatalog::scan() {
    clear();
    SdLockGuard _sd;
    const std::string base = "sdmc:/3ds/MonPlayer3ds/playlists";

    DIR* d = opendir(base.c_str());
    if (!d) return false;

    struct dirent* e;
    while ((e = readdir(d)) != nullptr) {
        std::string name = e->d_name;
        if (name == "." || name == "..") continue;

        std::string full = base + "/" + name;

        // Determinar tipo via d_type (evita stat); fallback a stat si DT_UNKNOWN.
        bool isDir;
        if (e->d_type == DT_DIR)      isDir = true;
        else if (e->d_type == DT_REG) isDir = false;
        else {
            struct stat st;
            if (stat(full.c_str(), &st) != 0) continue;
            isDir = S_ISDIR(st.st_mode);
        }

        if (isDir) {
            // --- Playlist basada en carpeta ---
            PlaylistEntry pe;
            pe.folder = name;
            pe.trackCount = countAudio(full);
            if (pe.trackCount == 0) continue;
            std::string iconPath = full + "/icon.png";
            FILE* itest = fopen(iconPath.c_str(), "rb");
            if (itest) { fclose(itest); pe.icon = loadPngImage(iconPath); }
            entries_.push_back(std::move(pe));
        } else if (isM3UFile(name)) {
            // --- Playlist .m3u ---
            int n = countM3UTracks(full);
            if (n == 0) continue;
            PlaylistEntry pe;
            pe.m3uFile   = name;
            pe.folder    = name.substr(0, name.rfind('.'));  // nombre sin extension
            pe.isM3U     = true;
            pe.trackCount = n;
            entries_.push_back(std::move(pe));
        }
    }
    closedir(d);

    std::sort(entries_.begin(), entries_.end(),
              [](const PlaylistEntry& a, const PlaylistEntry& b){
                  return a.folder < b.folder;
              });

    // Inyectar la entrada especial de Favoritos siempre al inicio.
    // trackCount se actualiza externamente con setFavoritesCount().
    PlaylistEntry fav;
    fav.isFavorites = true;
    fav.trackCount  = 0;
    entries_.insert(entries_.begin(), std::move(fav));

    return true;
}
