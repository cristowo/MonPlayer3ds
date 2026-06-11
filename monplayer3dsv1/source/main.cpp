#include <3ds.h>
#include <citro2d.h>
#include <string>
#include <vector>
#include <cmath>
#include <atomic>
#include <time.h>
#include <sys/stat.h>
#include "theme.h"
#include "playlist.h"
#include "audio.h"
#include "playlist_catalog.h"
#include "image_loader.h"
#include "metadata.h"
#include "ui_common.h"
#include "ui_theme_editor.h"
#include "favorites.h"
#include <mpg123.h>

// -----------------------------------------------------------------------
// Logger de errores a SD
// -----------------------------------------------------------------------
static void logHistory(const std::string& title, const std::string& artist,
                       const std::string& path) {
    static const char* kHist = "sdmc:/3ds/MonPlayer3ds/history.txt";
    // Leer hasta 49 entradas previas
    std::vector<std::string> lines;
    FILE* fr = fopen(kHist, "r");
    if (fr) {
        char buf[512];
        while (fgets(buf, sizeof(buf), fr) && lines.size() < 49) {
            size_t n = strlen(buf);
            while (n > 0 && (buf[n-1]=='\n'||buf[n-1]=='\r')) buf[--n]='\0';
            if (n > 0) lines.push_back(buf);
        }
        fclose(fr);
    }
    // Insertar nueva entrada al inicio
    char entry[512];
    snprintf(entry, sizeof(entry), "%s|%s|%s", title.c_str(), artist.c_str(), path.c_str());
    lines.insert(lines.begin(), entry);
    FILE* fw = fopen(kHist, "w");
    if (fw) {
        for (size_t i = 0; i < lines.size() && i < 50; ++i)
            fprintf(fw, "%s\n", lines[i].c_str());
        fclose(fw);
    }
}

static void logErr(const char* msg) {
    FILE* lf = fopen("sdmc:/3ds/MonPlayer3ds/log.txt", "a");
    if (!lf) return;
    time_t t = time(nullptr);
    struct tm* tm = localtime(&t);
    fprintf(lf, "[%04d-%02d-%02d %02d:%02d:%02d] %s\n",
            tm->tm_year+1900, tm->tm_mon+1, tm->tm_mday,
            tm->tm_hour, tm->tm_min, tm->tm_sec, msg);
    fclose(lf);
}

// -----------------------------------------------------------------------
// Utilidades globales
// -----------------------------------------------------------------------

static float clampf(float v, float lo, float hi){ return v<lo?lo:(v>hi?hi:v); }

// Formatea segundos como "M:SS" o "--:--" si sec<0.
static void fmtTime(char* buf, size_t sz, int sec) {
    if (sec <= 0) { snprintf(buf, sz, "--:--"); return; }
    if (sec > 35999) sec = 35999;   // cap 599:59 — nunca se excede en audio normal
    snprintf(buf, sz, "%d:%02d", sec/60, sec%60);
}

// Rectangulo relleno con esquinas redondeadas.
static void drawRoundRect(float x, float y, float z,
                           float w, float h, float r, u32 col) {
    if (r < 1.f || w < 2*r || h < 2*r) {
        C2D_DrawRectSolid(x, y, z, w, h, col);
        return;
    }
    C2D_DrawRectSolid(x+r,   y,   z, w-2*r, h,     col);
    C2D_DrawRectSolid(x,   y+r,   z, r,     h-2*r, col);
    C2D_DrawRectSolid(x+w-r, y+r, z, r,     h-2*r, col);
    C2D_DrawCircleSolid(x+r,   y+r,   z, r, col);
    C2D_DrawCircleSolid(x+w-r, y+r,   z, r, col);
    C2D_DrawCircleSolid(x+r,   y+h-r, z, r, col);
    C2D_DrawCircleSolid(x+w-r, y+h-r, z, r, col);
}

// Rectangulo con borde (borde exterior + relleno interior).
static void drawRoundRectBorder(float x, float y, float z,
                                 float w, float h, float r,
                                 u32 fillCol, u32 borderCol, float bw) {
    if (bw > 0.f) drawRoundRect(x, y, z, w, h, r+bw, borderCol);
    drawRoundRect(x+bw, y+bw, z+0.01f, w-2*bw, h-2*bw,
                  r > bw ? r-bw : 0.f, fillCol);
}

// Barra de desplazamiento con track + thumb proporcional.
// Se oculta automaticamente si total <= visible.
static void drawScrollbar(float sbX, float sbY, float z,
                           float sbW, float sbH,
                           float scroll, int total, int visible,
                           u32 trackCol, u32 thumbCol) {
    if (total <= visible) return;
    C2D_DrawRectSolid(sbX, sbY, z, sbW, sbH, trackCol);
    float thumbH = fmaxf(14.f, sbH * visible / (float)total);
    float maxScr = (float)(total - visible);
    float t      = (maxScr > 0.f) ? clampf(scroll / maxScr, 0.f, 1.f) : 0.f;
    float thumbY = sbY + t * (sbH - thumbH);
    drawRoundRect(sbX+1.f, thumbY, z+0.01f, sbW-2.f, thumbH, 2.f, thumbCol);
}

// -----------------------------------------------------------------------
// Carga asincrona de caratula (sin cambios respecto al original)
// -----------------------------------------------------------------------
struct CoverJob {
    LightLock lock;
    std::string requestPath;
    std::atomic<bool> hasRequest{false};
    DecodedPixels result;
    std::string resultPath;
    int diag = 0;
    std::atomic<bool> resultReady{false};
    std::atomic<bool> running{true};
};
static CoverJob g_coverJob;

// Carga de duraciones en segundo plano (una pista por iteracion).
struct DurationJob {
    LightLock lock;
    std::vector<std::string> queue;
    size_t nextIndex = 0;
    std::atomic<uint32_t> generation{0};
    uint32_t workGen = 0;

    std::string resultPath;
    int resultSec = 0;
    uint32_t resultGen = 0;
    std::atomic<bool> resultReady{false};
    std::atomic<bool> running{true};
};
static DurationJob g_durJob;

// Carga de metadatos (titulo/artista/album) en segundo plano.
struct MetaJob {
    LightLock lock;
    std::vector<std::string> queue;
    size_t nextIndex = 0;
    std::atomic<uint32_t> generation{0};
    uint32_t workGen = 0;

    std::string resultPath;
    std::string resultTitle, resultArtist, resultAlbum;
    float    resultRGain = 0.0f;
    uint32_t resultGen = 0;
    std::atomic<bool> resultReady{false};
    std::atomic<bool> running{true};
    // El hilo principal lo actualiza cada frame. Cuando es true el hilo
    // de metadatos duerme mas entre lecturas para no saturar la SD FAT.
    std::atomic<bool> audioPlaying{false};
};
static MetaJob g_metaJob;

// -----------------------------------------------------------------------
// Utilidades de archivo
// -----------------------------------------------------------------------
static long fileSizeOf(const std::string& p) {
    struct stat st;
    if (stat(p.c_str(), &st) != 0) return -1;
    return (long)st.st_size;
}

// Copia src -> dst. Devuelve true SOLO si el destino queda escrito en la SD
// con exactamente el mismo numero de bytes que la fuente. Esto evita que un
// fallo silencioso de escritura (o una truncacion) se tome por exito — algo
// critico al MOVER, porque la fuente solo se borra si esto devuelve true.
static bool copyFile(const std::string& src, const std::string& dst) {
    if (src == dst) return false;   // abrir el mismo archivo en "wb" lo truncaria a 0
    FILE* fi = fopen(src.c_str(), "rb");
    if (!fi) return false;
    FILE* fo = fopen(dst.c_str(), "wb");
    if (!fo) { fclose(fi); return false; }
    // 64KB en HEAP: el stack del hilo principal de un 3DSX es de solo 32KB,
    // asi que un buffer local de 64KB lo desbordaba y colgaba la consola.
    std::vector<char> buf(65536);
    size_t n; bool ok = true;
    unsigned long long written = 0;
    while ((n = fread(buf.data(), 1, buf.size(), fi)) > 0) {
        if (fwrite(buf.data(), 1, n, fo) != n) { ok = false; break; }
        written += n;
    }
    if (fflush(fo) != 0) ok = false;   // fuerza el volcado del buffer a la SD
    fclose(fi);
    if (fclose(fo) != 0) ok = false;   // fclose tambien puede fallar al escribir
    if (ok) {
        // Relee el tamano real en disco: confirma que la copia se persistio.
        long ds = fileSizeOf(dst);
        if (ds < 0 || (unsigned long long)ds != written) ok = false;
    }
    if (!ok) remove(dst.c_str());
    return ok;
}

