#include "playlist.h"
#include "metadata.h"
#include <dirent.h>
#include <algorithm>
#include <random>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <unordered_map>
#include <functional>
#include <set>
#include <sys/stat.h>

// -----------------------------------------------------------------------
// Cache de metadatos: archivo binario ".metacache" en la carpeta playlist.
// Formato: magic(4) | N(4) | N×{ mtime(4) | fsize(4) | filename\0 |
//          title\0 | artist\0 | album\0 | durationSec(i32) | replayGain(f32) }
// -----------------------------------------------------------------------
// v5: agrega fsize (tamano en bytes). Valida el cache aunque mtime sea 0,
//     algo comun en la FAT de la SD del 3DS donde st_mtime no es fiable.
static const char kCacheMagic[4] = {'M','P','C','5'};

struct CachedMeta {
    uint32_t mtime = 0;
    uint32_t fsize = 0;
    std::string title, artist, album;
    int   durationSec  = 0;
    float replayGainDb = 0.f;
};

static void writeStr(FILE* f, const std::string& s) {
    fwrite(s.c_str(), 1, s.size() + 1, f); // incluye \0
}
static std::string readStr(FILE* f) {
    std::string out;
    int c;
    while ((c = fgetc(f)) != EOF && c != '\0') out += (char)c;
    return out;
}
static void writeU32(FILE* f, uint32_t v) {
    uint8_t b[4] = {(uint8_t)(v>>24),(uint8_t)(v>>16),(uint8_t)(v>>8),(uint8_t)v};
    fwrite(b, 1, 4, f);
}
static uint32_t readU32(FILE* f) {
    uint8_t b[4]; if (fread(b,1,4,f)!=4) return 0;
    return ((uint32_t)b[0]<<24)|((uint32_t)b[1]<<16)|((uint32_t)b[2]<<8)|(uint32_t)b[3];
}
static void writeI32(FILE* f, int32_t v) { writeU32(f, (uint32_t)v); }
static int32_t readI32(FILE* f) { return (int32_t)readU32(f); }
static void writeF32(FILE* f, float v) {
    uint32_t u; memcpy(&u, &v, 4); writeU32(f, u);
}
static float readF32(FILE* f) {
    uint32_t u = readU32(f); float v; memcpy(&v, &u, 4); return v;
}

