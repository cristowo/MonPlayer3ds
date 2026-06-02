#include "playlist.h"
#include "metadata.h"
#include <dirent.h>
#include <algorithm>
#include <random>
#include <chrono>
#include <cstring>
#include <sys/stat.h>

static bool hasAudioExt(const std::string& f) {
    auto ends = [&](const char* e){
        size_t n = strlen(e);
        if (f.size() < n) return false;
        return strcasecmp(f.c_str() + f.size() - n, e) == 0;
    };
    return ends(".mp3") || ends(".ogg") || ends(".opus") ||
           ends(".flac") || ends(".wav");
}

bool Playlist::load(const std::string& folderName) {
    name_ = folderName;
    tracks_.clear();
    iconPath_.clear();
    pos_ = 0;

    std::string dir = "sdmc:/music3ds/playlists/" + folderName;
    DIR* d = opendir(dir.c_str());
    if (!d) return false;

    struct dirent* e;
    while ((e = readdir(d)) != nullptr) {
        std::string fn = e->d_name;
        if (fn == "." || fn == "..") continue;
        if (strcasecmp(fn.c_str(), "icon.png") == 0) {
            iconPath_ = dir + "/" + fn;
            continue;
        }
        if (hasAudioExt(fn)) {
            Track t;
            t.path = dir + "/" + fn;
            // Nombre de archivo sin extension (fallback de visualizacion).
            size_t dot = fn.find_last_of('.');
            t.filename = (dot == std::string::npos) ? fn : fn.substr(0, dot);

            // Leer metadatos ID3 (solo textos; la caratula se carga aparte
            // bajo demanda para no consumir memoria con toda la playlist).
            TrackMeta m = readTrackMeta(t.path, /*loadCover=*/false);
            applyTrackMetaDefaults(m, t.filename);
            t.title  = m.title;
            t.artist = m.artist;
            t.album  = m.album;

            tracks_.push_back(std::move(t));
        }
    }
    closedir(d);

    // Ordenar por artista y luego titulo para una lista mas natural.
    std::sort(tracks_.begin(), tracks_.end(),
              [](const Track&a, const Track&b){
                  if (a.artist != b.artist) return a.artist < b.artist;
                  return a.title < b.title;
              });

    rebuildOrder();
    return !tracks_.empty();
}

bool Playlist::loadFromPaths(const std::string& displayName,
                             const std::vector<std::string>& paths) {
    name_ = displayName;
    tracks_.clear();
    iconPath_.clear();
    pos_ = 0;

    for (const auto& p : paths) {
        struct stat st;
        if (stat(p.c_str(), &st) != 0) continue;

        size_t sl = p.rfind('/');
        std::string fn = (sl != std::string::npos) ? p.substr(sl + 1) : p;

        Track t;
        t.path = p;
        size_t dot = fn.find_last_of('.');
        t.filename = (dot == std::string::npos) ? fn : fn.substr(0, dot);

        TrackMeta m = readTrackMeta(t.path, /*loadCover=*/false);
        applyTrackMetaDefaults(m, t.filename);
        t.title  = m.title;
        t.artist = m.artist;
        t.album  = m.album;

        tracks_.push_back(std::move(t));
    }

    std::sort(tracks_.begin(), tracks_.end(),
              [](const Track& a, const Track& b){
                  if (a.artist != b.artist) return a.artist < b.artist;
                  return a.title < b.title;
              });

    rebuildOrder();
    return !tracks_.empty();
}

void Playlist::rebuildOrder() {
    order_.resize(tracks_.size());
    for (size_t i = 0; i < order_.size(); ++i) order_[i] = i;

    if (shuffle_ && order_.size() > 1) {
        // Semilla basada en el reloj -> orden distinto en cada sesion.
        auto seed = std::chrono::steady_clock::now().time_since_epoch().count();
        std::mt19937 rng((unsigned)seed);
        std::shuffle(order_.begin(), order_.end(), rng);
    }
    pos_ = 0;
}

void Playlist::setShuffle(bool on) {
    if (shuffle_ == on) return;
    // Recordar que cancion sonaba para no saltar bruscamente.
    size_t curTrack = order_.empty() ? 0 : order_[pos_];
    shuffle_ = on;
    rebuildOrder();
    // Reposicionar pos_ sobre la misma cancion.
    for (size_t i = 0; i < order_.size(); ++i)
        if (order_[i] == curTrack) { pos_ = i; break; }
}

const Track* Playlist::current() const {
    if (tracks_.empty()) return nullptr;
    return &tracks_[order_[pos_]];
}

const Track* Playlist::peekRelative(int offset) const {
    if (tracks_.empty()) return nullptr;
    long n = (long)order_.size();
    long idx = (long)pos_ + offset;
    if (repeat_ == Repeat::All) {
        idx = ((idx % n) + n) % n;          // envuelve
    } else {
        if (idx < 0 || idx >= n) return nullptr;
    }
    return &tracks_[order_[idx]];
}

const Track* Playlist::peekNext() const { return peekRelative(1); }
const Track* Playlist::peekPrev() const { return peekRelative(-1); }

const Track* Playlist::trackAtOrder(size_t orderIndex) const {
    if (orderIndex >= order_.size()) return nullptr;
    return &tracks_[order_[orderIndex]];
}

const Track* Playlist::jumpToOrder(size_t orderIndex) {
    if (orderIndex >= order_.size()) return current();
    pos_ = orderIndex;
    return current();
}

const Track* Playlist::trackAtIndex(size_t index) const {
    if (index >= tracks_.size()) return nullptr;
    return &tracks_[index];
}

void Playlist::setDurationForPath(const std::string& path, int sec) {
    if (sec <= 0) return;
    for (auto& t : tracks_) {
        if (t.path == path) {
            t.durationSec = sec;
            break;
        }
    }
}

const Track* Playlist::next() {
    if (tracks_.empty()) return nullptr;
    if (repeat_ == Repeat::One) return current();  // repite la misma

    if (pos_ + 1 >= order_.size()) {
        if (repeat_ == Repeat::All) pos_ = 0;       // bucle de playlist
        else return nullptr;                        // fin
    } else {
        ++pos_;
    }
    return current();
}

const Track* Playlist::prev() {
    if (tracks_.empty()) return nullptr;
    if (repeat_ == Repeat::One) return current();

    if (pos_ == 0) {
        if (repeat_ == Repeat::All) pos_ = order_.size() - 1;
        else return current();
    } else {
        --pos_;
    }
    return current();
}