// -----------------------------------------------------------------------
// main
// -----------------------------------------------------------------------
int main() {
    romfsInit();
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();

    aptSetSleepAllowed(false);
    osSetSpeedupEnable(true);   // activa cache L2 y max clock en New 3DS
    ptmuInit();
    mcuHwcInit();
    dspInit();

    C3D_RenderTarget* top = C2D_CreateScreenTarget(GFX_TOP,    GFX_LEFT);
    C3D_RenderTarget* bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    C2D_TextBuf textBuf   = C2D_TextBufNew(1024);

    mpg123_init();

    Theme theme;
    theme.load("default");

    PlaylistCatalog catalog;
    catalog.scan();

    FavoritesDB favDB;
    favDB.load();
    catalog.setFavoritesCount(favDB.count());

    // -- Sesion persistente --
    static const char* kSessionFile = "sdmc:/3ds/MonPlayer3ds/session.txt";

    struct SessionInfo {
        std::string folder;
        std::vector<size_t> order;
        size_t pos = 0;
    };
    auto loadSession = []() -> SessionInfo {
        SessionInfo si;
        FILE* sf = fopen(kSessionFile, "r");
        if (!sf) return si;
        char line[8192];
        while (fgets(line, sizeof(line), sf)) {
            size_t n = strlen(line);
            while (n > 0 && (line[n-1]=='\n'||line[n-1]=='\r')) line[--n]='\0';
            if (strncmp(line,"playlist=",9)==0) si.folder = line+9;
            else if (strncmp(line,"pos=",4)==0)
                si.pos = (size_t)strtoul(line+4, nullptr, 10);
            else if (strncmp(line,"order=",6)==0) {
                char* p = line+6;
                while (*p) {
                    si.order.push_back((size_t)strtoul(p, &p, 10));
                    if (*p == ',') ++p;
                }
            }
        }
        fclose(sf);
        return si;
    };

    Playlist pl;        // playlist de reproduccion (controla el audio)
    Playlist viewPl;    // playlist visible en la lista de canciones
    bool  haveMusic    = false;
    bool  haveView     = false;
    bool  showFilename = (theme.getFloat("settings.show_filename", 0.f) > 0.5f);
    int   activePlIdx  = -1;   // catalog index del playlist visible
    int   playingPlIdx = -1;   // catalog index del playlist en reproduccion

    // saveSession necesita pl en scope — se define despues de su declaracion
    auto saveSession = [&](const std::string& folder) {
        FILE* sf = fopen(kSessionFile, "w");
        if (!sf) return;
        fprintf(sf, "playlist=%s\n", folder.c_str());
        fprintf(sf, "pos=%zu\n", pl.currentOrderIndex());
        const auto& ord = pl.order();
        if (!ord.empty()) {
            fprintf(sf, "order=");
            for (size_t i = 0; i < ord.size(); ++i) {
                if (i) fputc(',', sf);
                fprintf(sf, "%zu", ord[i]);
            }
            fputc('\n', sf);
        }
        fclose(sf);
    };

    // Cache de estado "liked" por order-index. Se reconstruye solo cuando cambia
    // la playlist o los favoritos, no cada frame. Elimina 420 allocations/seg.
    std::vector<bool> songLikedCache;
    bool songLikedCacheDirty = true;

    AudioEngine audio;
    bool audioOk = audio.init();
    if (!audioOk) logErr("AudioEngine::init() fallo — sin audio");

    // -- Variables de scroll libre (declaradas antes de los lambdas) --
    float songScrollF = 0.f, songScrollV = 0.f;
    float plScrollF   = 0.f, plScrollV   = 0.f;

    LightLock_Init(&g_durJob.lock);
    g_durJob.running.store(true);
    LightLock_Init(&g_metaJob.lock);
    g_metaJob.running.store(true);

    // Solo encola tracks cuya duracion no este ya en cache.
    auto startDurationScan = [&](){
        uint32_t gen = g_durJob.generation.fetch_add(1) + 1;
        LightLock_Lock(&g_durJob.lock);
        g_durJob.queue.clear();
        g_durJob.nextIndex = 0;
        g_durJob.workGen = gen;
        const Track* cur = pl.current();
        if (cur && cur->durationSec <= 0)
            g_durJob.queue.push_back(cur->path);
        for (size_t i = 0; i < pl.size(); ++i) {
            const Track* t = pl.trackAtIndex(i);
            if (t && (!cur || t->path != cur->path) && t->durationSec <= 0)
                g_durJob.queue.push_back(t->path);
        }
        LightLock_Unlock(&g_durJob.lock);
    };

    // Solo encola tracks cuya metadata no este ya en cache.
    auto startMetaScan = [&](){
        uint32_t gen = g_metaJob.generation.fetch_add(1) + 1;
        LightLock_Lock(&g_metaJob.lock);
        g_metaJob.queue.clear();
        g_metaJob.nextIndex = 0;
        g_metaJob.workGen = gen;
        const Track* cur = pl.current();
        if (cur && !cur->metaCached)
            g_metaJob.queue.push_back(cur->path);
        for (size_t i = 0; i < pl.size(); ++i) {
            const Track* t = pl.trackAtIndex(i);
            if (t && (!cur || t->path != cur->path) && !t->metaCached)
                g_metaJob.queue.push_back(t->path);
        }
        LightLock_Unlock(&g_metaJob.lock);
    };

    auto startViewDurationScan = [&](){
        uint32_t gen = g_durJob.generation.fetch_add(1) + 1;
        LightLock_Lock(&g_durJob.lock);
        g_durJob.queue.clear();
        g_durJob.nextIndex = 0;
        g_durJob.workGen = gen;
        for (size_t i = 0; i < viewPl.size(); ++i) {
            const Track* t = viewPl.trackAtIndex(i);
            if (t && t->durationSec <= 0)
                g_durJob.queue.push_back(t->path);
        }
        LightLock_Unlock(&g_durJob.lock);
    };

    auto startViewMetaScan = [&](){
        uint32_t gen = g_metaJob.generation.fetch_add(1) + 1;
        LightLock_Lock(&g_metaJob.lock);
        g_metaJob.queue.clear();
        g_metaJob.nextIndex = 0;
        g_metaJob.workGen = gen;
        for (size_t i = 0; i < viewPl.size(); ++i) {
            const Track* t = viewPl.trackAtIndex(i);
            if (t && !t->metaCached)
                g_metaJob.queue.push_back(t->path);
        }
        LightLock_Unlock(&g_metaJob.lock);
    };

    auto rebuildLikedCache = [&]() {
        size_t n = viewPl.size();
        songLikedCache.assign(n, false);
        for (size_t i = 0; i < n; ++i) {
            const Track* t = viewPl.trackAtOrder(i);
            if (t) songLikedCache[i] = favDB.isLiked(FavoritesDB::pathToKey(t->path));
        }
        songLikedCacheDirty = false;
    };

    auto pollDurations = [&](){
        while (g_durJob.resultReady.load()) {
            LightLock_Lock(&g_durJob.lock);
            std::string path = g_durJob.resultPath;
            int sec = g_durJob.resultSec;
            uint32_t gen = g_durJob.resultGen;
            g_durJob.resultReady.store(false);
            LightLock_Unlock(&g_durJob.lock);
            if (gen == g_durJob.workGen && sec > 0) {
                pl.setDurationForPath(path, sec);
                viewPl.setDurationForPath(path, sec);
            }
        }
    };

    auto pollMeta = [&](){
        while (g_metaJob.resultReady.load()) {
            LightLock_Lock(&g_metaJob.lock);
            std::string path   = g_metaJob.resultPath;
            std::string title  = g_metaJob.resultTitle;
            std::string artist = g_metaJob.resultArtist;
            std::string album  = g_metaJob.resultAlbum;
            float rgain        = g_metaJob.resultRGain;
            uint32_t gen       = g_metaJob.resultGen;
            g_metaJob.resultReady.store(false);
            LightLock_Unlock(&g_metaJob.lock);
            if (gen == g_metaJob.workGen) {
                pl.setMetaForPath(path, title, artist, album, rgain);
                viewPl.setMetaForPath(path, title, artist, album, rgain);
            }
        }
    };

    // Helper: carga una entrada de catalogo en el playlist destino
    auto loadPE = [&](const PlaylistEntry* pe, Playlist& target) -> bool {
        if (pe->isFavorites) {
            std::vector<std::string> paths;
            favDB.buildPaths(paths);
            return target.loadFromPaths("Favoritos", paths);
        } else if (pe->isM3U) {
            return target.loadFromM3U("sdmc:/3ds/MonPlayer3ds/playlists/" + pe->m3uFile);
        } else {
            return target.load(pe->folder);
        }
    };

    // -- Abre un playlist para visualizarlo.
    //    Si no hay audio reproduciendose, tambien carga pl e inicia audio.
    auto openPlaylist = [&](size_t i){
        const PlaylistEntry* pe = catalog.at(i);
        if (!pe) return;
        bool keepAudio = haveMusic && audioOk && audio.hasTrack();

        // Siempre actualizar la vista
        viewPl.saveMetaCache();
        haveView    = loadPE(pe, viewPl);
        activePlIdx = (int)i;
        songScrollF = 0.f;
        songScrollV = 0.f;
        viewPl.setRepeat(Playlist::Repeat::All);
        songLikedCacheDirty = true;

        if (!keepAudio) {
            // Nada reproduciendose: cargar en pl e iniciar audio
            pl.saveMetaCache();
            haveMusic    = loadPE(pe, pl);
            pl.setRepeat(Playlist::Repeat::All);
            playingPlIdx = (int)i;
            if (!showFilename) startMetaScan();
            startDurationScan();
            if (audioOk && haveMusic && pl.current())
                audio.play(pl.current()->path);
            if (pe->isFavorites) saveSession("__favorites__");
            else saveSession(pe->folder);
        } else {
            // Ya hay audio reproduciendose: solo escanear la nueva vista
            if (!showFilename) startViewMetaScan();
            startViewDurationScan();
        }
    };


    // -- Barra de botones 320x36 --
    LoadedImage btnBar = loadPngImage("sdmc:/3ds/MonPlayer3ds/icons/buttons.png");

    // -- Iconos de la barra de estado superior --
    // Bateria: [0-4] = niveles 1-5 (20%-100%), [5] = cargando
    LoadedImage icBatt[6];
    {
        const char* p[6] = {
            "sdmc:/3ds/MonPlayer3ds/icons/batt_1.png",
            "sdmc:/3ds/MonPlayer3ds/icons/batt_2.png",
            "sdmc:/3ds/MonPlayer3ds/icons/batt_3.png",
            "sdmc:/3ds/MonPlayer3ds/icons/batt_4.png",
            "sdmc:/3ds/MonPlayer3ds/icons/batt_5.png",
            "sdmc:/3ds/MonPlayer3ds/icons/batt_charging.png"
        };
        for (int i = 0; i < 6; ++i) icBatt[i] = loadPngImage(p[i]);
    }
    LoadedImage icShuffle   = loadPngImage("sdmc:/3ds/MonPlayer3ds/icons/shuffle.png");
    LoadedImage icRepeatAll = loadPngImage("sdmc:/3ds/MonPlayer3ds/icons/repeat_all.png");
    LoadedImage icRepeatOne = loadPngImage("sdmc:/3ds/MonPlayer3ds/icons/repeat_one.png");
    LoadedImage defaultCoverImg    = loadPngImage("sdmc:/3ds/MonPlayer3ds/icons/default_cover.png");
    LoadedImage defaultPlaylistImg = loadPngImage("sdmc:/3ds/MonPlayer3ds/icons/default_playlist.png");
    LoadedImage icPlaySmall        = loadPngImage("sdmc:/3ds/MonPlayer3ds/icons/play_small.png");

    // -- Carga asincrona de caratula --
    LoadedImage currentCover;
    std::string coverForPath;

    LightLock_Init(&g_coverJob.lock);
    g_coverJob.running.store(true);

    auto coverThreadFn = +[](void*){
        while (g_coverJob.running.load()) {
            if (g_coverJob.hasRequest.exchange(false)) {
                LightLock_Lock(&g_coverJob.lock);
                std::string path = g_coverJob.requestPath;
                LightLock_Unlock(&g_coverJob.lock);
                DecodedPixels px; int diag = 0;
                std::vector<uint8_t> cov = readCoverFast(path);
                if (cov.empty()) diag = 1;
                else {
                    px = decodeImageToPixels(cov.data(), cov.size(), 128);
                    if (px.ok)
                        applyRoundCornerMask(px, 6.f * (float)px.w / 124.f);
                    else
                        diag = 2;
                }
                LightLock_Lock(&g_coverJob.lock);
                g_coverJob.result = std::move(px);
                g_coverJob.resultPath = path;
                g_coverJob.diag = diag;
                g_coverJob.resultReady.store(true);
                LightLock_Unlock(&g_coverJob.lock);
            }
            svcSleepThread(20 * 1000000LL);
        }
    };
    s32 mainPrio = 0x30;
    svcGetThreadPriority(&mainPrio, CUR_THREAD_HANDLE);
    Thread coverThread = threadCreate(coverThreadFn, nullptr, 32*1024,
                                      mainPrio+1, -1, false);

    auto durationThreadFn = +[](void*){
        while (g_durJob.running.load()) {
            std::string path;
            uint32_t gen = 0;
            bool work = false;

            LightLock_Lock(&g_durJob.lock);
            if (g_durJob.nextIndex < g_durJob.queue.size()) {
                path = g_durJob.queue[g_durJob.nextIndex++];
                gen = g_durJob.workGen;
                work = true;
            }
            LightLock_Unlock(&g_durJob.lock);

            if (work) {
                // Ceder la SD al audio antes de leer duracion
                if (g_metaJob.audioPlaying.load())
                    svcSleepThread(40 * 1000000LL);
                int sec = readTrackDurationSec(path);
                LightLock_Lock(&g_durJob.lock);
                if (gen == g_durJob.workGen) {
                    g_durJob.resultPath = path;
                    g_durJob.resultSec = sec;
                    g_durJob.resultGen = gen;
                    g_durJob.resultReady.store(true);
                }
                LightLock_Unlock(&g_durJob.lock);
                svcSleepThread(g_metaJob.audioPlaying.load() ? 35 * 1000000LL
                                                             :  4 * 1000000LL);
            } else {
                svcSleepThread(25 * 1000000LL);
            }
        }
    };
    Thread durationThread = threadCreate(durationThreadFn, nullptr, 32*1024,
                                         mainPrio+2, -1, false);

    auto metaThreadFn = +[](void*){
        while (g_metaJob.running.load()) {
            std::string path;
            uint32_t gen = 0;
            bool work = false;

            LightLock_Lock(&g_metaJob.lock);
            if (g_metaJob.nextIndex < g_metaJob.queue.size()) {
                path = g_metaJob.queue[g_metaJob.nextIndex++];
                gen  = g_metaJob.workGen;
                work = true;
            }
            LightLock_Unlock(&g_metaJob.lock);

            if (work) {
                // Si el audio esta sonando, ceder la SD un momento antes de leer
                // para que el hilo de audio pueda rellenar sus buffers sin cortes.
                if (g_metaJob.audioPlaying.load())
                    svcSleepThread(35 * 1000000LL);

                // Esperar a que el resultado anterior sea consumido por el hilo principal.
                while (g_metaJob.resultReady.load()) svcSleepThread(5 * 1000000LL);

                size_t sl  = path.rfind('/');
                size_t dot = path.rfind('.');
                std::string fn   = (sl != std::string::npos) ? path.substr(sl + 1) : path;
                std::string stem = (dot != std::string::npos && dot > sl)
                                   ? fn.substr(0, fn.size() - (path.size() - dot))
                                   : fn;

                TrackMeta m = readTrackMetaText(path);
                applyTrackMetaDefaults(m, stem);

                LightLock_Lock(&g_metaJob.lock);
                if (gen == g_metaJob.workGen) {
                    g_metaJob.resultPath   = path;
                    g_metaJob.resultTitle  = m.title;
                    g_metaJob.resultArtist = m.artist;
                    g_metaJob.resultAlbum  = m.album;
                    g_metaJob.resultRGain  = m.replayGainDb;
                    g_metaJob.resultGen    = gen;
                    g_metaJob.resultReady.store(true);
                }
                LightLock_Unlock(&g_metaJob.lock);
                // Pausa post-lectura: deja ventana libre a la SD para el audio
                svcSleepThread(g_metaJob.audioPlaying.load() ? 30 * 1000000LL
                                                              :  5 * 1000000LL);
            } else {
                svcSleepThread(25 * 1000000LL);
            }
        }
    };
    Thread metaThread = threadCreate(metaThreadFn, nullptr, 32*1024,
                                     mainPrio+2, -1, false);

    auto refreshCover = [&](){
        const Track* cur = pl.current();
        std::string path = cur ? cur->path : "";
        if (path == coverForPath) return;
        coverForPath = path;
        currentCover.free();
        if (!path.empty()) {
            LightLock_Lock(&g_coverJob.lock);
            g_coverJob.requestPath = path;
            LightLock_Unlock(&g_coverJob.lock);
            g_coverJob.resultReady.store(false);
            g_coverJob.hasRequest.store(true);
        }
    };

    auto pollCover = [&](){
        if (!g_coverJob.resultReady.load()) return;
        LightLock_Lock(&g_coverJob.lock);
        DecodedPixels px    = std::move(g_coverJob.result);
        std::string forPath = g_coverJob.resultPath;
        g_coverJob.resultReady.store(false);
        LightLock_Unlock(&g_coverJob.lock);
        if (forPath == coverForPath && px.ok) {
            currentCover.free();
            currentCover = uploadPixelsToGpu(px);
        }
    };

    // -- Colores base (claves existentes en theme.cfg) --
    Color cBgTop  = theme.getColor("color.bg_top",     Color(20,20,28));
    Color cBgBot  = theme.getColor("color.bg_bottom",  Color(26,26,38));
    Color cText   = theme.getColor("color.text",       Color(237,237,239));
    Color cDim    = theme.getColor("color.text_dim",   Color(122,122,142));
    Color cAccent = theme.getColor("color.accent",     Color(90,200,170));
    Color cBar    = theme.getColor("color.progress",   Color(90,200,170));

    // -- Colores de la UI (claves nuevas en theme.cfg, con defaults acordes) --
    u32 cPanelBg   = theme.getColor("color.panel",     Color(17,17,32)).abgr();
    u32 cSepLine   = theme.getColor("color.separator", Color(37,37,58)).abgr();
    u32 cRowHlSong = theme.getColor("color.row_active",Color(45,45,60)).abgr();
    u32 cRowHlPl   = cRowHlSong;
    u32 cBtnNormal = theme.getColor("color.button",    Color(32,32,54)).abgr();
    u32 cBtnActive = cAccent.abgr();

    // Lambda para recargar colores y layout tras guardar un tema.
    auto reloadThemeColors = [&]() {
        cBgTop     = theme.getColor("color.bg_top",     Color(20,20,28));
        cBgBot     = theme.getColor("color.bg_bottom",  Color(26,26,38));
        cText      = theme.getColor("color.text",       Color(237,237,239));
        cDim       = theme.getColor("color.text_dim",   Color(122,122,142));
        cAccent    = theme.getColor("color.accent",     Color(90,200,170));
        cBar       = theme.getColor("color.progress",   Color(90,200,170));
        cPanelBg   = theme.getColor("color.panel",      Color(17,17,32)).abgr();
        cSepLine   = theme.getColor("color.separator",  Color(37,37,58)).abgr();
        cRowHlSong = theme.getColor("color.row_active", Color(45,45,60)).abgr();
        cRowHlPl   = cRowHlSong;
        cBtnNormal = theme.getColor("color.button",     Color(32,32,54)).abgr();
        cBtnActive = cAccent.abgr();
        showFilename = (theme.getFloat("settings.show_filename", 0.f) > 0.5f);
    };

    // Estado del editor de tema
    ThemeEditorState teState;

    bool shuffle = false;

    // -- Visualizador: 20 barras con fases distintas --
    const int NBARS = 20;
    float barPhase[NBARS], barVal[NBARS];
    for (int i = 0; i < NBARS; i++) {
        barPhase[i] = i * (6.2832f / NBARS);
        barVal[i]   = 0.f;
    }

    float clock = 0.f;
    const float DT = 1.f/60.f;

    // -----------------------------------------------------------------------
    // Constantes de layout - PANTALLA SUPERIOR (400x240)
    // -----------------------------------------------------------------------
    const float TOP_STATUS_H  = 14.f;
    const float TOP_PROG_H    = 18.f;
    const float TOP_CONTENT_Y = TOP_STATUS_H;                        // 14
    const float TOP_CONTENT_H = 240.f - TOP_STATUS_H - TOP_PROG_H;  // 208
    const float TOP_PROG_Y    = 240.f - TOP_PROG_H;                  // 222

    // Zona izquierda: caratula (42% = 168px) — tamano y borde desde theme.cfg
    const float ART_ZONE_W = 168.f;
    float ART_S      = theme.getFloat("layout.cover_size",   148.f);
    float ART_RADIUS = theme.getFloat("layout.cover_radius",   8.f);
    float ART_X      = (ART_ZONE_W - ART_S) * 0.5f;
    float ART_Y      = TOP_CONTENT_Y + (TOP_CONTENT_H - ART_S) * 0.5f;

    // Zona derecha: visualizador + info
    const float INFO_X     = ART_ZONE_W + 4.f;  // 172
    const float INFO_W     = 400.f - INFO_X - 4.f; // ~224

    // Visualizador (20 barras, altura a la mitad, centrado verticalmente)
    const float VIS_BAR_W   = 8.f;
    const float VIS_BAR_GAP = 3.f;
    const float VIS_TOTAL_W = NBARS * VIS_BAR_W + (NBARS-1) * VIS_BAR_GAP; // 217
    const float VIS_X0      = INFO_X + (INFO_W - VIS_TOTAL_W) * 0.5f;
    const float VIS_H       = 46.f;
    // Gap uniforme ~11px entre todos los elementos del panel derecho.
    // Margen top ≈ margen bottom ≈ 23px → layout simétrico en los 208px de contenido.
    const float VIS_Y_BOT   = TOP_CONTENT_Y + 69.f;   // vis top: y=37, bot: y=83

    // Texto alineado con la caja de barras, gap uniforme
    const float TEXT_X      = VIS_X0;
    const float TEXT_W      = VIS_TOTAL_W;
    const float SONG_TITLE_Y = TOP_CONTENT_Y + 80.f;   // y=94  — 11px bajo visualizador
    const float SONG_ARST_Y  = TOP_CONTENT_Y + 106.f;  // y=120 — +11px gap
    const float SONG_ALBUM_Y = TOP_CONTENT_Y + 129.f;  // y=143 — +11px gap


    // -----------------------------------------------------------------------
    // Constantes de layout - PANTALLA INFERIOR (320x240)
    // -----------------------------------------------------------------------
    const float HEADER_H       = 18.f;      // +2px: espacio para botones sin desborde
    const float LIST_LINE_H    = 22.f;
    const int   LIST_MAX_LINES = 7;        // 7 * 22 = 154px
    const float LIST_Y0        = HEADER_H; // lista empieza bajo el header
    const float LIST_H         = LIST_MAX_LINES * LIST_LINE_H;  // 154
    const float NUM_W          = 24.f;     // ancho columna numero / icono play

    // Barra de seek (interactiva)
    const float SEEK_ZONE_Y = LIST_Y0 + LIST_H + 8.f;  // 180
    const float SEEK_ZONE_H = 22.f;
    const float SEEK_X      = 36.f;
    const float SEEK_Y      = SEEK_ZONE_Y + 8.f;
    const float SEEK_W      = 228.f;

    // Boton saltar a cancion actual
    const float JUMP_W = 20.f, JUMP_H = 13.f;
    const float JUMP_X = 292.f;
    const float JUMP_Y = (HEADER_H - JUMP_H) * 0.5f;

    // Boton de busqueda (lupa), justo a la izquierda del Jump
    const float SRCH_W = 28.f, SRCH_H = 13.f;
    const float SRCH_X = JUMP_X - SRCH_W - 2.f;   // 262
    const float SRCH_Y = (HEADER_H - SRCH_H) * 0.5f;

    // Controles (5 botones)
    const float CTRL_ZONE_Y = SEEK_ZONE_Y + SEEK_ZONE_H + 2.f;  // 202
    const float CTRL_H      = 36.f;

    // -- Barra de botones: 320x36, encaja exacto en el area de controles --
    // Layout: 5px borde + 58px btn + 5px gap ... + 5px borde = 320px
    //         5px borde + 26px btn + 5px borde               = 36px
    // Orden botones: 0=shuffle, 1=prev, 2=play/pause, 3=next, 4=repeat
    static const float kBtnPX[5] = { 5.f, 68.f, 131.f, 194.f, 257.f };
    static const float kBtnPW    = 58.f;
    static const float kBtnPY    = 5.f;    // offset vertical dentro del PNG
    static const float kBtnPH    = 26.f;   // alto del boton dentro del PNG
    // Colores de botones
    const u32 kColOff    = C2D_Color32(0x34, 0x34, 0x39, 0xFF); // inactivo  relleno
    const u32 kBorderOff = C2D_Color32(0x4C, 0x4D, 0x51, 0xFF); // inactivo  borde
    const u32 kColOn     = C2D_Color32(0x25, 0x38, 0x37, 0xFF); // activo    relleno
    const u32 kBorderOn  = C2D_Color32(0x64, 0xD6, 0xB6, 0xFF); // activo    borde
    const u32 kColPres   = C2D_Color32(0x3A, 0x58, 0x50, 0xFF); // presionado relleno (mas claro)
    // presionado borde = kBorderOn

    // Columna izquierda: playlists (ancho animado)
    const float PL_COL_FULL = 90.f;
    const float PL_SB_W     = 5.f;
    const float SEP_COL_W   = 2.f;
    // Columna derecha: siempre termina en x=319
    const float SONG_SB_W   = 5.f;
    const float SONG_SB_X   = 314.f;  // fijo en el borde derecho

    // Selector (pantalla superior — grid de playlists con scroll)
    const int   SEL_COLS         = 3;
    const float SEL_CELL         = 110.f, SEL_ICON = 96.f;
    const float SEL_X0           = 28.f,  SEL_Y0   = 30.f;
    const int   SEL_VISIBLE_ROWS = 2;     // filas visibles en la pantalla superior
    int selIndex     = 0;
    int selScrollRow = 0;   // primera fila visible (scroll del grid)

    // Panel inferior del selector: 0=menu, 1=atajos, 2=acerca de
    int selBotView = 0;

    // -----------------------------------------------------------------------
    // Estado de animacion / UI
    // -----------------------------------------------------------------------
    bool  showPlCol   = true;
    float plColAnimF  = 1.f;   // 0=oculto, 1=visible

    bool  draggingBar     = false;
    float dragFrac        = 0.f;
    bool  nextPreloaded   = false;  // true si ya se llamo setNext() para la pista actual
    std::string lastGainPath;       // ultima ruta a la que se aplico ReplayGain

    // Modal de opciones de cancion
    enum class SongMenuState { None, Main, PlPicker, Loading, Search };
    SongMenuState songMenuState  = SongMenuState::None;
    int  songMenuTrackIdx = -1;
    bool songMenuIsMove   = false;
    float songMenuPlScroll = 0.f;
    int  tzModalBtn  = -1;

    // Estado del buscador
    std::string      searchQuery;
    std::vector<int> searchResults;   // indices de orden que coinciden
    float            searchScrollF = 0.f;
    int              searchCursor  = 0;

    // Operacion de archivo pendiente (se ejecuta tras C3D_FrameEnd con pantalla de carga)
    bool pendingIsDelete = false;
    int  pendingPlIdx    = -1;

    // Aviso transitorio (toast) tras una operacion de archivo. Se mide en
    // frames y se decrementa una vez por iteracion del bucle principal.
    std::string toastMsg;
    int  toastTimer = 0;   // > 0 mientras el aviso es visible
    bool toastError = false;
    auto setToast = [&](const std::string& m, bool err){
        toastMsg = m; toastError = err; toastTimer = 180;   // ~3 s a 60 fps
    };

    // Cursor de navegacion con D-pad en el reproductor
    int playerFocus = 1;   // 0 = columna playlists, 1 = columna canciones
    int songCursor  = 0;   // indice en el orden de reproduccion
    int plCursor    = 0;   // indice en el catalogo

    // Cursor de navegacion dentro del modal
    int songMenuCursor  = 0;  // opcion activa en el modal principal (0-3)
    int plPickerCursor  = 0;  // fila activa en el selector de playlists

    // Bateria y hora (actualizacion periodica)
    u8  battLevel        = 0;   // porcentaje 0-100 via MCUHWC
    u8  battCharging     = 0;   // 1 si esta cargando
    int battUpdateTimer  = 0;
    int timeUpdateTimer  = 0;
    char statusTimeStr[12] = "--:--";
    char statusDateStr[12] = "--/--";

    // Estado de auriculares (sondeo cada 30 frames ~0.5s)
    // Reg 0x0F del MCU I2C Device3: bit 0x02 = auriculares conectados
    // Ref: https://www.3dbrew.org/wiki/I2C_Registers#Device_3
    auto checkHeadphone = []() -> bool {
        bool inserted = false;
        DSP_GetHeadphoneStatus(&inserted);
        return inserted;
    };
    bool headphoneConnected  = checkHeadphone();
    int  headphoneCheckTimer = 0;

    // Microcortes de la pantalla tactil
    bool touchActivePrev   = false;
    int  touchReleaseGrace = 0;

    // Gesto tactil
    enum class TZone {
        None, Ctrl, Progress, Jump, SearchBtn,
        PlList, PlSB,
        SongList, SongSB
    };
    TZone tzActive   = TZone::None;
    float tzStartX   = 0.f, tzStartY = 0.f;
    float tzLastY    = 0.f;
    float tzVelocity = 0.f;
    bool  tzMoved    = false;
    int   tzTapRow   = -1;
    int   tzTapBtn   = -1;

    // Determina zona tactil en la pantalla inferior del reproductor.
    // plColW: ancho actual de la columna de playlists (puede estar animando).
    auto getZone = [&](int tx, int ty, float plColW) -> TZone {
        // Controles (y inferior)
        if (ty >= (int)CTRL_ZONE_Y) return TZone::Ctrl;
        // Seek bar
        if (ty >= (int)SEEK_ZONE_Y) return TZone::Progress;
        // Header
        if (ty < (int)LIST_Y0) {
            if (tx >= (int)JUMP_X && tx < (int)(JUMP_X+JUMP_W)) return TZone::Jump;
            if (tx >= (int)SRCH_X && tx < (int)(SRCH_X+SRCH_W)) return TZone::SearchBtn;
            return TZone::None;
        }
        // Lista
        if (ty < (int)(LIST_Y0 + LIST_H)) {
            float sepX = plColW + SEP_COL_W;
            if (plColW > 4.f) {
                float sbX = plColW - PL_SB_W;
                if (tx >= (int)sbX && tx < (int)plColW) return TZone::PlSB;
                if (tx < (int)sepX) return TZone::PlList;
            }
            if (tx >= (int)SONG_SB_X) return TZone::SongSB;
            return TZone::SongList;
        }
        return TZone::None;
    };


    enum class Screen { Selector, Player, ThemeEditor };
    Screen screen = Screen::Selector;

    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // Lambdas del modal
    // -----------------------------------------------------------------------
    // Solo fija el estado; la operacion real ocurre en doFileOp tras el frame.
    auto execModalMain = [&](int opt) {
        if (opt == 0) {
            // ---- Like / Unlike ----
            const Track* mt = viewPl.trackAtOrder((size_t)songMenuTrackIdx);
            if (mt) {
                std::string key = FavoritesDB::pathToKey(mt->path);
                bool nowLiked = favDB.toggle(key);
                catalog.setFavoritesCount(favDB.count());
                songLikedCacheDirty = true;
                // Si estamos viendo favoritos, recargamos la vista (y pl si es el mismo)
                if (activePlIdx >= 0) {
                    const PlaylistEntry* ape = catalog.at((size_t)activePlIdx);
                    if (ape && ape->isFavorites) {
                        std::vector<std::string> paths;
                        favDB.buildPaths(paths);
                        haveView = viewPl.loadFromPaths("Favoritos", paths);
                        if (playingPlIdx == activePlIdx)
                            haveMusic = pl.loadFromPaths("Favoritos", paths);
                        startViewDurationScan();
                        if (playingPlIdx == activePlIdx) startDurationScan();
                        int mx = (int)viewPl.size() - LIST_MAX_LINES; if (mx < 0) mx = 0;
                        if (songScrollF > (float)mx) { songScrollF=(float)mx; songScrollV=0.f; }
                        if (songCursor >= (int)viewPl.size()) songCursor = (int)viewPl.size()-1;
                    }
                }
                setToast(nowLiked ? "Agregado a Favoritos" : "Quitado de Favoritos", false);
            }
            songMenuState = SongMenuState::None;
        } else if (opt == 1) {
            // ---- Copiar ----
            songMenuIsMove   = false;
            pendingIsDelete  = false;
            songMenuState    = SongMenuState::PlPicker;
            // El picker muestra playlists reales (indice 1+), cursor empieza en 1
            plPickerCursor   = (activePlIdx >= 1) ? activePlIdx : 1;
            int pickTotal    = (int)catalog.size() - 1;  // excluye favoritos (idx 0)
            int mx           = pickTotal - 8; if (mx < 0) mx = 0;
            songMenuPlScroll = clampf((float)(plPickerCursor - 1 - 3), 0.f, (float)mx);
        } else if (opt == 2) {
            // ---- Mover ----
            songMenuIsMove   = true;
            pendingIsDelete  = false;
            songMenuState    = SongMenuState::PlPicker;
            plPickerCursor   = (activePlIdx >= 1) ? activePlIdx : 1;
            int pickTotal    = (int)catalog.size() - 1;
            int mx           = pickTotal - 8; if (mx < 0) mx = 0;
            songMenuPlScroll = clampf((float)(plPickerCursor - 1 - 3), 0.f, (float)mx);
        } else if (opt == 3) {
            // ---- Eliminar ----
            pendingIsDelete = true;
            pendingPlIdx    = -1;
            songMenuState   = SongMenuState::Loading;
        } else {
            songMenuState = SongMenuState::None;  // Cancelar
        }
    };

    // Fija la operacion copy/move y entra en Loading.
    // plIdx es un indice del catalogo (siempre >= 1, los favoritos en idx 0 se excluyen).
    auto execModalPick = [&](int plIdx) {
        const PlaylistEntry* pe = catalog.at((size_t)plIdx);
        if (!pe || pe->isFavorites) return;  // no se puede copiar/mover a favoritos
        pendingIsDelete = false;
        pendingPlIdx    = plIdx;
        songMenuState   = SongMenuState::Loading;
    };

    // Ejecuta la operacion pendiente (llamado DESPUES de C3D_FrameEnd).
    auto doFileOp = [&]() {
        bool activeIsFav = (activePlIdx >= 0 && activePlIdx < (int)catalog.size() &&
                            catalog.at((size_t)activePlIdx) &&
                            catalog.at((size_t)activePlIdx)->isFavorites);

        std::string activeFolder;
        if (!activeIsFav && activePlIdx >= 0 && activePlIdx < (int)catalog.size())
            if (const PlaylistEntry* ae = catalog.at((size_t)activePlIdx))
                activeFolder = ae->folder;

        // Helper: recarga viewPl (y pl si esta reproduciendo el mismo playlist)
        auto reloadActiveView = [&]() {
            if (activeIsFav) {
                std::vector<std::string> paths;
                favDB.buildPaths(paths);
                haveView = viewPl.loadFromPaths("Favoritos", paths);
                if (playingPlIdx == activePlIdx)
                    haveMusic = pl.loadFromPaths("Favoritos", paths);
            } else {
                haveView = viewPl.load(activeFolder);
                if (playingPlIdx == activePlIdx)
                    haveMusic = pl.load(activeFolder);
            }
            songLikedCacheDirty = true;
        };

        if (pendingIsDelete) {
            // ---- Eliminar ----
            const Track* t = viewPl.trackAtOrder((size_t)songMenuTrackIdx);
            if (t) {
                bool wasCur = (pl.current() && t->path == pl.current()->path);
                std::string delKey = FavoritesDB::pathToKey(t->path);
                if (wasCur && audioOk) audio.stop();
                remove(t->path.c_str());
                if (favDB.isLiked(delKey)) {
                    favDB.toggle(delKey);
                    catalog.setFavoritesCount(favDB.count());
                }
                reloadActiveView();
                startViewDurationScan();
                if (playingPlIdx == activePlIdx) startDurationScan();
                int mx = (int)viewPl.size() - LIST_MAX_LINES; if (mx < 0) mx = 0;
                if (songScrollF > (float)mx) { songScrollF = (float)mx; songScrollV = 0.f; }
                if (songCursor >= (int)viewPl.size()) songCursor = (int)viewPl.size() - 1;
                if (wasCur && haveMusic && audioOk && pl.current())
                    audio.play(pl.current()->path);
                refreshCover();
                setToast("Cancion eliminada", false);
            }
        } else {
            // ---- Copiar / Mover ----
            const Track* t = viewPl.trackAtOrder((size_t)songMenuTrackIdx);
            if (t && pendingPlIdx >= 0 && pendingPlIdx < (int)catalog.size()) {
                const PlaylistEntry* dest = catalog.at((size_t)pendingPlIdx);
                if (dest) {
                    std::string destFolder = dest->folder;
                    size_t sl = t->path.rfind('/');
                    std::string fname = (sl != std::string::npos)
                                        ? t->path.substr(sl + 1) : t->path;
                    std::string srcPath = t->path;
                    std::string destDir = "sdmc:/3ds/MonPlayer3ds/playlists/" + destFolder;
                    std::string dstPath = destDir + "/" + fname;

                    bool wasCur     = (pl.current() && t->path == pl.current()->path);
                    bool wasPlaying = audioOk && !audio.isPaused() && audio.hasTrack();

                    if (dstPath == srcPath || destFolder == activeFolder) {
                        setToast("Destino igual al origen", true);
                    } else if (fileSizeOf(dstPath) >= 0) {
                        setToast("Ya existe en " + destFolder, true);
                    } else {
                        if (wasCur && audioOk) audio.stop();
                        mkdir(destDir.c_str(), 0777);
                        bool ok = copyFile(srcPath, dstPath);
                        if (ok) {
                            if (songMenuIsMove) {
                                std::string oldKey = FavoritesDB::pathToKey(srcPath);
                                std::string newKey = FavoritesDB::pathToKey(dstPath);
                                favDB.updateKey(oldKey, newKey);
                                catalog.setFavoritesCount(favDB.count());
                                remove(srcPath.c_str());
                                reloadActiveView();
                                startViewDurationScan();
                                if (playingPlIdx == activePlIdx) startDurationScan();
                                int mx = (int)viewPl.size() - LIST_MAX_LINES; if (mx < 0) mx = 0;
                                if (songScrollF > (float)mx) { songScrollF=(float)mx; songScrollV=0.f; }
                                if (songCursor >= (int)viewPl.size()) songCursor = (int)viewPl.size()-1;
                                if (wasCur && haveMusic && audioOk && pl.current())
                                    audio.play(pl.current()->path);
                                setToast("Movido a " + destFolder, false);
                            } else {
                                if (wasCur && wasPlaying && audioOk && pl.current())
                                    audio.play(pl.current()->path);
                                setToast("Copiado a " + destFolder, false);
                            }
                            refreshCover();
                        } else {
                            setToast("Error: no se pudo copiar", true);
                            if (wasCur && wasPlaying && audioOk && pl.current())
                                audio.play(pl.current()->path);
                        }
                    }
                }
            }
        }

        catalog.refreshCounts();
        catalog.setFavoritesCount(favDB.count());

        if (activeIsFav) {
            activePlIdx = 0;
        } else {
            activePlIdx = -1;
            for (int i = 0; i < (int)catalog.size(); ++i) {
                if (const PlaylistEntry* e = catalog.at((size_t)i)) {
                    if (!e->isFavorites && e->folder == activeFolder) {
                        activePlIdx = i; break;
                    }
                }
            }
        }
        if (plCursor >= (int)catalog.size()) plCursor = (int)catalog.size() - 1;
        if (plCursor < 0) plCursor = 0;

        songMenuState = SongMenuState::None;
    };

    // Extrae el nombre de archivo sin extension de una ruta.
    auto filenameStem = [](const std::string& path) -> std::string {
        size_t sl  = path.rfind('/');
        size_t dot = path.rfind('.');
        std::string fn = (sl != std::string::npos) ? path.substr(sl + 1) : path;
        if (dot != std::string::npos && dot > sl)
            fn = fn.substr(0, fn.size() - (path.size() - dot));
        return fn;
    };

    // Reproduce la cancion en el indice viewIdx de viewPl.
    // Si viewPl es distinto a pl, sincroniza pl con viewPl antes de reproducir.
    auto playFromView = [&](int viewIdx) {
        if (viewIdx < 0 || viewIdx >= (int)viewPl.size()) return;
        if (activePlIdx != playingPlIdx) {
            const PlaylistEntry* pe = (activePlIdx >= 0 && activePlIdx < (int)catalog.size())
                                      ? catalog.at((size_t)activePlIdx) : nullptr;
            if (!pe) return;
            pl.saveMetaCache();
            haveMusic    = loadPE(pe, pl);
            pl.setRepeat(viewPl.repeat());
            pl.setShuffle(shuffle);
            playingPlIdx = activePlIdx;
            if (!showFilename) startMetaScan();
            startDurationScan();
            if (pe->isFavorites) saveSession("__favorites__");
            else saveSession(pe->folder);
        }
        const Track* vt = viewPl.trackAtOrder((size_t)viewIdx);
        if (!vt) return;
        const std::string& target = vt->path;
        for (size_t si = 0; si < pl.size(); ++si) {
            const Track* pt = pl.trackAtOrder(si);
            if (pt && pt->path == target) {
                const Track* t = pl.jumpToOrder(si);
                if (t && audioOk) { audio.play(t->path); refreshCover(); nextPreloaded = false; }
                return;
            }
        }
    };

    // -----------------------------------------------------------------------
    // Restaurar ultima sesion (playlist + posicion + orden de shuffle)
    // -----------------------------------------------------------------------
    {
        SessionInfo si = loadSession();
        if (!si.folder.empty()) {
            bool restored = false;
            if (si.folder == "__favorites__") {
                if (!catalog.empty()) { openPlaylist(0); restored = true; }
            } else {
                for (int i = 0; i < (int)catalog.size(); ++i) {
                    const PlaylistEntry* pe = catalog.at((size_t)i);
                    if (pe && !pe->isFavorites && pe->folder == si.folder) {
                        openPlaylist((size_t)i);
                        restored = true;
                        break;
                    }
                }
            }
            // Restaurar orden de shuffle si coincide con el tamano actual
            if (restored && !si.order.empty()) {
                pl.setOrder(si.order, si.pos);
                viewPl.setOrder(si.order, si.pos);
            }
        }
    }

    // -----------------------------------------------------------------------
    // BUCLE PRINCIPAL
    // -----------------------------------------------------------------------
    while (aptMainLoop()) {
        hidScanInput();
        u32 kDown = hidKeysDown();
        u32 kHeld = hidKeysHeld();
        // START sale de la app solo fuera del editor de tema
        if ((kDown & KEY_START) && screen != Screen::ThemeEditor) break;

        // L/R cambian de pista incluso con la tapa cerrada
        if (screen == Screen::Player && haveMusic) {
            if (kDown & KEY_R) { const Track* t=pl.next(); if(t&&audioOk) audio.play(t->path); if(activePlIdx==playingPlIdx) songCursor=(int)pl.currentOrderIndex(); nextPreloaded=false; }
            if (kDown & KEY_L) { const Track* t=pl.prev(); if(t&&audioOk) audio.play(t->path); if(activePlIdx==playingPlIdx) songCursor=(int)pl.currentOrderIndex(); nextPreloaded=false; }
        }

        u8 shellState = 1;
        PTMU_GetShellState(&shellState);
        bool lidClosed = (shellState == 0);

        if (lidClosed) {
            // Caso 1: tapa cerrada sin auriculares → pausar
            // Caso 2: tapa cerrada con auriculares → seguir reproduciendo
            // Caso 3: tapa cerrada con auriculares, se desconectan → pausar
            bool hp = checkHeadphone();
            if (audioOk && !hp && !audio.isPaused())
                audio.togglePause();
            headphoneConnected = hp;

            if (audioOk && audio.finished()) {
                audio.clearFinished();
                const Track* t = pl.next();
                if (t) audio.play(t->path);
            }
            // Gapless en lid-closed: pre-cargar siguiente si quedan < 5s
            if (audioOk && audio.hasTrack()) {
                double dur = audio.durationSeconds();
                double pos = audio.positionSeconds();
                if (dur > 0.0 && (dur - pos) < 5.0 && !nextPreloaded) {
                    const Track* nxt = pl.peekNext();
                    if (nxt) audio.setNext(nxt->path);
                    nextPreloaded = true;
                }
            }
            if (audioOk && audio.trackSwitched()) {
                audio.clearTrackSwitched();
                pl.next();
                nextPreloaded = false;
            }
            g_metaJob.audioPlaying.store(audioOk && audio.hasTrack() && !audio.isPaused());
            refreshCover();
            pollDurations();
            pollMeta();
            svcSleepThread(50 * 1000000LL);
            continue;
        }

        // Caso 4: tapa abierta, se desconectan los auriculares → pausar
        if (audioOk && ++headphoneCheckTimer >= 30) {
            headphoneCheckTimer = 0;
            bool hp = checkHeadphone();
            if (headphoneConnected && !hp && !audio.isPaused())
                audio.togglePause();
            headphoneConnected = hp;
        }

        // Gapless: pre-cargar siguiente pista cuando quedan ~3s
        if (audioOk && haveMusic && audio.hasTrack() && !audio.isPaused()) {
            double dur = audio.durationSeconds();
            double pos = audio.positionSeconds();
            if (dur > 0.0 && (dur - pos) < 3.0 && !nextPreloaded) {
                const Track* nxt = pl.peekNext();
                if (nxt) audio.setNext(nxt->path);
                nextPreloaded = true;
            } else if (dur <= 0.0 || (dur - pos) >= 3.0) {
                nextPreloaded = false;
            }
        }

        // Gapless: el engine cambio de pista sin pasar por finished_ → actualizar UI
        if (audioOk && audio.trackSwitched()) {
            audio.clearTrackSwitched();
            const Track* t = pl.next();
            if (t) {
                if (activePlIdx == playingPlIdx) songCursor = (int)pl.currentOrderIndex();
                refreshCover();
                startDurationScan();
            }
            nextPreloaded = false;
        }

        // ReplayGain + historial: se ejecutan al detectar cambio de pista activa
        if (audioOk) {
            const Track* cur = pl.current();
            std::string curPath = cur ? cur->path : "";
            if (curPath != lastGainPath) {
                if (cur) {
                    audio.setGain(cur->replayGainDb);
                    logHistory(cur->title, cur->artist, cur->path);
                } else {
                    audio.setGain(0.0f);
                }
                lastGainPath = curPath;
            }
        }

        // == THEME EDITOR ==
        if (screen == Screen::ThemeEditor) {
            bool saved = false;
            bool stillIn = teUpdate(teState, kDown, hidKeysHeld(), saved);
            if (!stillIn) {
                if (saved) {
                    theme.load("default");
                    reloadThemeColors();
                    ART_S      = theme.getFloat("layout.cover_size",   124.f);
                    ART_RADIUS = theme.getFloat("layout.cover_radius",   6.f);
                    ART_X      = (ART_ZONE_W - ART_S) * 0.5f;
                    ART_Y      = TOP_CONTENT_Y + (TOP_CONTENT_H - ART_S) * 0.5f;
                }
                screen = Screen::Selector;
            }
            clock += DT;
            C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
            u32 bgT = teState.params.size() > 0 ? teState.params[0].colorVal.abgr() : cBgTop.abgr();
            u32 bgB = teState.params.size() > 1 ? teState.params[1].colorVal.abgr() : cBgBot.abgr();
            C2D_TargetClear(top, bgT); C2D_SceneBegin(top);
            teDrawTop(textBuf, teState);
            C2D_TargetClear(bot, bgB); C2D_SceneBegin(bot);
            teDrawBot(textBuf, teState);
            C3D_FrameEnd(0);
            continue;
        }

        // == SELECTOR ==
        if (screen == Screen::Selector) {
            int total    = (int)catalog.size();
            int totalRows = (total + SEL_COLS - 1) / SEL_COLS;

            Color acc = theme.getColor("color.accent",   Color(82,196,162));
            Color txt = theme.getColor("color.text",     Color(238,238,238));
            Color dim = theme.getColor("color.text_dim", Color(130,130,145));

            // -- Atajo rapido SELECT -> Ajustes --
            if (kDown & KEY_SELECT) {
                teInit(teState, theme);
                screen = Screen::ThemeEditor;
                C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
                C2D_TargetClear(top, cBgTop.abgr()); C2D_SceneBegin(top);
                teDrawTop(textBuf, teState);
                C2D_TargetClear(bot, cBgBot.abgr()); C2D_SceneBegin(bot);
                teDrawBot(textBuf, teState);
                C3D_FrameEnd(0);
                continue;
            }

            // -- Panel inferior: B vuelve al menu desde sub-vistas --
            if ((kDown & KEY_B) && selBotView != 0) {
                selBotView = 0;
            }

            // -- Navegacion D-pad: SIEMPRE mueve el grid superior --
            if (total > 0 && selBotView == 0) {
                if (kDown & KEY_RIGHT) selIndex = (selIndex + 1) % total;
                if (kDown & KEY_LEFT)  selIndex = (selIndex - 1 + total) % total;
                if (kDown & KEY_DOWN)  selIndex = (selIndex + SEL_COLS < total) ? selIndex + SEL_COLS : selIndex;
                if (kDown & KEY_UP)    selIndex = (selIndex - SEL_COLS >= 0)    ? selIndex - SEL_COLS : selIndex;
                if (kDown & KEY_A)     { openPlaylist((size_t)selIndex); screen = Screen::Player; touchActivePrev = true; }
            }

            // -- Ajuste de scroll para seguir al cursor --
            {
                int curRow = selIndex / SEL_COLS;
                if (curRow >= selScrollRow + SEL_VISIBLE_ROWS) selScrollRow = curRow - SEL_VISIBLE_ROWS + 1;
                if (curRow <  selScrollRow)                    selScrollRow = curRow;
                if (selScrollRow < 0) selScrollRow = 0;
                int maxScroll = totalRows - SEL_VISIBLE_ROWS;
                if (selScrollRow > maxScroll) selScrollRow = (maxScroll > 0) ? maxScroll : 0;
            }

            // -- Toque en pantalla inferior (320x240 = touchscreen) --
            touchPosition ts; hidTouchRead(&ts);
            if (kDown & KEY_TOUCH) {
                int tx2 = ts.px, ty2 = ts.py;

                if (selBotView == 0) {
                    // Botones del menu
                    static const float kBtnY[3] = {28.f, 94.f, 160.f};
                    static const float kBtnH    = 56.f;
                    for (int i = 0; i < 3; ++i) {
                        if (tx2 >= 10 && tx2 < 310 &&
                            ty2 >= (int)kBtnY[i] && ty2 < (int)(kBtnY[i] + kBtnH)) {
                            if (i == 0) {
                                teInit(teState, theme);
                                screen = Screen::ThemeEditor;
                                C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
                                C2D_TargetClear(top, cBgTop.abgr()); C2D_SceneBegin(top);
                                teDrawTop(textBuf, teState);
                                C2D_TargetClear(bot, cBgBot.abgr()); C2D_SceneBegin(bot);
                                teDrawBot(textBuf, teState);
                                C3D_FrameEnd(0);
                                goto selContinue;
                            } else {
                                selBotView = i;  // 1=atajos, 2=acerca de
                            }
                        }
                    }
                } else {
                    // Boton volver (en sub-vistas)
                    if (ty2 >= 220 && tx2 >= 10 && tx2 < 310)
                        selBotView = 0;
                }
            }

            clock += DT;

            // ================================================================
            // RENDER PANTALLA SUPERIOR (400x240) — grid con scroll
            // ================================================================
            C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
            C2D_TargetClear(top, cBgTop.abgr()); C2D_SceneBegin(top);

            // Header
            C2D_DrawRectSolid(0, 0, 0.2f, 400.f, 26.f, C2D_Color32(0x14,0x14,0x20,0xFF));
            C2D_DrawRectSolid(0, 26.f, 0.25f, 400.f, 1.f, C2D_Color32(0x30,0x30,0x45,0xFF));
            uiDrawTextEllipsis(textBuf, "MonPlayer3ds", 8.f, 6.f, 120.f, 0.44f, acc.abgr(), 0.3f);

            // Nombre de la playlist seleccionada en el header
            if (!catalog.empty()) {
                const PlaylistEntry* pe = catalog.at(selIndex);
                if (pe) {
                    const char* selName = pe->isFavorites ? "Favoritos" : pe->folder.c_str();
                    char hdrInfo[80]; snprintf(hdrInfo, sizeof(hdrInfo), "%s  (%d)", selName, pe->trackCount);
                    u32 hdrCol = pe->isFavorites ? C2D_Color32(0xFF,0x80,0xA0,0xFF) : txt.abgr();
                    uiDrawTextEllipsis(textBuf, hdrInfo, 130.f, 6.f, 240.f, 0.44f, hdrCol, 0.3f);
                }
            }

            // Indicadores de scroll (flechas a la derecha del header)
            if (selScrollRow > 0) {
                // Triangulo arriba
                C2D_DrawTriangle(390.f, 4.f,  acc.abgr(),
                                 396.f, 14.f, acc.abgr(),
                                 384.f, 14.f, acc.abgr(), 0.4f);
            }
            if (selScrollRow + SEL_VISIBLE_ROWS < totalRows) {
                // Triangulo abajo
                C2D_DrawTriangle(384.f, 13.f, acc.abgr(),
                                 396.f, 13.f, acc.abgr(),
                                 390.f, 22.f, acc.abgr(), 0.4f);
            }

            // Grid de iconos (solo filas visibles)
            if (catalog.empty() || (catalog.size() == 1 && catalog.at(0)->isFavorites && favDB.count() == 0)) {
                uiDrawTextEllipsis(textBuf, "No hay playlists en sdmc:/3ds/MonPlayer3ds/playlists/",
                                   20.f, 108.f, 360.f, 0.46f, dim.abgr(), 0.5f);
            }
            for (int i = 0; i < total; ++i) {
                int col = i % SEL_COLS;
                int row = i / SEL_COLS;
                if (row < selScrollRow || row >= selScrollRow + SEL_VISIBLE_ROWS) continue;
                int visRow = row - selScrollRow;
                float cx = SEL_X0 + col * SEL_CELL;
                float cy = SEL_Y0 + visRow * SEL_CELL;
                bool sel = (i == selIndex);
                const PlaylistEntry* pe = catalog.at(i);
                if (!pe) continue;
                if (sel)
                    drawRoundRectBorder(cx-5.f, cy-5.f, 0.3f, SEL_ICON+10.f, SEL_ICON+10.f,
                                        6.f, C2D_Color32(0x20,0x20,0x32,0xFF), acc.abgr(), 2.f);
                // Icono de favoritos: corazon en lugar de imagen
                if (pe->isFavorites) {
                    u32 hcol = sel ? acc.abgr() : C2D_Color32(0xCC,0x50,0x70,0xFF);
                    float hx = cx + SEL_ICON*0.5f - 18.f;
                    float hy = cy + SEL_ICON*0.5f - 18.f;
                    drawRoundRect(hx,      hy,      0.5f, 17.f, 14.f, 7.f, hcol);
                    drawRoundRect(hx+16.f, hy,      0.5f, 17.f, 14.f, 7.f, hcol);
                    C2D_DrawTriangle(hx-2.f,  hy+9.f,  hcol,
                                     hx+35.f, hy+9.f,  hcol,
                                     hx+16.5f,hy+26.f, hcol, 0.5f);
                    drawRoundRect(cx, cy, 0.45f, SEL_ICON, SEL_ICON, 6.f,
                                  C2D_Color32(0x30,0x18,0x22,0xFF));
                    drawRoundRect(hx,      hy,      0.5f, 17.f, 14.f, 7.f, hcol);
                    drawRoundRect(hx+16.f, hy,      0.5f, 17.f, 14.f, 7.f, hcol);
                    C2D_DrawTriangle(hx-2.f,  hy+9.f,  hcol,
                                     hx+35.f, hy+9.f,  hcol,
                                     hx+16.5f,hy+26.f, hcol, 0.5f);
                } else {
                    const LoadedImage& iconImg = pe->hasIcon() ? pe->icon : defaultPlaylistImg;
                    uiDrawGridTile(iconImg, cx, cy, 0.5f, SEL_ICON, 6.f, 0xFF30303E, 3.f, 3.f);
                }
            }

            // ================================================================
            // RENDER PANTALLA INFERIOR (320x240) — panel de control
            // ================================================================
            C2D_TargetClear(bot, cBgBot.abgr()); C2D_SceneBegin(bot);

            if (selBotView == 0) {
                // ---- Vista principal: 3 botones ----
                // Hint superior
                uiDrawTextEllipsis(textBuf, "Selecciona una playlist en la pantalla superior",
                                   10.f, 8.f, 300.f, 0.38f, dim.abgr(), 0.3f);

                static const float kBtnY[3] = {28.f, 94.f, 160.f};
                static const float kBtnH    = 56.f;
                static const char* kBtnL[3] = {
                    "Ajustes de tema",
                    "Atajos de teclado",
                    "Acerca de"
                };
                static const char* kBtnSub[3] = {
                    "Personaliza colores y estilos",
                    "Ver todos los controles",
                    "Informacion de la app"
                };
                for (int i = 0; i < 3; ++i) {
                    bool isPress = (kHeld & KEY_TOUCH) && ts.px >= 10 && ts.px < 310 &&
                                   ts.py >= (int)kBtnY[i] && ts.py < (int)(kBtnY[i]+kBtnH);
                    u32 fill   = isPress ? C2D_Color32(0x25,0x38,0x37,0xFF)
                                         : C2D_Color32(0x18,0x18,0x28,0xFF);
                    u32 border = isPress ? acc.abgr() : C2D_Color32(0x35,0x35,0x50,0xFF);
                    drawRoundRectBorder(10.f, kBtnY[i], 0.4f, 300.f, kBtnH, 8.f, fill, border, 1.5f);
                    // Indicador de color a la izquierda
                    drawRoundRect(14.f, kBtnY[i]+10.f, 0.5f, 4.f, kBtnH-20.f, 2.f, acc.abgr());
                    uiDrawTextEllipsis(textBuf, kBtnL[i],   24.f, kBtnY[i]+10.f, 280.f, 0.48f, txt.abgr(), 0.5f);
                    uiDrawTextEllipsis(textBuf, kBtnSub[i], 24.f, kBtnY[i]+32.f, 280.f, 0.38f, dim.abgr(), 0.5f);
                }
                // Hint inferior
                uiDrawTextEllipsis(textBuf, "D-pad + A para navegar el grid   START=salir",
                                   10.f, 222.f, 300.f, 0.36f, dim.abgr(), 0.3f);

            } else if (selBotView == 1) {
                // ---- Vista atajos ----
                C2D_DrawRectSolid(0, 0, 0.2f, 320.f, 20.f, C2D_Color32(0x14,0x14,0x20,0xFF));
                uiDrawTextEllipsis(textBuf, "Atajos de teclado", 8.f, 3.f, 240.f, 0.44f, acc.abgr(), 0.3f);
                uiDrawTextEllipsis(textBuf, "B=volver", 248.f, 3.f, 68.f, 0.38f, dim.abgr(), 0.3f);
                C2D_DrawRectSolid(0, 20.f, 0.25f, 320.f, 1.f, C2D_Color32(0x30,0x30,0x45,0xFF));

                struct { const char* combo; const char* accion; } atajos[] = {
                    { "L / R",     "Anterior / Siguiente"      },
                    { "A",         "Play / Pausar"             },
                    { "X",         "Menu de cancion"           },
                    { "B",         "Volver al selector"        },
                    { "D-pad </>", "Foco playlists/canciones"  },
                    { "D-pad ^/v", "Navegar lista"             },
                    { "Y + <",     "Shuffle on/off"            },
                    { "Y + >",     "Repeat Off/All/One"        },
                    { "Y + v",     "Mostrar/ocultar playlists" },
                    { "Y + ^",     "Like / Unlike cancion"     },
                    { "-- Selector --", ""                     },
                    { "D-pad",     "Navegar grid"              },
                    { "A",         "Abrir playlist"            },
                    { "SELECT",    "Ajustes de tema"           },
                    { "START",     "Salir de la app"           },
                };
                int nAtalos = (int)(sizeof(atajos)/sizeof(atajos[0]));
                for (int i = 0; i < nAtalos; ++i) {
                    float ly3 = 24.f + i * 14.f;
                    if (ly3 > 218.f) break;
                    bool isHeader = (atajos[i].accion[0] == '\0');
                    if (isHeader) {
                        C2D_DrawRectSolid(8.f, ly3+5.f, 0.4f, 304.f, 1.f, C2D_Color32(0x30,0x30,0x45,0xFF));
                        uiDrawTextEllipsis(textBuf, atajos[i].combo, 8.f, ly3, 304.f, 0.36f, acc.abgr(), 0.4f);
                    } else {
                        uiDrawTextEllipsis(textBuf, atajos[i].combo,  8.f,  ly3, 90.f,  0.37f, acc.abgr(),  0.4f);
                        uiDrawTextEllipsis(textBuf, atajos[i].accion, 104.f, ly3, 210.f, 0.37f, txt.abgr(), 0.4f);
                    }
                }
                drawRoundRectBorder(10.f, 222.f, 0.4f, 300.f, 14.f, 4.f,
                    C2D_Color32(0x18,0x18,0x28,0xFF), C2D_Color32(0x35,0x35,0x50,0xFF), 1.f);
                uiDrawTextEllipsis(textBuf, "B  para volver", 120.f, 224.f, 120.f, 0.36f, dim.abgr(), 0.4f);

            } else {
                // ---- Vista acerca de ----
                C2D_DrawRectSolid(0, 0, 0.2f, 320.f, 20.f, C2D_Color32(0x14,0x14,0x20,0xFF));
                uiDrawTextEllipsis(textBuf, "Acerca de", 8.f, 3.f, 240.f, 0.44f, acc.abgr(), 0.3f);
                uiDrawTextEllipsis(textBuf, "B=volver",  248.f, 3.f, 68.f, 0.38f, dim.abgr(), 0.3f);
                C2D_DrawRectSolid(0, 20.f, 0.25f, 320.f, 1.f, C2D_Color32(0x30,0x30,0x45,0xFF));

                struct { const char* label; const char* valor; } info[] = {
                    { "App",       "MonPlayer3ds"                          },
                    { "Version",   "1.0"                               },
                    { "Plataforma","Nintendo 3DS (citro2d/devkitARM)"  },
                    { "",          ""                                   },
                    { "Formatos",  "MP3  OGG  OPUS  FLAC  WAV"        },
                    { "Playlists", "sdmc:/3ds/MonPlayer3ds/playlists/"         },
                    { "Temas",     "sdmc:/3ds/MonPlayer3ds/themes/"            },
                    { "Favoritos", "sdmc:/3ds/MonPlayer3ds/favorites.txt"      },
                    { "",          ""                                   },
                    { "Controles", "D-pad  A  B  X  L  R  Y  START"   },
                    { "Pantalla",  "Superior=playlists Inf=control"    },
                };
                int nInfo = (int)(sizeof(info)/sizeof(info[0]));
                for (int i = 0; i < nInfo; ++i) {
                    float ly3 = 26.f + i * 18.f;
                    if (ly3 > 210.f) break;
                    if (info[i].label[0] == '\0') continue;
                    uiDrawTextEllipsis(textBuf, info[i].label, 10.f,  ly3, 80.f,  0.38f, dim.abgr(), 0.4f);
                    uiDrawTextEllipsis(textBuf, info[i].valor, 100.f, ly3, 215.f, 0.38f, txt.abgr(), 0.4f);
                }
                drawRoundRectBorder(10.f, 222.f, 0.4f, 300.f, 14.f, 4.f,
                    C2D_Color32(0x18,0x18,0x28,0xFF), C2D_Color32(0x35,0x35,0x50,0xFF), 1.f);
                uiDrawTextEllipsis(textBuf, "B  para volver", 120.f, 224.f, 120.f, 0.36f, dim.abgr(), 0.4f);
            }

            C3D_FrameEnd(0);
            continue;
            selContinue:;
        }

        // == REPRODUCTOR ==

        // -- Botones fisicos --
        if (kDown & KEY_B) {
            if (songMenuState == SongMenuState::Loading) {
                // no hacer nada — operacion en curso
            } else if (songMenuState == SongMenuState::PlPicker) {
                songMenuState = SongMenuState::Main;
            } else if (songMenuState == SongMenuState::Main) {
                songMenuState = SongMenuState::None;
            } else if (songMenuState == SongMenuState::Search) {
                songMenuState = SongMenuState::None;
                searchResults.clear();
            } else {
                screen = Screen::Selector; continue;
            }
        }

        // Navegacion D-pad + A dentro del modal; kAConsumed evita que el mismo
        // KEY_A active tambien la logica normal del reproductor en el mismo frame.
        bool kAConsumed = (songMenuState == SongMenuState::Loading);
        if (songMenuState == SongMenuState::Main) {
            if (kDown & KEY_DUP)   { if (songMenuCursor > 0) songMenuCursor--; }
            if (kDown & KEY_DDOWN) { if (songMenuCursor < 4) songMenuCursor++; }
            if (kDown & KEY_A)     { execModalMain(songMenuCursor); kAConsumed = true; }
        } else if (songMenuState == SongMenuState::PlPicker) {
            // El picker muestra playlists reales; favoritos (idx 0) se excluye.
            // plPickerCursor es un indice del catalogo, siempre >= 1.
            int pickTotal = (int)catalog.size();  // total incluyendo favoritos
            if (kDown & KEY_DUP) {
                if (plPickerCursor > 1) plPickerCursor--;
                float rel = (float)(plPickerCursor - 1);
                if (rel < songMenuPlScroll) songMenuPlScroll = rel;
            }
            if (kDown & KEY_DDOWN) {
                if (plPickerCursor < pickTotal - 1) plPickerCursor++;
                float rel = (float)(plPickerCursor - 1);
                if (rel >= songMenuPlScroll + 8.f)
                    songMenuPlScroll = rel - 7.f;
            }
            if (kDown & KEY_A) { execModalPick(plPickerCursor); kAConsumed = true; }
        } else if (songMenuState == SongMenuState::Search) {
            int srchTotal = (int)searchResults.size();
            const int SRCH_ROWS = 8;
            if (kDown & KEY_DUP) {
                if (searchCursor > 0) searchCursor--;
                if (searchCursor < (int)searchScrollF) searchScrollF = (float)searchCursor;
            }
            if (kDown & KEY_DDOWN) {
                if (searchCursor < srchTotal - 1) searchCursor++;
                if (searchCursor >= (int)searchScrollF + SRCH_ROWS)
                    searchScrollF = (float)(searchCursor - SRCH_ROWS + 1);
            }
            if ((kDown & KEY_A) && searchCursor >= 0 && searchCursor < srchTotal) {
                size_t orderIdx = (size_t)searchResults[(size_t)searchCursor];
                playFromView((int)orderIdx);
                songCursor = (int)orderIdx;
                int mxs = (int)viewPl.size()-LIST_MAX_LINES; if(mxs<0) mxs=0;
                songScrollF = clampf((float)((int)orderIdx - LIST_MAX_LINES/2), 0.f, (float)mxs);
                songMenuState = SongMenuState::None;
                searchResults.clear();
                kAConsumed = true;
            }
        }

        // Cursor: asegura que este dentro de rango
        { int sz=(int)viewPl.size();   if(sz==0)songCursor=0; else if(songCursor>=sz)songCursor=sz-1; }
        { int ct=(int)catalog.size();  if(ct==0)plCursor=0;   else if(plCursor>=ct) plCursor=ct-1;   }

        if (songMenuState == SongMenuState::None && !kAConsumed) {
            // Y + A: cicla preset del ecualizador
            if ((kHeld & KEY_Y) && (kDown & KEY_A) && audioOk) {
                audio.cycleEqPreset();
                setToast(std::string("EQ: ") + AudioEngine::eqPresetName(audio.eqPreset()), false);
                kAConsumed = true;
            }

            // Y + D-pad: shuffle / repeat / toggle columna (sin cambios)
            if ((kHeld & KEY_Y) && (kDown & KEY_DLEFT))  { shuffle = !shuffle; pl.setShuffle(shuffle); viewPl.setShuffle(shuffle); songLikedCacheDirty = true; }
            if ((kHeld & KEY_Y) && (kDown & KEY_DRIGHT)) {
                auto r = pl.repeat();
                r = (r==Playlist::Repeat::Off) ? Playlist::Repeat::All :
                    (r==Playlist::Repeat::All) ? Playlist::Repeat::One : Playlist::Repeat::Off;
                pl.setRepeat(r);
                viewPl.setRepeat(r);
            }
            if ((kHeld & KEY_Y) && (kDown & KEY_DDOWN))  { showPlCol = !showPlCol; }
            if ((kHeld & KEY_Y) && (kDown & KEY_DUP) && haveMusic) {
                const Track* cur = pl.current();
                if (cur) {
                    std::string key = FavoritesDB::pathToKey(cur->path);
                    bool nowLiked = favDB.toggle(key);
                    catalog.setFavoritesCount(favDB.count());
                    songLikedCacheDirty = true;
                    setToast(nowLiked ? "Agregado a Favoritos" : "Quitado de Favoritos", false);
                }
            }

            // D-pad sin Y: navegacion de cursor
            if (!(kHeld & KEY_Y)) {
                if (kDown & KEY_DLEFT)  { if (showPlCol) playerFocus = 0; }
                if (kDown & KEY_DRIGHT) { playerFocus = 1; }

                if (kDown & KEY_DUP) {
                    if (playerFocus == 1) {
                        if (songCursor > 0) songCursor--;
                        // Scroll para mantener cursor visible
                        if (songCursor < (int)songScrollF) songScrollF = (float)songCursor;
                    } else {
                        if (plCursor > 0) plCursor--;
                        if (plCursor < (int)plScrollF) plScrollF = (float)plCursor;
                    }
                }
                if (kDown & KEY_DDOWN) {
                    if (playerFocus == 1) {
                        if (songCursor < (int)viewPl.size()-1) songCursor++;
                        if (songCursor >= (int)songScrollF + LIST_MAX_LINES)
                            songScrollF = (float)(songCursor - LIST_MAX_LINES + 1);
                    } else {
                        if (plCursor < (int)catalog.size()-1) plCursor++;
                        if (plCursor >= (int)plScrollF + LIST_MAX_LINES)
                            plScrollF = (float)(plCursor - LIST_MAX_LINES + 1);
                    }
                }
            }

            // A: reproducir cancion del cursor o togglePause si ya es la actual
            if (kDown & KEY_A) {
                if (playerFocus == 1) {
                    bool isCurView = (activePlIdx == playingPlIdx &&
                                      songCursor == (int)pl.currentOrderIndex());
                    if (isCurView) {
                        if (audioOk) audio.togglePause();
                    } else if (songCursor >= 0 && songCursor < (int)viewPl.size()) {
                        playFromView(songCursor);
                    }
                } else {
                    if (plCursor >= 0 && plCursor < (int)catalog.size()) {
                        openPlaylist((size_t)plCursor); refreshCover();
                        playerFocus = 1; songCursor = 0;
                    }
                }
            }

            // X: abre modal para la cancion bajo el cursor
            if (kDown & KEY_X) {
                if (playerFocus == 1 && songCursor >= 0 && songCursor < (int)viewPl.size()) {
                    songMenuTrackIdx = songCursor;
                    songMenuState    = SongMenuState::Main;
                    songMenuCursor   = 0;
                }
            }
        }

        // -- Actualizar animacion de columna de playlists --
        {
            float target = showPlCol ? 1.f : 0.f;
            plColAnimF += (target - plColAnimF) * 0.22f;
            if (fabsf(plColAnimF - target) < 0.005f) plColAnimF = target;
        }

        // Panel playlists: al ocultar, primero iconos; al mostrar, primero ancho.
        float plWidthT = 0.f, plIconT = 0.f;
        uiPlaylistPanelLayout(plColAnimF, plWidthT, plIconT);
        float plColW = PL_COL_FULL * plWidthT;
        float sepW   = (plColW > 1.f) ? SEP_COL_W : 0.f;
        float songX  = plColW + sepW;


        // -- Actualizar bateria y hora periodicamente --
        if (++battUpdateTimer >= 180) {
            battUpdateTimer = 0;
            MCUHWC_GetBatteryLevel(&battLevel);
            PTMU_GetBatteryChargeState(&battCharging);
        }
        if (++timeUpdateTimer >= 60) {
            timeUpdateTimer = 0;
            time_t now = time(nullptr);
            struct tm* lt = localtime(&now);
            if (lt) {
                snprintf(statusTimeStr, sizeof(statusTimeStr), "%02d:%02d",
                         lt->tm_hour, lt->tm_min);
                snprintf(statusDateStr, sizeof(statusDateStr), "%02d/%02d",
                         lt->tm_mday & 0xFF, (lt->tm_mon+1) & 0xFF);
            }
        }

        // -- Touch: lectura con tolerancia a microcortes --
        touchPosition touch; hidTouchRead(&touch);
        bool touchRaw = (touch.px != 0 || touch.py != 0) && (kHeld & KEY_TOUCH);
        bool touchActive;
        if (touchRaw) { touchReleaseGrace=0; touchActive=true; }
        else { if (++touchReleaseGrace>=3) touchActive=false; else touchActive=touchActivePrev; }
        bool touchJustPressed  =  touchActive && !touchActivePrev;
        bool touchJustReleased = !touchActive &&  touchActivePrev;

        // -- Gesto: inicio --
        if (touchJustPressed) {
            int tx=(int)touch.px, ty=(int)touch.py;
            tzModalBtn=-1;

            // Si el modal esta abierto, interceptar el toque
            if (songMenuState != SongMenuState::None) {
                tzLastY = (float)ty;
                if (songMenuState == SongMenuState::Loading) {
                    // bloqueado durante operacion
                } else if (songMenuState == SongMenuState::Main) {
                    // 5 opciones: like, copiar, mover, eliminar, cancelar
                    static const float kOptY[5] = {44.f, 72.f, 100.f, 128.f, 158.f};
                    static const float kOptH[5] = {25.f, 25.f, 25.f,  25.f,  20.f};
                    for (int i = 0; i < 5; ++i) {
                        if (tx >= 25 && tx < 295 &&
                            ty >= (int)kOptY[i] && ty < (int)(kOptY[i]+kOptH[i])) {
                            tzModalBtn = i;
                            songMenuCursor = i;
                        }
                    }
                } else if (songMenuState == SongMenuState::PlPicker) {
                    if (tx >= 14 && tx < 300) {
                        int row = (int)((ty - 32.f) / 22.f);
                        if (ty >= 32 && row >= 0 && row < 8) {
                            tzModalBtn = row + 10;
                            plPickerCursor = (int)songMenuPlScroll + row + 1;
                        }
                    }
                    if (ty >= 212 && ty < 236 && tx >= 20 && tx < 300)
                        tzModalBtn = 99;
                } else if (songMenuState == SongMenuState::Search) {
                    tzLastY = (float)ty;
                    // Filas de resultados: y=26..202 (8 filas de 22px)
                    if (tx >= 14 && tx < 292 && ty >= 26 && ty < 202) {
                        int row = (int)((ty - 26.f) / 22.f);
                        if (row >= 0 && row < 8) {
                            tzModalBtn = row + 20;
                            searchCursor = (int)searchScrollF + row;
                        }
                    }
                    // Boton cerrar (X) en esquina superior derecha
                    if (tx >= 291 && tx < 309 && ty >= 8 && ty < 22)
                        tzModalBtn = 200;
                }
            } else {

            TZone z = getZone(tx, ty, plColW);
            tzActive=z; tzStartX=(float)tx; tzStartY=(float)ty;
            tzLastY=(float)ty; tzMoved=false; tzVelocity=0.f;
            tzTapRow=-1; tzTapBtn=-1;

            if (z == TZone::Ctrl) {
                // Zonas de toque: centro entre botones adyacentes
                // centros: 34, 97, 160, 223, 286  ->  limites: 65, 128, 191, 254
                tzTapBtn = (tx < 65)  ? 0
                         : (tx < 128) ? 1
                         : (tx < 191) ? 2
                         : (tx < 254) ? 3
                         :              4;
            } else if (z == TZone::Progress) {
                draggingBar=true;
                dragFrac=clampf((touch.px-SEEK_X)/SEEK_W,0.f,1.f);
            } else if (z == TZone::PlList) {
                plScrollV=0.f;
                int row=(int)((ty - (int)LIST_Y0)/LIST_LINE_H);
                if (row>=0 && row<LIST_MAX_LINES) tzTapRow=row;
            } else if (z == TZone::SongList) {
                songScrollV=0.f;
                int row=(int)((ty - (int)LIST_Y0)/LIST_LINE_H);
                if (row>=0 && row<LIST_MAX_LINES) {
                    tzTapRow=row;
                }
            } else if (z == TZone::PlSB) {
                plScrollV=0.f;
                int tot=(int)catalog.size();
                if (tot>LIST_MAX_LINES) {
                    float tH=LIST_H, tmH=fmaxf(14.f,tH*LIST_MAX_LINES/(float)tot);
                    float uH=tH-tmH;
                    float t2=clampf(((float)ty-LIST_Y0-tmH*0.5f)/uH,0.f,1.f);
                    plScrollF=t2*(float)(tot-LIST_MAX_LINES);
                }
            } else if (z == TZone::SongSB) {
                songScrollV=0.f;
                int tot=(int)viewPl.size();
                if (tot>LIST_MAX_LINES) {
                    float tH=LIST_H, tmH=fmaxf(14.f,tH*LIST_MAX_LINES/(float)tot);
                    float uH=tH-tmH;
                    float t2=clampf(((float)ty-LIST_Y0-tmH*0.5f)/uH,0.f,1.f);
                    songScrollF=t2*(float)(tot-LIST_MAX_LINES);
                }
            }
            } // cierre del else (modal cerrado)
        }

        // -- Gesto: mantenido --
        // Scroll en el PlPicker del modal
        if (touchActive && touchActivePrev && songMenuState == SongMenuState::PlPicker && touchRaw) {
            float dy2 = (float)touch.py - tzLastY;
            tzLastY = (float)touch.py;
            int mx2 = (int)catalog.size() - 8; if (mx2 < 0) mx2 = 0;
            songMenuPlScroll = clampf(songMenuPlScroll - dy2 / 22.f, 0.f, (float)mx2);
        }
        if (touchActive && touchActivePrev && songMenuState == SongMenuState::Search && touchRaw) {
            float dy3 = (float)touch.py - tzLastY;
            tzLastY = (float)touch.py;
            int mx3 = (int)searchResults.size() - 8; if (mx3 < 0) mx3 = 0;
            searchScrollF = clampf(searchScrollF - dy3 / 22.f, 0.f, (float)mx3);
        }

        if (touchActive && touchActivePrev && tzActive!=TZone::None &&
            songMenuState == SongMenuState::None) {
            float dy = touchRaw ? (float)touch.py - tzLastY : 0.f;
            if (touchRaw) {
                tzLastY = (float)touch.py;
                // Solo medir movimiento con datos reales: durante los frames de
                // gracia (touch.px/py = 0) no recalcular para no cancelar taps.
                float dist = fabsf((float)touch.px - tzStartX)
                           + fabsf((float)touch.py - tzStartY);
                if (dist > 8.f) tzMoved = true;
            }

            if (tzActive==TZone::Progress && touchRaw) {
                dragFrac=clampf((touch.px-SEEK_X)/SEEK_W,0.f,1.f);
            } else if (tzActive==TZone::PlList && tzMoved) {
                float delta=-dy/LIST_LINE_H;
                int mx=(int)catalog.size()-LIST_MAX_LINES; if(mx<0)mx=0;
                plScrollF=clampf(plScrollF+delta,0.f,(float)mx);
                tzVelocity=tzVelocity*0.5f+delta*0.5f;  // EMA: suaviza la velocidad
            } else if (tzActive==TZone::SongList && tzMoved) {
                float delta=-dy/LIST_LINE_H;
                int mx=(int)viewPl.size()-LIST_MAX_LINES; if(mx<0)mx=0;
                songScrollF=clampf(songScrollF+delta,0.f,(float)mx);
                tzVelocity=tzVelocity*0.5f+delta*0.5f;
            } else if (tzActive==TZone::PlSB) {
                int tot=(int)catalog.size();
                if (tot>LIST_MAX_LINES) {
                    float tH=LIST_H, tmH=fmaxf(14.f,tH*LIST_MAX_LINES/(float)tot);
                    float uH=tH-tmH;
                    float t2=clampf(((float)touch.py-LIST_Y0-tmH*0.5f)/uH,0.f,1.f);
                    plScrollF=t2*(float)(tot-LIST_MAX_LINES);
                }
            } else if (tzActive==TZone::SongSB) {
                int tot=(int)viewPl.size();
                if (tot>LIST_MAX_LINES) {
                    float tH=LIST_H, tmH=fmaxf(14.f,tH*LIST_MAX_LINES/(float)tot);
                    float uH=tH-tmH;
                    float t2=clampf(((float)touch.py-LIST_Y0-tmH*0.5f)/uH,0.f,1.f);
                    songScrollF=t2*(float)(tot-LIST_MAX_LINES);
                }
            }
        }

        // -- Gesto: soltar --
        if (touchJustReleased) {
            // Acciones del modal
            if (songMenuState != SongMenuState::None && tzModalBtn >= 0) {
                if (songMenuState == SongMenuState::Main) {
                    execModalMain(tzModalBtn);
                } else if (songMenuState == SongMenuState::PlPicker) {
                    if (tzModalBtn == 99)
                        songMenuState = SongMenuState::None;
                    else if (tzModalBtn >= 10)
                        execModalPick(plPickerCursor);
                } else if (songMenuState == SongMenuState::Search) {
                    if (tzModalBtn == 200) {
                        // Boton cerrar
                        songMenuState = SongMenuState::None;
                        searchResults.clear();
                    } else if (tzModalBtn >= 20) {
                        int sidx = (int)searchScrollF + (tzModalBtn - 20);
                        if (sidx >= 0 && sidx < (int)searchResults.size()) {
                            size_t orderIdx = (size_t)searchResults[(size_t)sidx];
                            playFromView((int)orderIdx);
                            songCursor = (int)orderIdx;
                            int mxs = (int)viewPl.size()-LIST_MAX_LINES; if(mxs<0) mxs=0;
                            songScrollF = clampf((float)((int)orderIdx - LIST_MAX_LINES/2),
                                                 0.f, (float)mxs);
                            songMenuState = SongMenuState::None;
                            searchResults.clear();
                        }
                    }
                }
                tzModalBtn = -1;
            } else if (tzActive==TZone::Ctrl && !tzMoved && tzTapBtn>=0) {
                auto playCur=[&](){ if(audioOk&&pl.current()) audio.play(pl.current()->path); };
                switch(tzTapBtn) {
                    case 0: shuffle=!shuffle; pl.setShuffle(shuffle); viewPl.setShuffle(shuffle); songLikedCacheDirty=true; break;
                    case 1: if(haveMusic){pl.prev(); playCur(); refreshCover(); if(activePlIdx==playingPlIdx) songCursor=(int)pl.currentOrderIndex();} break;
                    case 2: if(audioOk) audio.togglePause(); break;
                    case 3: if(haveMusic){pl.next(); playCur(); refreshCover(); if(activePlIdx==playingPlIdx) songCursor=(int)pl.currentOrderIndex();} break;
                    case 4: {
                        auto r=pl.repeat();
                        r=(r==Playlist::Repeat::Off)?Playlist::Repeat::All:
                          (r==Playlist::Repeat::All)?Playlist::Repeat::One:Playlist::Repeat::Off;
                        pl.setRepeat(r); viewPl.setRepeat(r);
                    } break;
                }
            } else if (tzActive==TZone::Progress) {
                if (audioOk) audio.seekTo(dragFrac * audio.durationSeconds());
                draggingBar=false;
            } else if (tzActive==TZone::Jump && !tzMoved) {
                // Volver al playlist en reproduccion si se esta viendo otro
                if (playingPlIdx >= 0 && activePlIdx != playingPlIdx) {
                    const PlaylistEntry* pe = catalog.at((size_t)playingPlIdx);
                    if (pe) {
                        viewPl.saveMetaCache();
                        haveView    = loadPE(pe, viewPl);
                        activePlIdx = playingPlIdx;
                        songCursor  = 0;
                        songScrollF = 0.f;
                        songScrollV = 0.f;
                        viewPl.setRepeat(pl.repeat());
                        songLikedCacheDirty = true;
                        startViewMetaScan();
                        startViewDurationScan();
                    }
                }
                // Centrar la cancion actual en la lista
                if (haveMusic && pl.current()) {
                    const std::string& curPath = pl.current()->path;
                    int cur = 0;
                    for (size_t si = 0; si < viewPl.size(); ++si) {
                        const Track* vt = viewPl.trackAtOrder(si);
                        if (vt && vt->path == curPath) { cur=(int)si; break; }
                    }
                    int mx=(int)viewPl.size()-LIST_MAX_LINES; if(mx<0)mx=0;
                    songScrollF=clampf((float)(cur-LIST_MAX_LINES/2),0.f,(float)mx);
                    songScrollV=0.f;
                    songCursor=cur;
                }
            } else if (tzActive==TZone::SearchBtn && !tzMoved) {
                if (haveView && viewPl.size() > 0) {
                    // Abrir teclado del sistema para ingresar la busqueda
                    SwkbdState swkbd;
                    swkbdInit(&swkbd, SWKBD_TYPE_NORMAL, 2, 64);
                    swkbdSetHintText(&swkbd, "Buscar en playlist...");
                    swkbdSetValidation(&swkbd, SWKBD_ANYTHING, 0, 0);
                    char srchBuf[65] = {};
                    SwkbdButton srchBtn = swkbdInputText(&swkbd, srchBuf, sizeof(srchBuf));
                    if (srchBtn == SWKBD_BUTTON_RIGHT && srchBuf[0] != '\0') {
                        searchQuery = srchBuf;
                        searchResults.clear();
                        searchScrollF = 0.f;
                        searchCursor  = 0;
                        // Filtrar: buscar en titulo, artista y album (case-insensitive)
                        std::string qLow = searchQuery;
                        for (auto& c : qLow) c = (char)tolower((unsigned char)c);
                        for (size_t si = 0; si < viewPl.size(); ++si) {
                            const Track* ts = viewPl.trackAtOrder(si);
                            if (!ts) continue;
                            auto has = [&](const std::string& s) {
                                std::string sL = s;
                                for (auto& c : sL) c = (char)tolower((unsigned char)c);
                                return sL.find(qLow) != std::string::npos;
                            };
                            if (has(ts->title) || has(ts->artist) || has(ts->album))
                                searchResults.push_back((int)si);
                        }
                        songMenuState = SongMenuState::Search;
                    }
                }
            } else if (tzActive==TZone::PlList) {
                if (!tzMoved && tzTapRow>=0) {
                    int idx=(int)plScrollF+tzTapRow;
                    if (idx>=0 && idx<(int)catalog.size()) {
                        plCursor = idx; playerFocus = 0;
                        openPlaylist((size_t)idx); refreshCover();
                        playerFocus = 1; songCursor = 0;
                    }
                } else if (tzMoved) plScrollV=tzVelocity;
            } else if (tzActive==TZone::SongList) {
                if (!tzMoved && tzTapRow>=0) {
                    int idx=(int)songScrollF+tzTapRow;
                    if (idx>=0 && idx<(int)viewPl.size()) {
                        songCursor = idx; playerFocus = 1;
                        playFromView(idx);
                    }
                } else if (tzMoved) songScrollV=tzVelocity;
            }
            tzActive=TZone::None;
        }
        touchActivePrev=touchActive;

        // -- Inercia (decay 0.90 → ~0.5s de deslizamiento) --
        { int mx=(int)viewPl.size()-LIST_MAX_LINES; if(mx<0)mx=0;
          songScrollF+=songScrollV; songScrollV*=0.90f;
          if(fabsf(songScrollV)<0.005f) songScrollV=0.f;
          if(songScrollF<0.f){songScrollF=0.f;songScrollV=0.f;}
          if(songScrollF>(float)mx){songScrollF=(float)mx;songScrollV=0.f;} }
        { int mx=(int)catalog.size()-LIST_MAX_LINES; if(mx<0)mx=0;
          plScrollF+=plScrollV; plScrollV*=0.90f;
          if(fabsf(plScrollV)<0.005f) plScrollV=0.f;
          if(plScrollF<0.f){plScrollF=0.f;plScrollV=0.f;}
          if(plScrollF>(float)mx){plScrollF=(float)mx;plScrollV=0.f;} }

        // -- Estado de audio --
        bool  playing  = audioOk && !audio.isPaused() && audio.hasTrack();
        float trackPos = audioOk ? (float)audio.positionSeconds() : 0.f;
        float trackLen = audioOk ? (float)audio.durationSeconds() : 0.f;
        if (trackLen <= 0.f) trackLen = 1.f;

        if (audioOk && haveMusic && pl.current()) {
            int dur = (int)audio.durationSeconds();
            if (dur > 0)
                pl.setDurationForPath(pl.current()->path, dur);
        }

        if (audioOk && audio.finished()) {
            audio.clearFinished();
            const Track* t=pl.next();
            if (t) {
                audio.play(t->path); refreshCover();
                if (activePlIdx == playingPlIdx) songCursor=(int)pl.currentOrderIndex();
            }
        }
        // Actualizar señal de audio para throttle de hilos de fondo
        g_metaJob.audioPlaying.store(audioOk && audio.hasTrack() && !audio.isPaused());

        refreshCover();
        pollDurations();
        pollMeta();
        // pollCover() se llama DESPUES de C3D_FrameBegin para garantizar que
        // el GPU ya termino el frame anterior antes de liberar la textura vieja.

        // -- Animacion --
        clock += DT;
        for (int i=0;i<NBARS;i++) barPhase[i]+=DT*(1.8f+i*0.25f);

        int songScroll = (int)songScrollF;
        int plScroll   = (int)plScrollF;
        // Buscar la cancion en reproduccion dentro de viewPl para el resaltado de fila
        int curSong = -1;
        if (haveMusic && pl.current()) {
            const std::string& curPath = pl.current()->path;
            for (size_t si = 0; si < viewPl.size(); ++si) {
                const Track* vt = viewPl.trackAtOrder(si);
                if (vt && vt->path == curPath) { curSong = (int)si; break; }
            }
        }

        // ================================================================
        // DIBUJO - PANTALLA SUPERIOR
        // ================================================================
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        pollCover();   // GPU ya no usa la textura anterior: seguro liberarla
        C2D_TargetClear(top, cBgTop.abgr());
        C2D_SceneBegin(top);

        // Strip inferior: fondo + atajos de teclado como texto informativo
        C2D_DrawRectSolid(0, TOP_PROG_Y, 0.1f, 400.f, TOP_PROG_H, cPanelBg);
        C2D_DrawRectSolid(0, TOP_PROG_Y, 0.15f, 400.f, 1.f, cSepLine);

        // ---- Barra de estado (y=0..14) ----
        C2D_DrawRectSolid(0, 0, 0.2f, 400.f, TOP_STATUS_H-1.f, cPanelBg);
        C2D_DrawRectSolid(0, TOP_STATUS_H-1.f, 0.2f, 400.f, 1.f, cSepLine);

        // Indicadores izquierda: shuffle y repeat (solo si activos)
        {
            float ix = 4.f;
            if (shuffle) {
                if (icShuffle.ok) {
                    C2D_ImageTint t; C2D_PlainImageTint(&t, cAccent.abgr(), 1.f);
                    C2D_DrawImageAt(icShuffle.img, ix, 2.f, 0.5f, &t, 1.f, 1.f);
                } else {
                    drawRoundRect(ix, 2.f, 0.4f, 24.f, 10.f, 3.f, cAccent.abgr());
                    C2D_Text tx; C2D_TextBufClear(textBuf);
                    C2D_TextParse(&tx, textBuf, "SHF"); C2D_TextOptimize(&tx);
                    C2D_DrawText(&tx, C2D_WithColor, ix+3.f, 2.f, 0.5f, 0.38f,0.38f, 0xFF101018);
                }
                ix += 28.f;
            }
            if (pl.repeat() != Playlist::Repeat::Off) {
                bool isOne = (pl.repeat() == Playlist::Repeat::One);
                const LoadedImage& rpIc = isOne ? icRepeatOne : icRepeatAll;
                if (rpIc.ok) {
                    C2D_ImageTint t; C2D_PlainImageTint(&t, cBar.abgr(), 1.f);
                    C2D_DrawImageAt(rpIc.img, ix, 2.f, 0.5f, &t, 1.f, 1.f);
                } else {
                    drawRoundRect(ix, 2.f, 0.4f, 24.f, 10.f, 3.f, cBar.abgr());
                    C2D_Text tx; C2D_TextBufClear(textBuf);
                    C2D_TextParse(&tx, textBuf, isOne ? "LP1" : "LP"); C2D_TextOptimize(&tx);
                    C2D_DrawText(&tx, C2D_WithColor, ix+3.f, 2.f, 0.5f, 0.38f,0.38f, 0xFF101018);
                }
            }
        }

        // Preset EQ activo (solo si no es Plano)
        if (audioOk && audio.eqPreset() != 0) {
            char eqStr[12]; snprintf(eqStr, sizeof(eqStr), "EQ:%s",
                                     AudioEngine::eqPresetName(audio.eqPreset()));
            uiDrawTextEllipsis(textBuf, eqStr, 150.f, 2.f, 70.f, 0.34f,
                               cBar.abgr() & 0xBBFFFFFF);
        }

        // Icono auriculares: solo visible cuando estan conectados
        if (headphoneConnected) {
            u32 hpCol = cAccent.abgr() & 0xCCFFFFFF;
            float hx = 130.f, hy = 2.f;
            C2D_DrawRectSolid(hx+2.f, hy,      0.5f, 8.f,  2.f, hpCol);
            C2D_DrawRectSolid(hx,     hy+1.f,  0.5f, 2.f,  5.f, hpCol);
            C2D_DrawRectSolid(hx+10.f,hy+1.f,  0.5f, 2.f,  5.f, hpCol);
            C2D_DrawCircleSolid(hx+2.f,  hy+7.f, 0.5f, 3.f, hpCol);
            C2D_DrawCircleSolid(hx+10.f, hy+7.f, 0.5f, 3.f, hpCol);
        }

        // Derecha: hora — fecha — icono bateria — porcentaje (de izq a der)
        // Se dibuja de derecha a izquierda: porcentaje primero, hora al final.
        {
            float rx = 396.f;

            // Porcentaje de bateria (extremo derecho)
            char battPct[8]; snprintf(battPct, sizeof(battPct), "%d%%", (int)battLevel);
            C2D_Text tbp; C2D_TextBufClear(textBuf);
            C2D_TextParse(&tbp, textBuf, battPct); C2D_TextOptimize(&tbp);
            float bpw,bph; C2D_TextGetDimensions(&tbp,0.38f,0.38f,&bpw,&bph);
            C2D_DrawText(&tbp, C2D_WithColor, rx-bpw, 2.f, 0.5f, 0.38f,0.38f, cDim.abgr());
            rx -= bpw + 3.f;

            // Icono de bateria: nivel + rayo superpuesto si esta cargando
            int bi = (int)battLevel / 20; if (bi > 4) bi = 4;  // 0-100% → icono 0-4
            if (icBatt[bi].ok) {
                C2D_DrawImageAt(icBatt[bi].img, rx - 20.f, 2.f, 0.5f, nullptr, 1.f, 1.f);
                if (battCharging && icBatt[5].ok)
                    C2D_DrawImageAt(icBatt[5].img, rx - 20.f, 2.f, 0.51f, nullptr, 1.f, 1.f);
            } else {
                // fallback: solo texto si no hay icono
                C2D_Text tb; C2D_TextBufClear(textBuf);
                C2D_TextParse(&tb, textBuf, battCharging ? "CHG" : battPct);
                C2D_TextOptimize(&tb);
                float bw2,bh2; C2D_TextGetDimensions(&tb,0.38f,0.38f,&bw2,&bh2);
                C2D_DrawText(&tb, C2D_WithColor, rx-bw2, 2.f, 0.5f, 0.38f,0.38f, cDim.abgr());
            }
            rx -= 20.f + 5.f;

            // Fecha
            C2D_Text td; C2D_TextBufClear(textBuf);
            C2D_TextParse(&td, textBuf, statusDateStr); C2D_TextOptimize(&td);
            float dw,dh; C2D_TextGetDimensions(&td,0.38f,0.38f,&dw,&dh);
            C2D_DrawText(&td, C2D_WithColor, rx-dw, 2.f, 0.5f, 0.38f,0.38f, cDim.abgr());
            rx -= dw + 5.f;

            // Hora
            C2D_Text tt; C2D_TextBufClear(textBuf);
            C2D_TextParse(&tt, textBuf, statusTimeStr); C2D_TextOptimize(&tt);
            float tw,th; C2D_TextGetDimensions(&tt,0.40f,0.40f,&tw,&th);
            C2D_DrawText(&tt, C2D_WithColor, rx-tw, 2.f, 0.5f, 0.40f,0.40f, cText.abgr());
        }

        // ---- Zona derecha: visualizador ----
        for (int i = 0; i < NBARS; i++) {
            float lvl    = playing ? audio.level() : 0.f;
            float target = lvl * (0.55f + 0.45f*(0.5f+0.5f*sinf(barPhase[i])));
            barVal[i]   += (target - barVal[i]) * 0.16f;
            float h      = 4.f + clampf(barVal[i], 0.f, 1.f) * (VIS_H - 4.f);
            float bx     = VIS_X0 + i*(VIS_BAR_W + VIS_BAR_GAP);
            float by     = VIS_Y_BOT - h;
            // Track (fondo de la barra)
            C2D_DrawRectSolid(bx, VIS_Y_BOT - VIS_H, 0.3f, VIS_BAR_W, VIS_H, cSepLine);
            // Barra activa
            C2D_DrawRectSolid(bx, by, 0.5f, VIS_BAR_W, h, cAccent.abgr());
        }

        // ---- Info de cancion (alineada con el visualizador: VIS_X0/VIS_TOTAL_W) ----
        // Fase 1: dibuja los valores (scrolleables, Z=0.5).
        // Los anchos de etiqueta se guardan para usarlos en las fases siguientes.
        float aLW = 0.f, aLH = 0.f;
        float alLW = 0.f, alLH = 0.f;
        if (haveMusic && pl.current()) {
            const Track* cur = pl.current();

            {
                std::string dispT = showFilename ? filenameStem(cur->path) : cur->title;
                uiDrawMarquee(textBuf, dispT,
                              TEXT_X, SONG_TITLE_Y, TEXT_W, 0.58f,
                              cText.abgr(), clock);
            }

            if (!showFilename) {
                C2D_Text tmp;
                uiParseText(&tmp, textBuf, "Artista: ");
                C2D_TextGetDimensions(&tmp, 0.46f, 0.46f, &aLW, &aLH);
                std::string aVal = cur->artist.empty() ? "\xe2\x80\x94" : cur->artist;
                uiDrawMarquee(textBuf, aVal,
                              TEXT_X + aLW, SONG_ARST_Y, TEXT_W - aLW,
                              0.46f, cAccent.abgr(), clock);
            }

            if (!showFilename) {
                C2D_Text tmp;
                uiParseText(&tmp, textBuf, "Album: ");
                C2D_TextGetDimensions(&tmp, 0.43f, 0.43f, &alLW, &alLH);
                std::string alVal = cur->album.empty() ? "\xe2\x80\x94" : cur->album;
                uiDrawMarquee(textBuf, alVal,
                              TEXT_X + alLW, SONG_ALBUM_Y, TEXT_W - alLW,
                              0.43f, cDim.abgr(), clock);
            }

            // Formato y bitrate bajo el album
            {
                const std::string& cp = cur->path;
                const char* fmtName = "";
                size_t dot = cp.rfind('.');
                if (dot != std::string::npos) {
                    std::string ext = cp.substr(dot + 1);
                    for (auto& c : ext) c = (char)tolower((unsigned char)c);
                    if (ext=="mp3")  fmtName="MP3";
                    else if (ext=="ogg")  fmtName="OGG";
                    else if (ext=="opus") fmtName="OPUS";
                    else if (ext=="flac") fmtName="FLAC";
                    else if (ext=="wav")  fmtName="WAV";
                }
                char fmtStr[32];
                int bps = audioOk ? audio.bitrateKbps() : 0;
                if (bps > 0) snprintf(fmtStr, sizeof(fmtStr), "%s \xe2\x80\xa2 %d kbps", fmtName, bps);
                else         snprintf(fmtStr, sizeof(fmtStr), "%s", fmtName);
                uiDrawTextEllipsis(textBuf, fmtStr, TEXT_X, SONG_ALBUM_Y + 22.f,
                                   TEXT_W, 0.36f, cDim.abgr() & 0xAAFFFFFF);
            }

            // Fase 2: fondo solido sobre la zona de cada etiqueta (Z=0.52 > 0.5).
            if (!showFilename) {
                C2D_DrawRectSolid(uiSnapCoord(TEXT_X), SONG_ARST_Y  - 1.f, 0.52f,
                                  aLW,  aLH  + 2.f, cBgTop.abgr());
                C2D_DrawRectSolid(uiSnapCoord(TEXT_X), SONG_ALBUM_Y - 1.f, 0.52f,
                                  alLW, alLH + 2.f, cBgTop.abgr());
            }
        } else {
            C2D_Text tx; C2D_TextBufClear(textBuf);
            C2D_TextParse(&tx, textBuf, "Sin musica"); C2D_TextOptimize(&tx);
            C2D_DrawText(&tx, C2D_WithColor, TEXT_X, SONG_TITLE_Y, 0.5f,
                         0.55f, 0.55f, cDim.abgr());
        }

        // Fase 3: mascaras globales de overflow (Z=0.55).
        C2D_DrawRectSolid(0, TOP_CONTENT_Y, 0.55f,
                          VIS_X0, TOP_CONTENT_H, cBgTop.abgr());
        C2D_DrawRectSolid(VIS_X0 + VIS_TOTAL_W, TOP_CONTENT_Y, 0.55f,
                          400.f - VIS_X0 - VIS_TOTAL_W, TOP_CONTENT_H, cBgTop.abgr());

        // Fase 4: caratula (Z=0.58) y separador (Z=0.60).
        {
            const LoadedImage& coverToShow = currentCover.ok ? currentCover : defaultCoverImg;
            uiDrawGridTile(coverToShow, ART_X, ART_Y, 0.58f, ART_S, ART_RADIUS, 0xFF30303E, 5.f, 1.f);
        }
        // Corazon en esquina inferior derecha de la caratula si la cancion esta en favoritos
        // Mismas proporciones que el icono de favoritos (escala ~0.38)
        if (haveMusic && pl.current() &&
            favDB.isLiked(FavoritesDB::pathToKey(pl.current()->path))) {
            float hcx = ART_X + ART_S - 12.f;
            float hcy = ART_Y + ART_S - 12.f;
            C2D_DrawCircleSolid(hcx, hcy, 0.59f, 10.f, C2D_Color32(0, 0, 0, 160));
            u32 hCol = C2D_Color32(0xCC, 0x50, 0x70, 0xFF);
            float hx = hcx - 6.f, hy = hcy - 5.f;
            drawRoundRect(hx,     hy, 0.60f, 7.f, 5.f, 3.f, hCol);
            drawRoundRect(hx+6.f, hy, 0.60f, 7.f, 5.f, 3.f, hCol);
            C2D_DrawTriangle(hx-1.f, hy+3.f,  hCol,
                             hx+13.f, hy+3.f,  hCol,
                             hx+6.f,  hy+10.f, hCol, 0.61f);
        }
        C2D_DrawRectSolid(ART_ZONE_W, TOP_CONTENT_Y, 0.60f, 2.f,
                          TOP_CONTENT_H, cSepLine);

        // Fase 5: etiquetas estaticas al final con Z maximo (0.62).
        if (haveMusic && pl.current() && !showFilename) {
            C2D_Text lTx;
            uiParseText(&lTx, textBuf, "Artista: ");
            C2D_DrawText(&lTx, C2D_WithColor,
                         uiSnapCoord(TEXT_X), uiSnapCoord(SONG_ARST_Y),
                         0.62f, 0.46f, 0.46f, cAccent.abgr());
            uiParseText(&lTx, textBuf, "Album: ");
            C2D_DrawText(&lTx, C2D_WithColor,
                         uiSnapCoord(TEXT_X), uiSnapCoord(SONG_ALBUM_Y),
                         0.62f, 0.43f, 0.43f, cDim.abgr());
        }

        // ---- Barra de progreso en zona derecha, debajo del album ----
        // Se dibuja al final (z alto) para quedar sobre cualquier texto desbordado.
        {
            float frac    = clampf(trackPos/trackLen, 0.f, 1.f);
            char tl[12], tr[12];
            fmtTime(tl, sizeof(tl), (int)trackPos);
            fmtTime(tr, sizeof(tr), (int)trackLen);

            const float pbX     = TEXT_X;
            const float pbW     = TEXT_W;
            const float timeY   = SONG_ALBUM_Y + 42.f;  // 11px gap tras formato/kbps
            const float barY    = timeY + 11.f;

            C2D_Text tx; C2D_TextBufClear(textBuf);
            C2D_TextParse(&tx, textBuf, tl); C2D_TextOptimize(&tx);
            C2D_DrawText(&tx, C2D_WithColor, uiSnapCoord(pbX), uiSnapCoord(timeY),
                         0.63f, 0.38f, 0.38f, cDim.abgr());

            C2D_Text tx2; C2D_TextBufClear(textBuf);
            C2D_TextParse(&tx2, textBuf, tr); C2D_TextOptimize(&tx2);
            float trw, trh; C2D_TextGetDimensions(&tx2, 0.38f, 0.38f, &trw, &trh);
            C2D_DrawText(&tx2, C2D_WithColor, uiSnapCoord(pbX + pbW - trw), uiSnapCoord(timeY),
                         0.63f, 0.38f, 0.38f, cDim.abgr());

            drawRoundRect(pbX, barY, 0.64f, pbW, 4.f, 2.f, cSepLine);
            if (frac > 0.01f)
                drawRoundRect(pbX, barY, 0.65f, pbW * frac, 4.f, 2.f, cBar.abgr());
        }

        // ---- Atajos en el strip inferior: combos en cAccent, texto en cDim ----
        {
            const float sc  = 0.40f;
            const float sy  = TOP_PROG_Y + (TOP_PROG_H - 10.f) * 0.5f;
            const float z2  = 0.5f;

            struct { const char* combo; const char* label; } items[3] = {
                { "Y+^",  " Me gusta  |  " },
                { "X",    " opciones cancion  |  " },
                { "Y+v",  " ocultar Playlists" },
            };

            // Calcular ancho total para centrar el bloque
            float totalW = 0.f;
            for (auto& it : items) {
                C2D_Text tc, tl2;
                C2D_TextBufClear(textBuf); C2D_TextParse(&tc, textBuf, it.combo);
                float cw,ch; C2D_TextGetDimensions(&tc, sc, sc, &cw, &ch); totalW += cw;
                C2D_TextBufClear(textBuf); C2D_TextParse(&tl2, textBuf, it.label);
                float lw,lh; C2D_TextGetDimensions(&tl2, sc, sc, &lw, &lh); totalW += lw;
            }
            float cx = (400.f - totalW) * 0.5f;

            for (auto& it : items) {
                C2D_Text tc; C2D_TextBufClear(textBuf);
                C2D_TextParse(&tc, textBuf, it.combo); C2D_TextOptimize(&tc);
                float cw, ch; C2D_TextGetDimensions(&tc, sc, sc, &cw, &ch);
                C2D_DrawText(&tc, C2D_WithColor, uiSnapCoord(cx), uiSnapCoord(sy),
                             z2, sc, sc, cAccent.abgr());
                cx += cw;

                C2D_Text tl2; C2D_TextBufClear(textBuf);
                C2D_TextParse(&tl2, textBuf, it.label); C2D_TextOptimize(&tl2);
                float lw, lh; C2D_TextGetDimensions(&tl2, sc, sc, &lw, &lh);
                C2D_DrawText(&tl2, C2D_WithColor, uiSnapCoord(cx), uiSnapCoord(sy),
                             z2, sc, sc, cDim.abgr());
                cx += lw;
            }
        }

        // ================================================================
        // DIBUJO - PANTALLA INFERIOR
        // ================================================================
        C2D_TargetClear(bot, cBgBot.abgr());
        C2D_SceneBegin(bot);

        // ---- Header de la pantalla inferior ----
        {
            C2D_DrawRectSolid(0, 0, 0.2f, 320.f, HEADER_H, cPanelBg);
            C2D_DrawRectSolid(0, HEADER_H-1.f, 0.25f, 320.f, 1.f, cSepLine);

            // Seccion izquierda: etiqueta "Playlists"
            if (plColW > 20.f) {
                uiDrawTextEllipsis(textBuf, "Playlists", 4.f, 2.f,
                                   plColW - PL_SB_W - 6.f, 0.38f, cDim.abgr());
            }

            // Seccion derecha: nombre playlist activa + conteo + botones
            float sepX = plColW + (plColW > 1.f ? SEP_COL_W : 0.f);
            float hdrTextX = sepX + 4.f;

            // Contador "X / Y" solo cuando se ve el playlist en reproduccion
            if (haveMusic && pl.size() > 0 && activePlIdx == playingPlIdx) {
                char posStr[24];
                snprintf(posStr, sizeof(posStr), "%d/%d",
                         (int)pl.currentOrderIndex() + 1, (int)pl.size());
                float pw, ph;
                C2D_Text pt; C2D_TextBufClear(textBuf);
                C2D_TextParse(&pt, textBuf, posStr); C2D_TextOptimize(&pt);
                C2D_TextGetDimensions(&pt, 0.36f, 0.36f, &pw, &ph);
                float posX = SRCH_X - pw - 4.f;
                C2D_DrawText(&pt, C2D_WithColor, posX, 2.f, 0.4f, 0.36f, 0.36f, cDim.abgr());
                // El nombre de la playlist usa el espacio hasta el contador
                float hdrTextW = posX - hdrTextX - 4.f;
                if (activePlIdx >= 0) {
                    const PlaylistEntry* ape = catalog.at(activePlIdx);
                    if (ape) {
                        const char* plName = ape->isFavorites ? "Favoritos" : ape->folder.c_str();
                        uiDrawTextEllipsis(textBuf, plName, hdrTextX, 2.f, hdrTextW, 0.38f,
                                           ape->isFavorites ? C2D_Color32(0xFF,0x80,0xA0,0xFF)
                                                            : cText.abgr());
                    }
                }
            } else if (activePlIdx >= 0) {
                float hdrTextW = SRCH_X - hdrTextX - 4.f;
                const PlaylistEntry* ape = catalog.at(activePlIdx);
                if (ape) {
                    const char* plName = ape->isFavorites ? "Favoritos" : ape->folder.c_str();
                    char hdrInfo[64];
                    snprintf(hdrInfo, sizeof(hdrInfo), "%s  (%d)", plName, ape->trackCount);
                    uiDrawTextEllipsis(textBuf, hdrInfo, hdrTextX, 2.f, hdrTextW, 0.38f,
                                       ape->isFavorites ? C2D_Color32(0xFF,0x80,0xA0,0xFF)
                                                        : cText.abgr());
                }
            }

            // Boton busqueda (lupa)
            {
                bool srchHit = (tzActive == TZone::SearchBtn);
                bool srchOn  = (songMenuState == SongMenuState::Search);
                u32 srchBg = srchHit ? cAccent.abgr()
                           : srchOn  ? C2D_Color32(0x20,0x38,0x36,0xFF)
                                     : 0xFF252535;
                drawRoundRect(SRCH_X, SRCH_Y, 0.3f, SRCH_W, SRCH_H, 3.f, srchBg);
                // Icono lupa: circulo exterior + circulo interior (para crear un aro) + mango
                u32 iCol = (srchHit || srchOn) ? 0xFF101018 : cText.abgr();
                float scx = SRCH_X + 6.5f, scy = SRCH_Y + 5.5f;
                C2D_DrawCircleSolid(scx, scy, 0.4f, 3.8f, iCol);
                C2D_DrawCircleSolid(scx, scy, 0.41f, 2.3f, srchBg);   // vaciado interior
                C2D_DrawRectSolid(scx+1.5f, scy+2.5f, 0.4f, 2.f, 4.5f, iCol);  // mango
            }

            // Boton jump en el header
            bool jumpHit = (tzActive == TZone::Jump);
            drawRoundRect(JUMP_X, JUMP_Y, 0.3f, JUMP_W, JUMP_H, 3.f,
                          jumpHit ? cAccent.abgr() : 0xFF252535);
            C2D_Text jt; C2D_TextBufClear(textBuf);
            C2D_TextParse(&jt, textBuf, ">|"); C2D_TextOptimize(&jt);
            float jw,jh; C2D_TextGetDimensions(&jt,0.34f,0.34f,&jw,&jh);
            C2D_DrawText(&jt, C2D_WithColor,
                         JUMP_X+(JUMP_W-jw)*0.5f, JUMP_Y+(JUMP_H-jh)*0.5f, 0.4f,
                         0.34f, 0.34f, jumpHit ? 0xFF101018 : cText.abgr());
        }

        // Separador encima del seek bar
        C2D_DrawRectSolid(0, LIST_Y0 + LIST_H, 0.3f, 320.f, 1.f, cSepLine);
        // Fondo del area de seek
        C2D_DrawRectSolid(0, SEEK_ZONE_Y, 0.1f, 320.f, SEEK_ZONE_H, cPanelBg);
        // Separador encima de controles
        C2D_DrawRectSolid(0, CTRL_ZONE_Y-1.f, 0.3f, 320.f, 1.f, cSepLine);
        // Fondo de controles
        C2D_DrawRectSolid(0, CTRL_ZONE_Y, 0.1f, 320.f, CTRL_H+4.f, cPanelBg);

        // ---- Columna de playlists (animada) ----
        if (plColW > 4.f) {
            C2D_DrawRectSolid(0, LIST_Y0, 0.15f, plColW, LIST_H, cPanelBg);

            float listH = LIST_H;
            int plTotal = (int)catalog.size();

            // Scrollbar de playlists
            float plSBX = plColW - PL_SB_W;
            drawScrollbar(plSBX, LIST_Y0, 0.45f, PL_SB_W, listH,
                          plScrollF, plTotal, LIST_MAX_LINES,
                          cSepLine, cAccent.abgr());

            for (int row = 0; row < LIST_MAX_LINES; ++row) {
                int idx = plScroll + row;
                if (idx >= plTotal) break;
                const PlaylistEntry* pe = catalog.at(idx);
                if (!pe) break;
                bool isActive  = (idx == activePlIdx);
                bool isCursor  = (idx == plCursor && playerFocus == 0);
                float ly = LIST_Y0 + row * LIST_LINE_H;

                // Fondo de fila activa
                if (isActive)
                    drawRoundRect(1.f, ly+1.f, 0.3f,
                                  plColW - PL_SB_W - 3.f, LIST_LINE_H - 2.f,
                                  3.f, cRowHlPl);
                // Borde de cursor de navegacion
                if (isCursor)
                    drawRoundRectBorder(1.f, ly+1.f, 0.35f,
                                        plColW - PL_SB_W - 3.f, LIST_LINE_H - 2.f,
                                        3.f, 0x00000000, cAccent.abgr(), 1.f);

                const float iconSlot = 14.f * plIconT;
                const float iconX = 2.f;
                const float iconY = ly + (LIST_LINE_H - 14.f) * 0.5f;

                if (pe->isFavorites) {
                    // Entrada especial: muestra un corazon en lugar de icono
                    if (plIconT > 0.05f) {
                        float hx = iconX + iconSlot * 0.5f - 3.f;
                        float hy = iconY + 2.f;
                        u32 heartCol = isActive ? cAccent.abgr() : C2D_Color32(0xCC,0x50,0x70,0xFF);
                        drawRoundRect(hx,        hy,       0.5f, 5.f, 4.f, 2.f, heartCol);
                        drawRoundRect(hx + 4.f,  hy,       0.5f, 5.f, 4.f, 2.f, heartCol);
                        C2D_DrawTriangle(hx - 1.f, hy + 3.f, heartCol,
                                         hx + 10.f, hy + 3.f, heartCol,
                                         hx + 4.5f, hy + 8.f, heartCol, 0.5f);
                    }
                } else if (plIconT > 0.05f) {
                    const LoadedImage& iconImg = pe->hasIcon() ? pe->icon : defaultPlaylistImg;
                    if (iconImg.ok) {
                        float iconS = 14.f * plIconT;
                        float sx = iconS / iconImg.img.subtex->width;
                        float sy = iconS / iconImg.img.subtex->height;
                        C2D_DrawImageAt(iconImg.img, iconX, iconY, 0.5f, nullptr, sx, sy);
                    } else {
                        drawRoundRect(iconX, iconY, 0.5f, 14.f * plIconT, 14.f * plIconT,
                                      2.f, cSepLine);
                    }
                }

                float nameX = iconX + iconSlot + (iconSlot > 0.5f ? 4.f : 0.f);
                float nameW = plSBX - nameX - 4.f;
                if (nameW < 8.f) nameW = 8.f;
                static const std::string kFavName = "Favoritos";
                const std::string& displayName = pe->isFavorites ? kFavName : pe->folder;
                u32 nameCol = pe->isFavorites
                    ? (isActive ? cText.abgr() : C2D_Color32(0xCC,0x50,0x70,0xFF))
                    : cText.abgr();
                uiDrawTextEllipsis(textBuf, displayName, nameX, ly + 3.f, nameW, 0.40f, nameCol);

                // Numero de canciones (solo si hay ancho suficiente)
                if (plColW > 58.f) {
                    char cnt[6]; snprintf(cnt, sizeof(cnt), "%d", pe->trackCount);
                    C2D_Text cx2; C2D_TextBufClear(textBuf);
                    C2D_TextParse(&cx2, textBuf, cnt); C2D_TextOptimize(&cx2);
                    float cw,ch2; C2D_TextGetDimensions(&cx2,0.36f,0.36f,&cw,&ch2);
                    C2D_DrawText(&cx2, C2D_WithColor, plSBX - cw - 2.f, ly+6.f, 0.5f,
                                 0.36f, 0.36f, cDim.abgr());
                }
            }
        }

        // Separador vertical entre columnas
        if (plColW > 1.f) {
            float sx = plColW;
            C2D_DrawRectSolid(sx, LIST_Y0, 0.4f, SEP_COL_W, LIST_H, cSepLine);
        }

        // ---- Columna de canciones ----
        // Rebuild cache de liked solo si algo cambio desde el ultimo frame.
        if (songLikedCacheDirty) rebuildLikedCache();
        {
            float listH   = LIST_H;
            int songTotal = (int)viewPl.size();

            // Scrollbar
            drawScrollbar(SONG_SB_X, LIST_Y0, 0.45f, SONG_SB_W, listH,
                          songScrollF, songTotal, LIST_MAX_LINES,
                          cSepLine, cAccent.abgr());

            // Ancho util: numero/icono | titulo | duracion | scrollbar
            const float numX   = songX + 2.f;
            const float durX   = SONG_SB_X - 2.f;
            const float titleX = numX + NUM_W + 5.f;
            const float titleW = durX - titleX - 36.f; // 36 ≈ ancho max de duracion

            for (int row = 0; row < LIST_MAX_LINES; ++row) {
                int idx = songScroll + row;
                if (idx >= songTotal) break;
                const Track* t = viewPl.trackAtOrder((size_t)idx);
                if (!t) break;
                bool isCur    = (idx == curSong);
                bool isCursor = (idx == songCursor && playerFocus == 1);
                float ly = LIST_Y0 + row * LIST_LINE_H;

                // Fondo de fila activa (cancion sonando)
                if (isCur)
                    drawRoundRect(songX+1.f, ly+1.f, 0.3f,
                                  SONG_SB_X - songX - 2.f, LIST_LINE_H-2.f,
                                  3.f, cRowHlSong);
                // Borde de cursor de navegacion
                if (isCursor)
                    drawRoundRectBorder(songX+1.f, ly+1.f, 0.35f,
                                        SONG_SB_X - songX - 2.f, LIST_LINE_H-2.f,
                                        3.f, 0x00000000, cAccent.abgr(), 1.f);

                // Indicador de like: barra vertical delgada en el borde izquierdo de la fila
                if ((size_t)idx < songLikedCache.size() && songLikedCache[(size_t)idx])
                    C2D_DrawRectSolid(songX + 1.f, ly + 3.f, 0.5f,
                                      2.f, LIST_LINE_H - 6.f,
                                      C2D_Color32(0xFF,0x70,0x90,0xFF));

                // Numero o icono play
                if (isCur && playing) {
                    if (icPlaySmall.ok && icPlaySmall.img.subtex) {
                        float iconS = fminf(14.f, (float)icPlaySmall.img.subtex->width);
                        float sx2 = iconS / icPlaySmall.img.subtex->width;
                        float sy2 = iconS / icPlaySmall.img.subtex->height;
                        float ix2 = numX + (NUM_W - iconS) * 0.5f;
                        float iy2 = ly + (LIST_LINE_H - iconS) * 0.5f;
                        C2D_ImageTint tint; C2D_PlainImageTint(&tint, cAccent.abgr(), 1.f);
                        C2D_DrawImageAt(icPlaySmall.img, ix2, iy2, 0.5f, &tint, sx2, sy2);
                    } else {
                        // Triangulo de play procedural
                        float cx2 = numX + NUM_W * 0.5f - 1.f;
                        float cy2 = ly + LIST_LINE_H * 0.5f;
                        C2D_DrawTriangle(cx2-4.f, cy2-5.f, cAccent.abgr(),
                                         cx2-4.f, cy2+5.f, cAccent.abgr(),
                                         cx2+5.f, cy2,     cAccent.abgr(), 0.5f);
                    }
                } else {
                    char numBuf[12]; snprintf(numBuf, sizeof(numBuf), "%d", idx + 1);
                    C2D_Text nt; C2D_TextBufClear(textBuf);
                    C2D_TextParse(&nt, textBuf, numBuf); C2D_TextOptimize(&nt);
                    float nw, nh; C2D_TextGetDimensions(&nt, 0.44f, 0.44f, &nw, &nh);
                    C2D_DrawText(&nt, C2D_WithColor,
                                 uiSnapCoord(numX + NUM_W - nw - 1.f),
                                 uiSnapCoord(ly + (LIST_LINE_H - nh) * 0.5f),
                                 0.5f, 0.44f, 0.44f,
                                 isCur ? cAccent.abgr() : cDim.abgr());
                }

                std::string dispTitle = showFilename ? filenameStem(t->path) : t->title;
                uiDrawTextEllipsis(textBuf, dispTitle, titleX, ly + 3.f, titleW, 0.42f,
                                   cText.abgr());

                // Duracion (mismo tamano que titulo)
                char dur[12];
                int durSec = t->durationSec;
                if (durSec <= 0 && isCur && audioOk)
                    durSec = (int)audio.durationSeconds();
                fmtTime(dur, sizeof(dur), durSec);
                C2D_Text dx;
                if (uiParseText(&dx, textBuf, dur)) {
                    float dw = 0.f, dh = 0.f;
                    C2D_TextGetDimensions(&dx, 0.42f, 0.42f, &dw, &dh);
                    C2D_DrawText(&dx, C2D_WithColor,
                                 uiSnapCoord(SONG_SB_X - dw - 3.f),
                                 uiSnapCoord(ly + (LIST_LINE_H - dh) * 0.5f),
                                 0.5f, 0.42f, 0.42f,
                                 isCur ? cDim.abgr() : 0xFF525260);
                }

            }

            if (songTotal == 0) {
                C2D_Text tx; C2D_TextBufClear(textBuf);
                C2D_TextParse(&tx, textBuf, "Lista vacia"); C2D_TextOptimize(&tx);
                C2D_DrawText(&tx, C2D_WithColor, songX+8.f, LIST_Y0 + LIST_H*0.5f - 8.f, 0.5f,
                             0.45f,0.45f, cDim.abgr());
            }
        }

        // ---- Seek bar (interactiva) ----
        {
            float frac = draggingBar ? dragFrac : clampf(trackPos/trackLen,0.f,1.f);
            float showPos = draggingBar ? dragFrac*trackLen : trackPos;
            char tl[12], tr[12];
            fmtTime(tl, sizeof(tl), (int)showPos);
            fmtTime(tr, sizeof(tr), (int)trackLen);

            // Tiempo izquierda
            C2D_Text tx; C2D_TextBufClear(textBuf);
            C2D_TextParse(&tx, textBuf, tl); C2D_TextOptimize(&tx);
            C2D_DrawText(&tx, C2D_WithColor, 4.f, SEEK_ZONE_Y+4.f, 0.5f,
                         0.42f, 0.42f, cDim.abgr());
            // Track (con extremos redondeados)
            drawRoundRect(SEEK_X, SEEK_Y, 0.4f, SEEK_W, 4.f, 2.f, cSepLine);
            // Relleno
            if (frac > 0.01f)
                drawRoundRect(SEEK_X, SEEK_Y, 0.5f, SEEK_W*frac, 4.f, 2.f, cBar.abgr());
            // Thumb interactivo
            C2D_DrawCircleSolid(SEEK_X + SEEK_W*frac, SEEK_Y+2.f, 0.6f,
                                draggingBar ? 7.f : 5.f, cAccent.abgr());
            // Tiempo derecha
            C2D_Text tx2; C2D_TextBufClear(textBuf);
            C2D_TextParse(&tx2, textBuf, tr); C2D_TextOptimize(&tx2);
            C2D_DrawText(&tx2, C2D_WithColor, SEEK_X+SEEK_W+4.f, SEEK_ZONE_Y+4.f, 0.5f,
                         0.42f, 0.42f, cDim.abgr());
        }

        // ---- Controles: contenido + PNG encima ----
        {
            bool active[5] = {
                shuffle, false, playing, false,
                pl.repeat() != Playlist::Repeat::Off
            };
            // 1. Borde + relleno de cada boton (z=0.45)
            for (int i = 0; i < 5; ++i) {
                bool isPress = (tzActive == TZone::Ctrl && tzTapBtn == i);
                u32 fill   = isPress ? kColPres : (active[i] ? kColOn : kColOff);
                u32 border = (isPress || active[i]) ? kBorderOn : kBorderOff;
                drawRoundRectBorder(kBtnPX[i], CTRL_ZONE_Y + kBtnPY,
                                    0.45f, kBtnPW, kBtnPH,
                                    4.f, fill, border, 1.f);
            }

            // 2. PNG encima de todo (z=0.55), sin escalar, sin flip
            if (btnBar.ok)
                C2D_DrawImageAt(btnBar.img, 0.f, CTRL_ZONE_Y, 0.55f, nullptr, 1.f, 1.f);
        }

        // ---- Modal de opciones de cancion ----
        if (songMenuState != SongMenuState::None) {
            // Fondo semi-opaco
            C2D_DrawRectSolid(0, 0, 0.7f, 320.f, 240.f, C2D_Color32(0,0,0,180));

            if (songMenuState == SongMenuState::Main) {
                // Caja modal
                // Caja mas alta para 5 opciones
                drawRoundRectBorder(15.f, 16.f, 0.72f, 290.f, 208.f, 6.f,
                    C2D_Color32(0x10,0x10,0x22,0xFF), cAccent.abgr(), 1.5f);

                // Titulo (nombre cancion truncado)
                const Track* mt = pl.trackAtOrder((size_t)songMenuTrackIdx);
                if (mt) {
                    uiDrawTextEllipsis(textBuf, mt->title, 26.f, 24.f, 278.f, 0.44f, cText.abgr(), 0.74f);
                }
                C2D_DrawRectSolid(20.f, 42.f, 0.73f, 280.f, 1.f, cSepLine);

                // Etiqueta dinamica del like (opcion 0)
                bool curLiked = false;
                if (mt) curLiked = favDB.isLiked(FavoritesDB::pathToKey(mt->path));
                const char* likeLabel = curLiked ? "Quitar de Favoritos" : "Agregar a Favoritos";

                // 5 opciones: like, copiar, mover, eliminar, cancelar
                static const float kOptY[5] = {44.f, 72.f, 100.f, 128.f, 158.f};
                static const float kOptH[5] = {25.f, 25.f, 25.f,  25.f,  20.f};
                for (int i = 0; i < 5; ++i) {
                    bool pressed  = (tzModalBtn == i);
                    bool selected = (i == songMenuCursor);
                    u32 fill, border;
                    if (i == 0) {
                        // Like: color rosado/rojo suave
                        u32 likeBase = curLiked ? C2D_Color32(0x45,0x18,0x28,0xFF)
                                                : C2D_Color32(0x20,0x20,0x35,0xFF);
                        fill   = pressed  ? C2D_Color32(0x60,0x25,0x35,0xFF)
                               : selected ? C2D_Color32(0x3A,0x18,0x28,0xFF)
                                          : likeBase;
                        border = curLiked ? (selected ? C2D_Color32(0xFF,0x80,0xA0,0xFF)
                                                      : C2D_Color32(0xCC,0x50,0x70,0xFF))
                                          : (selected ? cAccent.abgr()
                                                      : C2D_Color32(0x38,0x38,0x58,0xFF));
                    } else if (i == 3) {
                        // Eliminar: rojo
                        fill   = pressed  ? C2D_Color32(0x80,0x20,0x20,0xFF)
                               : selected ? C2D_Color32(0x60,0x18,0x18,0xFF)
                                          : C2D_Color32(0x40,0x18,0x18,0xFF);
                        border = selected ? C2D_Color32(0xCC,0x44,0x44,0xFF)
                                          : C2D_Color32(0x88,0x30,0x30,0xFF);
                    } else if (i == 4) {
                        // Cancelar: gris/neutro
                        fill   = pressed  ? C2D_Color32(0x30,0x30,0x45,0xFF)
                               : selected ? C2D_Color32(0x28,0x28,0x40,0xFF)
                                          : C2D_Color32(0x1A,0x1A,0x2C,0xFF);
                        border = selected ? cAccent.abgr() : C2D_Color32(0x38,0x38,0x55,0xFF);
                    } else {
                        fill   = pressed  ? C2D_Color32(0x25,0x38,0x37,0xFF)
                               : selected ? C2D_Color32(0x1E,0x30,0x2E,0xFF)
                                          : C2D_Color32(0x20,0x20,0x35,0xFF);
                        border = selected ? cAccent.abgr() : C2D_Color32(0x38,0x38,0x58,0xFF);
                    }
                    drawRoundRectBorder(25.f, kOptY[i], 0.73f, 270.f, kOptH[i], 4.f,
                                        fill, border, selected ? 1.5f : 1.f);

                    const char* label = (i == 0) ? likeLabel
                                      : (i == 1) ? "Copiar a otro playlist"
                                      : (i == 2) ? "Mover a otro playlist"
                                      : (i == 3) ? "Eliminar del playlist"
                                                 : "Cancelar";
                    u32 tcol = (i == 0) ? (curLiked ? C2D_Color32(0xFF,0x80,0xA0,0xFF) : cText.abgr())
                             : (i == 3) ? C2D_Color32(0xDD,0x66,0x66,0xFF)
                             : (i == 4) ? cDim.abgr()
                             :            cText.abgr();
                    uiDrawTextEllipsis(textBuf, label, 35.f, kOptY[i] + 5.f,
                                       250.f, 0.44f, tcol, 0.74f);
                }

            } else if (songMenuState == SongMenuState::PlPicker) {
                const char* title = songMenuIsMove ? "Mover a..." : "Copiar a...";
                drawRoundRectBorder(8.f, 5.f, 0.72f, 304.f, 228.f, 6.f,
                    C2D_Color32(0x10,0x10,0x22,0xFF), cAccent.abgr(), 1.5f);

                uiDrawTextEllipsis(textBuf, title, 18.f, 13.f, 280.f, 0.46f, cText.abgr(), 0.74f);
                C2D_DrawRectSolid(13.f, 30.f, 0.73f, 294.f, 1.f, cSepLine);

                // Lista de playlists reales (excluye favoritos en idx 0).
                // plScrInt es el desplazamiento 0-based sobre las playlists reales.
                // El indice en catalogo = plScrInt + row + 1.
                int plPickTotal = (int)catalog.size() - 1;  // sin contar favoritos
                int plScrInt = (int)songMenuPlScroll;
                const int PL_PICK_ROWS = 8;
                for (int row = 0; row < PL_PICK_ROWS; ++row) {
                    int catIdx = plScrInt + row + 1;  // +1 salta favoritos
                    if (catIdx >= (int)catalog.size()) break;
                    const PlaylistEntry* pe = catalog.at((size_t)catIdx);
                    if (!pe || pe->isFavorites) break;
                    float ly2 = 33.f + row * 22.f;
                    bool pressed  = (tzModalBtn == row + 10);
                    bool selected = (catIdx == plPickerCursor);
                    bool isActive = (catIdx == activePlIdx);
                    if (pressed)
                        drawRoundRect(14.f, ly2+1.f, 0.73f, 280.f, 20.f, 3.f, cAccent.abgr());
                    else if (selected)
                        drawRoundRectBorder(14.f, ly2+1.f, 0.73f, 280.f, 20.f, 3.f,
                            C2D_Color32(0x18,0x28,0x28,0xFF), cAccent.abgr(), 1.5f);
                    else if (isActive)
                        drawRoundRect(14.f, ly2+1.f, 0.73f, 280.f, 20.f, 3.f, cRowHlPl);
                    u32 tcol2 = (isActive || selected) ? cAccent.abgr() : cText.abgr();
                    uiDrawTextEllipsis(textBuf, pe->folder, 20.f, ly2 + 4.f,
                                       270.f, 0.42f, tcol2, 0.74f);
                }
                // Scrollbar: base en playlists reales
                drawScrollbar(298.f, 33.f, 0.73f, 5.f, 176.f,
                              songMenuPlScroll, plPickTotal, PL_PICK_ROWS,
                              cSepLine, cAccent.abgr());

                // Boton cancelar
                bool canPr = (tzModalBtn == 99);
                drawRoundRectBorder(20.f, 212.f, 0.73f, 280.f, 18.f, 4.f,
                    canPr ? C2D_Color32(0x30,0x30,0x45,0xFF)
                          : C2D_Color32(0x1A,0x1A,0x2C,0xFF),
                    C2D_Color32(0x38,0x38,0x55,0xFF), 1.f);
                uiDrawTextEllipsis(textBuf, "Cancelar", 30.f, 215.f, 260.f,
                                   0.42f, cDim.abgr(), 0.74f);

            } else if (songMenuState == SongMenuState::Search) {
                // ---- Modal de busqueda ----
                drawRoundRectBorder(8.f, 5.f, 0.72f, 304.f, 228.f, 6.f,
                    C2D_Color32(0x10,0x10,0x22,0xFF), cAccent.abgr(), 1.5f);

                // Cabecera: query + boton cerrar
                char qHdr[80];
                snprintf(qHdr, sizeof(qHdr), "Buscar: %s", searchQuery.c_str());
                uiDrawTextEllipsis(textBuf, qHdr, 18.f, 10.f, 258.f, 0.42f, cText.abgr(), 0.74f);

                bool closePr = (tzModalBtn == 200);
                drawRoundRect(291.f, 7.f, 0.73f, 16.f, 16.f, 3.f,
                    closePr ? C2D_Color32(0x60,0x20,0x30,0xFF)
                            : C2D_Color32(0x30,0x18,0x28,0xFF));
                {
                    C2D_Text xt; C2D_TextBufClear(textBuf);
                    C2D_TextParse(&xt, textBuf, "X"); C2D_TextOptimize(&xt);
                    float xw=0,xh=0; C2D_TextGetDimensions(&xt,0.40f,0.40f,&xw,&xh);
                    C2D_DrawText(&xt, C2D_WithColor,
                        291.f+(16.f-xw)*0.5f, 7.f+(16.f-xh)*0.5f, 0.74f,
                        0.40f, 0.40f, cDim.abgr());
                }
                C2D_DrawRectSolid(13.f, 25.f, 0.73f, 294.f, 1.f, cSepLine);

                // Lista de resultados (8 filas de 22px, y=26..202)
                int srchTotal = (int)searchResults.size();
                int srchInt   = (int)searchScrollF;
                const int SRCH_ROWS = 8;

                for (int row = 0; row < SRCH_ROWS; ++row) {
                    int sidx = srchInt + row;
                    if (sidx >= srchTotal) break;
                    size_t orderIdx = (size_t)searchResults[(size_t)sidx];
                    const Track* ts = pl.trackAtOrder(orderIdx);
                    if (!ts) break;

                    float ly2 = 26.f + row * 22.f;
                    bool isPlay = haveMusic && (orderIdx == (size_t)pl.currentOrderIndex());
                    bool isPr   = (tzModalBtn == row + 20);
                    bool isSel  = (sidx == searchCursor);

                    if (isPlay)
                        drawRoundRect(14.f, ly2+1.f, 0.73f, 280.f, 20.f, 3.f, cRowHlSong);
                    else if (isPr)
                        drawRoundRect(14.f, ly2+1.f, 0.73f, 280.f, 20.f, 3.f,
                            C2D_Color32(0x25,0x38,0x37,0xFF));
                    else if (isSel)
                        drawRoundRectBorder(14.f, ly2+1.f, 0.73f, 280.f, 20.f, 3.f,
                            C2D_Color32(0x18,0x28,0x28,0xFF), cAccent.abgr(), 1.5f);

                    // Titulo + artista en una linea: "Titulo - Artista"
                    std::string rowLine = ts->title;
                    if (!ts->artist.empty()) rowLine += " - " + ts->artist;
                    u32 rowCol = isPlay ? cAccent.abgr() : cText.abgr();
                    uiDrawTextEllipsis(textBuf, rowLine, 20.f, ly2+5.f,
                                       272.f, 0.42f, rowCol, 0.74f);
                }

                // Scrollbar
                drawScrollbar(297.f, 26.f, 0.73f, 5.f, 176.f,
                              searchScrollF, srchTotal, SRCH_ROWS,
                              cSepLine, cAccent.abgr());

                // Pie: conteo + instruccion
                C2D_DrawRectSolid(13.f, 202.f, 0.73f, 294.f, 1.f, cSepLine);
                char cntBuf[72];
                snprintf(cntBuf, sizeof(cntBuf), "%d resultado%s   B=cerrar",
                         srchTotal, srchTotal == 1 ? "" : "s");
                uiDrawTextEllipsis(textBuf, cntBuf, 18.f, 207.f, 280.f,
                                   0.38f, cDim.abgr(), 0.74f);
                if (srchTotal == 0) {
                    uiDrawTextEllipsis(textBuf, "Sin coincidencias", 30.f, 100.f,
                                       260.f, 0.44f, cDim.abgr(), 0.74f);
                }

            } else { // Loading
                // Pantalla de carga — se muestra mientras el CPU hace I/O
                C2D_DrawRectSolid(0, 0, 0.7f, 320.f, 240.f, C2D_Color32(0,0,0,220));
                drawRoundRectBorder(35.f, 80.f, 0.72f, 250.f, 80.f, 8.f,
                    C2D_Color32(0x10,0x10,0x22,0xFF), cAccent.abgr(), 1.5f);

                const char* opMsg = pendingIsDelete ? "Eliminando..."
                                  : (songMenuIsMove  ? "Moviendo..."
                                                     : "Copiando...");
                uiDrawTextEllipsis(textBuf, opMsg, 50.f, 96.f, 220.f, 0.52f, cText.abgr(), 0.74f);
                uiDrawTextEllipsis(textBuf, "Por favor espera...", 50.f, 120.f, 220.f,
                                   0.40f, cDim.abgr(), 0.74f);

                // Barra de progreso indeterminada (estatica — se muestra mientras dura el I/O)
                C2D_DrawRectSolid(50.f, 138.f, 0.73f, 220.f, 8.f,
                                  C2D_Color32(0x25,0x25,0x40,0xFF));
                drawRoundRect(50.f, 138.f, 0.74f, 220.f, 8.f, 4.f, cAccent.abgr());
            }
        }

        // Aviso transitorio (toast) tras copiar / mover. Se dibuja sobre la
        // pantalla inferior y desaparece solo tras ~3 s.
        if (toastTimer > 0) {
            toastTimer--;
            const float bw = 300.f, bh = 26.f;
            const float bx = (320.f - bw) * 0.5f, by = 206.f;
            u32 fill = toastError ? C2D_Color32(0x40,0x12,0x12,0xF0)
                                  : C2D_Color32(0x12,0x32,0x16,0xF0);
            u32 brd  = toastError ? C2D_Color32(0xC0,0x40,0x40,0xFF)
                                  : C2D_Color32(0x40,0xC0,0x50,0xFF);
            drawRoundRectBorder(bx, by, 0.85f, bw, bh, 6.f, fill, brd, 1.5f);
            uiDrawTextEllipsis(textBuf, toastMsg, bx + 12.f, by + 7.f,
                               bw - 24.f, 0.46f, C2D_Color32(0xFF,0xFF,0xFF,0xFF), 0.86f);
        }

        C3D_FrameEnd(0);

        // Ejecutar operacion pendiente DESPUES de FrameEnd: la pantalla de
        // carga ya fue enviada al GPU y es visible mientras el CPU hace el I/O.
        if (songMenuState == SongMenuState::Loading) {
            doFileOp();
        }
    }

    // -- Limpieza --
    pl.saveMetaCache();
    viewPl.saveMetaCache();
    g_coverJob.running.store(false);
    g_durJob.running.store(false);
    g_metaJob.running.store(false);
    if (coverThread)    { threadJoin(coverThread,    U64_MAX); threadFree(coverThread); }
    if (durationThread) { threadJoin(durationThread, U64_MAX); threadFree(durationThread); }
    if (metaThread)     { threadJoin(metaThread,     U64_MAX); threadFree(metaThread); }

    btnBar.free();
    for (int i = 0; i < 6; ++i) icBatt[i].free();
    icShuffle.free();
    icRepeatAll.free();
    icRepeatOne.free();
    defaultCoverImg.free();
    defaultPlaylistImg.free();
    icPlaySmall.free();
    currentCover.free();
    catalog.clear();
    audio.exit();
    mpg123_exit();
    dspExit();
    mcuHwcExit();
    ptmuExit();
    aptSetSleepAllowed(true);
    C2D_TextBufDelete(textBuf);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    romfsExit();
    return 0;
}