// orderOut (opcional): claves en el orden en que estan guardadas en el
// archivo de cache — es el orden que tenia el playlist la ultima vez que
// se persistio, y se usa para mantener un orden estable entre sesiones.
static void loadMetaCache(const std::string& dir,
                          std::unordered_map<std::string,CachedMeta>& out,
                          std::vector<std::string>* orderOut = nullptr) {
    SdLockGuard _sd;
    std::string path = dir + "/.metacache";
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return;
    char magic[4]; if (fread(magic,1,4,f)!=4||memcmp(magic,kCacheMagic,4)!=0){fclose(f);return;}
    uint32_t n = readU32(f);
    for (uint32_t i = 0; i < n; ++i) {
        CachedMeta cm;
        cm.mtime       = readU32(f);
        cm.fsize       = readU32(f);
        std::string fn = readStr(f);
        cm.title       = readStr(f);
        cm.artist      = readStr(f);
        cm.album       = readStr(f);
        cm.durationSec = readI32(f);
        cm.replayGainDb= readF32(f);
        if (!fn.empty()) {
            if (orderOut) orderOut->push_back(fn);
            out[fn] = std::move(cm);
        }
    }
    fclose(f);
}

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

    std::string dir = "sdmc:/3ds/MonPlayer3ds/playlists/" + folderName;

    // Cargar cache de metadatos (evita re-leer ID3 si el archivo no cambio).
    // cacheOrder conserva el orden con que se guardaron las pistas.
    std::unordered_map<std::string, CachedMeta> cache;
    std::vector<std::string> cacheOrder;
    loadMetaCache(dir, cache, &cacheOrder);

    // Escaneo recursivo: recorre rootDir y subdirectorios.
    // Cada directorio se LISTA bajo el lock de SD (asi un readdir nunca corre
    // a la vez que una lectura de archivo de otro hilo, lo que corrompia los
    // d_name), pero las entradas se PROCESAN fuera del lock: el hilo de audio
    // puede leer entre medias y la musica no se corta al cargar playlists
    // grandes (antes el lock se retenia durante todo el escaneo recursivo).
    struct DirEntry { std::string name; bool isDir; };
    std::function<void(const std::string&, const std::string&)> scanDir =
        [&](const std::string& absDir, const std::string& relPrefix) {
            std::vector<DirEntry> items;
            {
                SdLockGuard _sd;
                DIR* d = opendir(absDir.c_str());
                if (!d) return;
                struct dirent* e;
                while ((e = readdir(d)) != nullptr) {
                    std::string nm = e->d_name;
                    if (nm == "." || nm == "..") continue;
                    // Tipo via d_type para evitar stat en cada entrada.
                    bool entIsDir;
                    if (e->d_type == DT_DIR)      entIsDir = true;
                    else if (e->d_type == DT_REG) entIsDir = false;
                    else {
                        // DT_UNKNOWN: algunos FS no rellenan d_type → stat
                        struct stat st;
                        if (pathStat(absDir + "/" + nm, &st) != 0) continue;
                        entIsDir = S_ISDIR(st.st_mode);
                    }
                    items.push_back({std::move(nm), entIsDir});
                }
                closedir(d);
            }

            for (DirEntry& en : items) {
                std::string fn = std::move(en.name);
                bool isDir = en.isDir;
                std::string fullPath = absDir + "/" + fn;

                // Nombres corruptos por descargadores (bytes UTF-8 como
                // unidades U+FF00+byte, p.ej. "Adiￃﾳs"): el FS los lista
                // pero a menudo no puede abrirlos. Se intenta renombrar al
                // nombre correcto UNA vez por entrada (archivo o carpeta).
                {
                    static std::set<std::string> attempted;
                    std::string fixedFn = repairFf00Name(fn);
                    if (!fixedFn.empty() && fixedFn != fn &&
                        attempted.insert(fullPath).second) {
                        // Renombrado en disco SOLO como ultimo recurso. Antes se
                        // renombraba siempre que repairFf00Name diera algo; bajo
                        // carga, un readdir concurrente podia devolver d_name
                        // corrupto y se renombraba un archivo BUENO a un nombre
                        // roto en la SD (irrecuperable sin PC). Ahora:
                        //  1) Si el archivo se abre tal cual (pathFopen ya prueba
                        //     el nombre reparado), NO se toca el disco: la
                        //     reproduccion usa pathResolve igual.
                        //  2) Solo si es inaccesible Y el destino no existe ya,
                        //     se intenta el rename.
                        bool accessible = false;
                        { FILE* tf = pathFopen(fullPath, "rb");
                          if (tf) { fclose(tf); accessible = true; } }
                        std::string fixedPath = absDir + "/" + fixedFn;
                        struct stat dstSt;
                        bool dstExists = (pathStat(fixedPath, &dstSt) == 0);
                        if (!accessible && !dstExists) {
                            bool renamed =
                                (::rename(fullPath.c_str(), fixedPath.c_str()) == 0);
                            FILE* lf = fopen("sdmc:/3ds/MonPlayer3ds/log.txt", "a");
                            if (lf) {
                                fprintf(lf, "scan: %s nombre roto: %s -> %s\n",
                                        renamed ? "reparado" : "NO se pudo reparar"
                                                  " (arreglar en el PC)",
                                        fullPath.c_str(), fixedFn.c_str());
                                fclose(lf);
                            }
                            if (renamed) {
                                fn       = fixedFn;
                                fullPath = fixedPath;
                            }
                        }
                    }
                }

                if (isDir) {
                    // Subcarpeta: recursion
                    scanDir(fullPath, relPrefix.empty() ? fn : relPrefix + "/" + fn);
                } else {
                    if (relPrefix.empty() && strcasecmp(fn.c_str(), "icon.png") == 0) {
                        iconPath_ = fullPath;
                        continue;
                    }
                    if (!hasAudioExt(fn)) continue;
                    // fn son los bytes exactos que devolvio readdir: la ruta
                    // se abre tal cual, y pathFopen tolera variantes al
                    // reproducir. (Antes habia aqui un pathResolve = un stat
                    // por archivo, que con playlists grandes congelaba la
                    // carga y cortaba el audio varios segundos.)
                    Track t;
                    t.path = fullPath;
                    size_t dot = fn.find_last_of('.');
                    std::string stem = (dot == std::string::npos)
                                       ? fn : fn.substr(0, dot);
                    t.filename = textToUtf8(stem);
                    // Clave de cache = ruta relativa dentro de la playlist
                    std::string cacheKey = relPrefix.empty()
                                           ? fn : relPrefix + "/" + fn;
                    auto it = cache.find(cacheKey);

                    // Entrada de cache fiable solo si sus textos ya estan
                    // normalizados (UTF-8 valido, sin mojibake ni acentos
                    // descompuestos). Las caches escritas con bugs antiguos
                    // de encoding NO se reparan en sitio (hay bytes perdidos
                    // irrecuperables): se descartan y la pista se re-escanea
                    // del tag original, que ahora sale limpio.
                    bool cacheOk = (it != cache.end()) &&
                        textToUtf8(it->second.title)  == it->second.title &&
                        textToUtf8(it->second.artist) == it->second.artist &&
                        textToUtf8(it->second.album)  == it->second.album;

                    if (cacheOk) {
                        // Cache hit por nombre: confiar sin stat (clave para un
                        // arranque rapido — stat es lento en la FAT del 3DS).
                        // Agregar/eliminar canciones se detecta igual via readdir;
                        // solo no se detecta una edicion in-place (caso muy raro).
                        t.mtime        = it->second.mtime;
                        t.fsize        = it->second.fsize;
                        t.title        = it->second.title.empty() ? t.filename
                                                                  : it->second.title;
                        t.artist       = it->second.artist;
                        t.album        = it->second.album;
                        t.durationSec  = it->second.durationSec;
                        t.replayGainDb = it->second.replayGainDb;
                        t.metaCached   = true;
                    } else {
                        // Archivo nuevo (o cache descartada): stat para size/mtime
                        // y se escaneara su metadata en segundo plano.
                        struct stat st;
                        if (pathStat(fullPath, &st) == 0) {
                            t.mtime = (uint32_t)st.st_mtime;
                            t.fsize = (uint32_t)st.st_size;
                        } else {
                            // stat fallo: la ruta no es accesible tal cual.
                            // Registrar el nombre en hex para diagnosticar
                            // problemas de encoding del nombre de archivo.
                            FILE* lf = fopen("sdmc:/3ds/MonPlayer3ds/log.txt", "a");
                            if (lf) {
                                fprintf(lf, "scan: stat fallo: %s\n  bytes:", fullPath.c_str());
                                for (size_t bi = 0; bi < fn.size(); ++bi)
                                    fprintf(lf, " %02X", (unsigned char)fn[bi]);
                                fprintf(lf, "\n");
                                fclose(lf);
                            }
                        }
                        t.title = t.filename;
                    }
                    tracks_.push_back(std::move(t));
                }
            }
        };
    scanDir(dir, "");

    // Orden estable entre sesiones: las pistas ya conocidas conservan el
    // orden del .metacache (el que tenia el playlist la ultima vez), y las
    // NUEVAS (recien copiadas/añadidas) van al FINAL, alfabeticamente entre
    // ellas. En un playlist sin cache (primera vez) queda todo alfabetico.
    {
        std::unordered_map<std::string, size_t> rank;
        rank.reserve(cacheOrder.size());
        for (size_t i = 0; i < cacheOrder.size(); ++i)
            rank.emplace(cacheOrder[i], i);
        const size_t unknownRank = cacheOrder.size();
        auto keyOf = [&](const Track& t) -> std::string {
            return t.path.size() > dir.size() + 1
                   ? t.path.substr(dir.size() + 1) : t.path;
        };
        std::stable_sort(tracks_.begin(), tracks_.end(),
            [&](const Track& a, const Track& b) {
                auto ia = rank.find(keyOf(a));
                auto ib = rank.find(keyOf(b));
                size_t ra = (ia != rank.end()) ? ia->second : unknownRank;
                size_t rb = (ib != rank.end()) ? ib->second : unknownRank;
                if (ra != rb) return ra < rb;
                return a.filename < b.filename;
            });
    }

    rebuildOrder();
    return !tracks_.empty();
}

