#include "playlist_catalog.h"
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

int PlaylistCatalog::countAudio(const std::string& dir) {
    DIR* d = opendir(dir.c_str());
    if (!d) return 0;
    int n = 0;
    struct dirent* e;
    while ((e = readdir(d)) != nullptr) {
        if (e->d_name[0] == '.') continue;
        if (isAudioFile(e->d_name)) ++n;
    }
    closedir(d);
    return n;
}

void PlaylistCatalog::clear() {
    for (auto& e : entries_) e.icon.free();
    entries_.clear();
}

bool PlaylistCatalog::scan() {
    clear();
    const std::string base = "sdmc:/music3ds/playlists";

    DIR* d = opendir(base.c_str());
    if (!d) return false;

    struct dirent* e;
    while ((e = readdir(d)) != nullptr) {
        std::string name = e->d_name;
        if (name == "." || name == "..") continue;

        std::string full = base + "/" + name;
        struct stat st;
        if (stat(full.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) continue;

        PlaylistEntry pe;
        pe.folder = name;
        pe.trackCount = countAudio(full);

        // Solo listar carpetas que tengan al menos una cancion.
        if (pe.trackCount == 0) continue;

        // Cargar icon.png (128x128 recomendado) si existe.
        std::string iconPath = full + "/icon.png";
        struct stat ist;
        if (stat(iconPath.c_str(), &ist) == 0)
            pe.icon = loadPngImage(iconPath);

        entries_.push_back(std::move(pe));
    }
    closedir(d);

    std::sort(entries_.begin(), entries_.end(),
              [](const PlaylistEntry& a, const PlaylistEntry& b){
                  return a.folder < b.folder;
              });
    return true;
}