bool Playlist::loadFromPaths(const std::string& displayName,
                             const std::vector<std::string>& paths) {
    name_ = displayName;
    tracks_.clear();
    iconPath_.clear();
    pos_ = 0;
    tracks_.reserve(paths.size());

    for (const auto& p : paths) {
        std::string openPath = pathResolve(p);
        struct stat st;
        if (pathStat(openPath, &st) != 0) continue;

        size_t sl = openPath.rfind('/');
        std::string fn = (sl != std::string::npos) ? openPath.substr(sl + 1) : openPath;

        Track t;
        t.path = openPath;
        size_t dot = fn.find_last_of('.');
        std::string stem = (dot == std::string::npos) ? fn : fn.substr(0, dot);
        t.filename = textToUtf8(stem);
        t.title  = t.filename;  // placeholder; el hilo de metadatos lo actualiza

        tracks_.push_back(std::move(t));
    }

    std::sort(tracks_.begin(), tracks_.end(),
              [](const Track& a, const Track& b){
                  return a.filename < b.filename;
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
    size_t curTrack = order_.empty() ? 0 : order_[pos_];
    shuffle_ = on;
    rebuildOrder();
    if (on && !order_.empty()) {
        // Al activar shuffle, poner la cancion actual en la posicion 0
        // para que no hayan otras canciones antes de la que ya sonaba.
        for (size_t i = 0; i < order_.size(); ++i) {
            if (order_[i] == curTrack) {
                std::swap(order_[0], order_[i]);
                pos_ = 0;
                break;
            }
        }
    } else {
        // Al desactivar, reposicionar pos_ sobre la misma cancion.
        for (size_t i = 0; i < order_.size(); ++i)
            if (order_[i] == curTrack) { pos_ = i; break; }
    }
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
        if (t.path == path) { t.durationSec = sec; break; }
    }
}

void Playlist::setMetaForPath(const std::string& path,
                               const std::string& title,
                               const std::string& artist,
                               const std::string& album,
                               float replayGainDb) {
    for (auto& t : tracks_) {
        if (t.path == path) {
            t.title        = title;
            t.artist       = artist;
            t.album        = album;
            t.replayGainDb = replayGainDb;
            t.metaCached   = true;  // marcar para que saveMetaCache lo persista
            break;
        }
    }
}

bool Playlist::loadFromM3U(const std::string& m3uPath) {
    tracks_.clear(); iconPath_.clear(); pos_ = 0;
    // Nombre de display = filename sin extension
    size_t sl = m3uPath.rfind('/'), dot = m3uPath.rfind('.');
    std::string fn = (sl != std::string::npos) ? m3uPath.substr(sl+1) : m3uPath;
    name_ = (dot != std::string::npos && dot > sl) ? fn.substr(0, fn.size()-(m3uPath.size()-dot)) : fn;

    std::string baseDir = (sl != std::string::npos) ? m3uPath.substr(0, sl) : ".";
    FILE* f = fopen(m3uPath.c_str(), "r");
    if (!f) return false;
    std::vector<std::string> paths;
    char buf[512];
    while (fgets(buf, sizeof(buf), f)) {
        size_t n = strlen(buf);
        while (n > 0 && (buf[n-1]=='\n'||buf[n-1]=='\r')) buf[--n]='\0';
        if (n == 0 || buf[0] == '#') continue;
        std::string p = buf;
        // Resolver rutas relativas respecto al directorio del .m3u
        if (p[0] != '/' && !(p.size() > 5 && p.substr(0,5) == "sdmc:"))
            p = baseDir + "/" + p;
        paths.push_back(std::move(p));
    }
    fclose(f);
    return loadFromPaths(name_, paths);
}

void Playlist::setOrder(const std::vector<size_t>& order, size_t pos) {
    if (order.size() != tracks_.size()) return;
    // Validar que todos los indices sean correctos
    for (size_t idx : order) if (idx >= tracks_.size()) return;
    order_ = order;
    pos_ = pos < order_.size() ? pos : 0;
}

void Playlist::saveMetaCache() const {
    if (tracks_.empty() || name_.empty()) return;
    SdLockGuard _sd;
    std::string dir  = "sdmc:/3ds/MonPlayer3ds/playlists/" + name_;
    std::string path = dir + "/.metacache";
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;
    fwrite(kCacheMagic, 1, 4, f);
    // Guardar las pistas que ya tienen metadata real escaneada o duracion,
    // sin depender de mtime (que en la SD del 3DS suele ser 0).
    uint32_t count = 0;
    for (const auto& t : tracks_)
        if (t.metaCached || t.durationSec > 0) ++count;
    writeU32(f, count);
    for (const auto& t : tracks_) {
        if (!t.metaCached && t.durationSec <= 0) continue;
        std::string relKey = t.path.size() > dir.size() + 1
                             ? t.path.substr(dir.size() + 1) : t.path;
        writeU32(f, t.mtime);
        writeU32(f, t.fsize);
        writeStr(f, relKey);
        writeStr(f, t.title);
        writeStr(f, t.artist);
        writeStr(f, t.album);
        writeI32(f, t.durationSec);
        writeF32(f, t.replayGainDb);
    }
    fclose(f);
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
