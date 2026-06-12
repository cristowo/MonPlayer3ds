// -----------------------------------------------------------------------
// MonPlayer3DS v2 — main.cpp
//
// Gestiona el ciclo de vida de la aplicacion:
//   - Inicializacion de hardware (citro2d, NDSP, PTMU, MCUHWC)
//   - Sistemas de datos: PlaylistCatalog, Playlist (pl + viewPl), FavoritesDB
//   - Hilos de fondo: caratula, metadatos, duraciones (misma arquitectura que v1)
//   - Lambdas: openPlaylist, playFromView, scans de metadata y duracion
//   - Sistema de 3 pestanas (TAB_PLAYER / TAB_PLAYLISTS / TAB_SETTINGS)
//   - Bucle principal: input → update de pestana → draw
//   - Comportamiento de auriculares y tapa (6 casos documentados)
//   - Sesion persistente (session.txt)
// -----------------------------------------------------------------------

#include <3ds.h>
#include <citro2d.h>
#include <string>
#include <vector>
#include <cmath>
#include <atomic>
#include <algorithm>
#include <functional>
#include <time.h>
#include <sys/stat.h>
#include <cstring>
#include <unistd.h>   // rmdir

// Modulos reutilizados de v1
#include "theme.h"
#include "playlist.h"
#include "audio.h"
#include "playlist_catalog.h"
#include "image_loader.h"
#include "metadata.h"      // readCoverFast, readTrackMetaText, readTrackDurationSec, applyTrackMetaDefaults
#include "ui_common.h"     // uiDrawTextEllipsis, uiDrawRoundRect, uiDrawRoundRectBorder, uiSnapCoord
#include "ui_theme_editor.h"  // teInit, teUpdate, teSave, teDrawTop, teDrawBot
#include "favorites.h"     // FavoritesDB
#include <mpg123.h>

// Modulos nuevos de v2
#include "ui_top.h"
#include "ui_tab_player.h"
#include "ui_tab_playlists.h"
#include "ui_tab_settings.h"
#include "lyrics.h"

// -----------------------------------------------------------------------
// Constantes de la interfaz
// -----------------------------------------------------------------------
static const int TAB_PLAYER    = 0;
static const int TAB_PLAYLISTS = 1;
static const int TAB_SETTINGS  = 2;

// Tab bar: 3 pestanas de igual ancho en y=0..24 de la pantalla inferior
static const float TABBAR_H   = 24.f;
static const float TABBAR_W   = 320.f / 3.f;   // ~106.7px por pestana

// -----------------------------------------------------------------------
// Logger de errores a SD (reutilizado de v1)
// -----------------------------------------------------------------------
static void logErr(const char* msg) {
    FILE* lf = fopen("sdmc:/3ds/MonPlayer3ds/log.txt", "a");
    if (!lf) return;
    time_t t = time(nullptr);
    struct tm* tm = localtime(&t);
    fprintf(lf, "[%04d-%02d-%02d %02d:%02d:%02d] v2: %s\n",
            tm->tm_year+1900, tm->tm_mon+1, tm->tm_mday,
            tm->tm_hour, tm->tm_min, tm->tm_sec, msg);
    fclose(lf);
}

// Historial: guarda las ultimas 50 canciones escuchadas en history.txt.
// Se mantiene en memoria y se vuelca a la SD cada 5 pistas y al salir,
// para no despertar la SD en cada cambio de cancion (ahorro de bateria).
// Un apagado abrupto pierde como mucho las 4 ultimas entradas.
static const char* kHistFile = "sdmc:/3ds/MonPlayer3ds/history.txt";
static std::vector<std::string> g_histLines;
static bool g_histLoaded = false;
static int  g_histDirty  = 0;   // entradas nuevas sin persistir

static void historyFlush() {
    if (g_histDirty == 0) return;
    FILE* fw = fopen(kHistFile, "w");
    if (fw) {
        for (size_t i = 0; i < g_histLines.size() && i < 50; ++i)
            fprintf(fw, "%s\n", g_histLines[i].c_str());
        fclose(fw);
    }
    g_histDirty = 0;
}

static void logHistory(const std::string& title, const std::string& artist,
                       const std::string& path) {
    if (!g_histLoaded) {
        FILE* fr = fopen(kHistFile, "r");
        if (fr) {
            char buf[512];
            while (fgets(buf, sizeof(buf), fr) && g_histLines.size() < 49) {
                size_t n = strlen(buf);
                while (n > 0 && (buf[n-1]=='\n'||buf[n-1]=='\r')) buf[--n]='\0';
                if (n > 0) g_histLines.push_back(buf);
            }
            fclose(fr);
        }
        g_histLoaded = true;
    }
    char entry[512];
    snprintf(entry, sizeof(entry), "%s|%s|%s",
             title.c_str(), artist.c_str(), path.c_str());
    g_histLines.insert(g_histLines.begin(), entry);
    if (g_histLines.size() > 50) g_histLines.resize(50);
    if (++g_histDirty >= 5) historyFlush();
}

// -----------------------------------------------------------------------
// Utilidades de archivo (reutilizadas de v1)
// -----------------------------------------------------------------------

// Tamano de un archivo en bytes, o -1 si no existe.
static long fileSizeOf(const std::string& p) {
    struct stat st;
    if (stat(p.c_str(), &st) != 0) return -1;
    return (long)st.st_size;
}

// Copia src -> dst. Devuelve true SOLO si el destino queda escrito en la SD
// con exactamente el mismo numero de bytes que la fuente. Esto evita que un
// fallo silencioso de escritura (o una truncacion) se tome por exito — algo
// critico al MOVER, porque la fuente solo se borra si esto devuelve true.
// onProgress (opcional): se llama tras cada bloque con los bytes ya escritos,
// para que el llamador pueda dibujar una barra de progreso.
static bool copyFile(const std::string& src, const std::string& dst,
                     const std::function<void(unsigned long long)>& onProgress = nullptr) {
    if (src == dst) return false;   // abrir el mismo archivo en "wb" lo truncaria a 0
    FILE* fi = fopen(src.c_str(), "rb");
    if (!fi) return false;
    FILE* fo = fopen(dst.c_str(), "wb");
    if (!fo) { fclose(fi); return false; }
    // 64KB en HEAP: el stack del hilo principal de un 3DSX es de solo 32KB,
    // asi que un buffer local de 64KB lo desbordaba y colgaba la consola
    // (este era el bug de copiar/mover, heredado de v1).
    std::vector<char> buf(65536);
    size_t n; bool ok = true;
    unsigned long long written = 0;
    while ((n = fread(buf.data(), 1, buf.size(), fi)) > 0) {
        if (fwrite(buf.data(), 1, n, fo) != n) { ok = false; break; }
        written += n;
        if (onProgress) onProgress(written);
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


static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

// -----------------------------------------------------------------------
// Hilos de fondo — misma arquitectura que v1
// -----------------------------------------------------------------------

// --- Caratula (hilo dedicado) ---
struct CoverJob {
    LightLock lock;
    std::string requestPath;
    std::atomic<bool> hasRequest{false};
    DecodedPixels result;
    std::string resultPath;
    int diag = 0;
    std::atomic<bool> resultReady{false};
    std::atomic<bool> running{true};
    // Caratula pixelada: 0 = normal; >0 = reducir a ese lado en px (el hilo
    // hace el downscale; la GPU escala luego con nearest para ver pixeles).
    std::atomic<int> pixelSize{0};
};
static CoverJob g_coverJob;

// --- Duraciones (hilo compartido con metadatos) ---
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
    // Aparcado con la tapa cerrada: el hilo idlea y deja de leer la SD.
    std::atomic<bool> paused{false};
};
static DurationJob g_durJob;

// --- Metadatos (titulo/artista/album/replaygain) ---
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
    // El hilo principal lo actualiza cada frame para que el hilo meta
    // duerma mas tiempo cuando el audio esta sonando (no saturar la SD).
    std::atomic<bool> audioPlaying{false};
    // Aparcado con la tapa cerrada: el hilo idlea y deja de leer la SD.
    std::atomic<bool> paused{false};
};
static MetaJob g_metaJob;

// -----------------------------------------------------------------------
// Toast (aviso transitorio de 3s — reutilizado de v1)
// -----------------------------------------------------------------------
struct Toast {
    std::string msg;
    int  timer = 0;   // > 0 mientras visible (~180 frames = 3s a 60fps)
    bool error = false;
    void set(const std::string& m, bool err) { msg=m; error=err; timer=180; }
};

// -----------------------------------------------------------------------
// Dibuja el tab bar (3 pestanas) en la pantalla inferior.
// Llamado desde main cada frame antes de dibujar el contenido de la pestana.
// -----------------------------------------------------------------------
// El tab bar va a z ALTO (0.90+): las listas con scroll suave (Ajustes)
// dibujan filas parcialmente por encima de y=24 con z de 0.3-0.5, y con el
// depth test gana el z mayor aunque el tab bar se dibuje despues. Con z alto
// el tab bar siempre tapa lo que se deslice por debajo.
static void drawTabBar(C2D_TextBuf buf, int activeTab,
                       u32 bgCol, u32 panelCol, u32 sepCol,
                       u32 textCol, u32 accentCol) {
    static const char* kLabels[3] = { "Actual", "Playlists", "Ajustes" };
    C2D_DrawRectSolid(0, 0, 0.90f, 320.f, TABBAR_H, panelCol);
    C2D_DrawRectSolid(0, TABBAR_H - 1.f, 0.91f, 320.f, 1.f, sepCol);

    for (int i = 0; i < 3; ++i) {
        float x = i * TABBAR_W;
        bool active = (i == activeTab);

        // Fondo de la pestana activa
        if (active)
            C2D_DrawRectSolid(x, 0, 0.92f, TABBAR_W, TABBAR_H - 1.f,
                              bgCol & 0xDDFFFFFF);

        // Linea indicadora en la parte inferior de la pestana activa
        if (active)
            C2D_DrawRectSolid(x + 2.f, TABBAR_H - 3.f, 0.94f,
                              TABBAR_W - 4.f, 2.f, accentCol);

        // Separador vertical entre pestanas
        if (i > 0)
            C2D_DrawRectSolid(x, 2.f, 0.93f, 1.f, TABBAR_H - 4.f, sepCol);

        // Etiqueta
        C2D_Text tx; C2D_TextBufClear(buf);
        C2D_TextParse(&tx, buf, kLabels[i]); C2D_TextOptimize(&tx);
        float tw, th; C2D_TextGetDimensions(&tx, 0.40f, 0.40f, &tw, &th);
        u32 tcol = active ? accentCol : (textCol & 0xAAFFFFFF);
        C2D_DrawText(&tx, C2D_WithColor,
                     uiSnapCoord(x + (TABBAR_W - tw) * 0.5f),
                     uiSnapCoord((TABBAR_H - th) * 0.5f - 1.f),
                     0.96f, 0.40f, 0.40f, tcol);
    }
}

// -----------------------------------------------------------------------
// Dibuja el toast sobre la pantalla inferior (si hay uno activo).
// -----------------------------------------------------------------------
static void drawToast(C2D_TextBuf buf, const Toast& toast) {
    if (toast.timer <= 0) return;
    const float bw = 300.f, bh = 26.f;
    const float bx = (320.f - bw) * 0.5f, by = 208.f;
    u32 fill = toast.error ? C2D_Color32(0x40,0x12,0x12,0xF0)
                           : C2D_Color32(0x12,0x32,0x16,0xF0);
    u32 brd  = toast.error ? C2D_Color32(0xC0,0x40,0x40,0xFF)
                           : C2D_Color32(0x40,0xC0,0x50,0xFF);
    uiDrawRoundRectBorder(bx, by, 0.85f, bw, bh, 6.f, fill, brd, 1.5f);
    uiDrawTextEllipsis(buf, toast.msg,
                       bx + 12.f, by + 7.f, bw - 24.f,
                       0.46f, C2D_Color32(0xFF,0xFF,0xFF,0xFF), 0.86f);
}

// -----------------------------------------------------------------------
// main
// -----------------------------------------------------------------------
int main() {
    romfsInit();
    sdLockInit();   // serializa el acceso a la SD entre todos los hilos
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();

    aptSetSleepAllowed(false);
    osSetSpeedupEnable(true);   // cache L2 + max clock en New 3DS
    ptmuInit();
    mcuHwcInit();
    gspLcdInit();   // control de retroiluminacion (timeout de pantalla)
    dspInit();

    C3D_RenderTarget* top = C2D_CreateScreenTarget(GFX_TOP,    GFX_LEFT);
    C3D_RenderTarget* bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    C2D_TextBuf textBuf   = C2D_TextBufNew(1024);

    mpg123_init();

    // -----------------------------------------------------------------------
    // Carga del tema y ajustes de usuario
    // -----------------------------------------------------------------------
    Theme theme;
    theme.load("default");

    bool showFilename      = false;   // settings.show_filename
    bool resumeOnHeadphone = false;   // settings.resume_on_headphone
    bool savePlaybackPos   = false;   // settings.save_playback_pos
    // Energia
    int  screenTimeoutSec  = 60;      // settings.screen_timeout (0 = nunca)
    int  screenOffMode     = 1;       // settings.screen_off_mode: 0=atenuar 1=apagar 2=solo inferior
    bool wifiOff           = true;    // settings.wifi_off
    bool speedupEnabled    = true;    // settings.speedup
    int  renderFps         = 15;      // settings.fps (15/20/30/60)
    int  pixelCover        = 0;       // settings.pixel_cover (0=off, 60/45/30)

    // Unico punto de lectura de settings desde el tema, con validacion de
    // rangos (un theme.cfg editado a mano no debe producir estados raros).
    auto loadSettings = [&]() {
        showFilename      = (theme.getFloat("settings.show_filename",      0.f) > 0.5f);
        resumeOnHeadphone = (theme.getFloat("settings.resume_on_headphone",0.f) > 0.5f);
        savePlaybackPos   = (theme.getFloat("settings.save_playback_pos",  0.f) > 0.5f);
        screenTimeoutSec  = (int)theme.getFloat("settings.screen_timeout", 60.f);
        screenOffMode     = (int)theme.getFloat("settings.screen_off_mode",1.f);
        wifiOff           = (theme.getFloat("settings.wifi_off",           1.f) > 0.5f);
        speedupEnabled    = (theme.getFloat("settings.speedup",            1.f) > 0.5f);
        renderFps         = (int)theme.getFloat("settings.fps",            15.f);
        pixelCover        = (int)theme.getFloat("settings.pixel_cover",    0.f);

        if (screenTimeoutSec < 0) screenTimeoutSec = 0;
        if (screenOffMode < 0 || screenOffMode > 3) screenOffMode = 1;
        if (renderFps != 15 && renderFps != 20 && renderFps != 30 && renderFps != 60)
            renderFps = 15;
        if (pixelCover != 0 && pixelCover != 60 && pixelCover != 45 && pixelCover != 30)
            pixelCover = 0;
        g_coverJob.pixelSize.store(pixelCover);
    };
    loadSettings();

    auto reloadTheme = [&]() {
        theme.load("default");
        loadSettings();
    };

    // WiFi: la app no usa red, asi que apagar la radio ahorra bateria.
    // Es el mismo interruptor que el del menu HOME (persiste fuera de la app).
    auto setWifiEnabled = [](bool enable) {
        if (R_SUCCEEDED(nwmExtInit())) {
            NWMEXT_ControlWirelessEnabled(enable);
            nwmExtExit();
        }
    };
    if (wifiOff) setWifiEnabled(false);

    // -----------------------------------------------------------------------
    // Sistemas de datos
    // -----------------------------------------------------------------------
    PlaylistCatalog catalog;
    catalog.scan();

    FavoritesDB favDB;
    favDB.load();
    catalog.setFavoritesCount(favDB.count());

    // pl = playlist de reproduccion (controla el audio)
    // viewPl = playlist visible en la pestaña Playlists
    Playlist pl;
    Playlist viewPl;
    bool haveMusic     = false;
    bool haveView      = false;
    int  activePlIdx   = -1;   // catalog index visible en la lista
    int  playingPlIdx  = -1;   // catalog index del playlist en reproduccion

    // Cache de liked por order-index de viewPl
    std::vector<bool> songLikedCache;
    bool songLikedCacheDirty = true;

    AudioEngine audio;
    bool audioOk = audio.init();
    if (!audioOk) logErr("AudioEngine::init() fallo");

    bool shuffle       = false;
    bool nextPreloaded = false;
    bool scanPending   = false;  // hay escaneo de fondo sin persistir en cache
    int  metaAppliedSinceSave = 0; // resultados de escaneo aplicados sin guardar
    std::string lastGainPath;   // ultima ruta a la que se aplico ReplayGain
    // Cola de reproduccion: nº de canciones encoladas ("a continuacion") que
    // aun no han sonado. Solo sirve para apilar nuevas detras de las previas;
    // se resetea al recargar pl, cambiar shuffle u ordenar.
    int queuedPending  = 0;

    // Sleep timer (gestionado aqui para que cuente en cualquier pestaña y con
    // la tapa cerrada). sleepMins = preset activo (0=off); sleepFrames cuenta atras.
    int  sleepMins   = 0;
    int  sleepFrames = 0;

    // -----------------------------------------------------------------------
    // Sesion persistente (session.txt)
    // -----------------------------------------------------------------------
    static const char* kSessionFile = "sdmc:/3ds/MonPlayer3ds/session.txt";

    struct SessionInfo {
        std::string folder;
        std::vector<size_t> order;
        size_t pos = 0;
        float  posSecs = 0.f;   // posicion en segundos (0=no guardada)
        bool   shuffle = false; // estado de shuffle al guardar
    };

    auto loadSession = []() -> SessionInfo {
        SessionInfo si;
        FILE* sf = fopen(kSessionFile, "r");
        if (!sf) return si;
        char line[8192];
        while (fgets(line, sizeof(line), sf)) {
            size_t n = strlen(line);
            while (n > 0 && (line[n-1]=='\n'||line[n-1]=='\r')) line[--n]='\0';
            if      (strncmp(line,"playlist=",9)==0) si.folder = line+9;
            else if (strncmp(line,"pos=",4)==0)
                si.pos = (size_t)strtoul(line+4, nullptr, 10);
            else if (strncmp(line,"pos_secs=",9)==0)
                si.posSecs = (float)atof(line+9);
            else if (strncmp(line,"shuffle=",8)==0)
                si.shuffle = (atoi(line+8) != 0);
            else if (strncmp(line,"order=",6)==0) {
                char* p = line+6;
                while (*p) { si.order.push_back((size_t)strtoul(p,&p,10)); if(*p==',')++p; }
            }
        }
        fclose(sf);
        return si;
    };

    // Guarda la sesion del playlist en reproduccion (pl). Incluye pos en
    // segundos y estado de shuffle solo si "guardar posicion" esta activo.
    auto saveSession = [&](const std::string& folder) {
        FILE* sf = fopen(kSessionFile, "w");
        if (!sf) return;
        fprintf(sf, "playlist=%s\n", folder.c_str());
        fprintf(sf, "pos=%zu\n", pl.currentOrderIndex());
        fprintf(sf, "shuffle=%d\n", shuffle ? 1 : 0);
        if (savePlaybackPos && audioOk && audio.hasTrack())
            fprintf(sf, "pos_secs=%.2f\n", (float)audio.positionSeconds());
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

    // -----------------------------------------------------------------------
    // Hilos de fondo — inicio (misma arquitectura que v1)
    // -----------------------------------------------------------------------
    LightLock_Init(&g_coverJob.lock);
    g_coverJob.running.store(true);
    LightLock_Init(&g_durJob.lock);
    g_durJob.running.store(true);
    LightLock_Init(&g_metaJob.lock);
    g_metaJob.running.store(true);

    // Prioridades: main=0x30, cover=0x31, dur/meta=0x32
    s32 mainPrio = 0x30;
    svcGetThreadPriority(&mainPrio, CUR_THREAD_HANDLE);

    auto coverThreadFn = +[](void*) {
        while (g_coverJob.running.load()) {
            if (g_coverJob.hasRequest.exchange(false)) {
                LightLock_Lock(&g_coverJob.lock);
                std::string path = g_coverJob.requestPath;
                LightLock_Unlock(&g_coverJob.lock);
                DecodedPixels px; int diag = 0;
                std::vector<uint8_t> cov = readCoverFast(path);
                if (cov.empty()) diag = 1;
                else {
                    // Caratula pixelada: pedir al decoder el tamano final ya
                    // reducido (los JPEG se decodifican a 1/2, 1/4 o 1/8 y el
                    // box filter parte de muchos menos pixeles).
                    int ps = g_coverJob.pixelSize.load();
                    px = decodeImageToPixels(cov.data(), cov.size(),
                                             ps > 0 ? (unsigned)ps : 128);
                    if (px.ok) {
                        // Reducir a la rejilla elegida; la mascara de esquinas
                        // se aplica ya en baja resolucion (el radio escala con
                        // px.w, asi que queda proporcional).
                        if (ps > 0) downscalePixels(px, (unsigned)ps);
                        applyRoundCornerMask(px, 6.f * (float)px.w / 124.f);
                    }
                    else diag = 2;
                }
                LightLock_Lock(&g_coverJob.lock);
                g_coverJob.result     = std::move(px);
                g_coverJob.resultPath = path;
                g_coverJob.diag       = diag;
                g_coverJob.resultReady.store(true);
                LightLock_Unlock(&g_coverJob.lock);
            }
            // Sin peticion pendiente la mayor parte del tiempo: 100ms de
            // sondeo bastan (la caratula tarda eso de mas en empezar a
            // decodificarse, imperceptible) y la CPU despierta 5x menos.
            svcSleepThread(100 * 1000000LL);
        }
    };
    Thread coverThread = threadCreate(coverThreadFn, nullptr, 32*1024, mainPrio+1, -1, false);

    auto durationThreadFn = +[](void*) {
        while (g_durJob.running.load()) {
            if (g_durJob.paused.load()) { svcSleepThread(200 * 1000000LL); continue; }
            std::string path; uint32_t gen = 0; bool work = false;
            LightLock_Lock(&g_durJob.lock);
            if (g_durJob.nextIndex < g_durJob.queue.size()) {
                path = g_durJob.queue[g_durJob.nextIndex++];
                gen = g_durJob.workGen; work = true;
            }
            LightLock_Unlock(&g_durJob.lock);
            if (work) {
                if (g_metaJob.audioPlaying.load()) svcSleepThread(40 * 1000000LL);
                u64 t0 = osGetTime();
                int sec = readTrackDurationSec(path);
                u64 dtMs = osGetTime() - t0;
                if (dtMs > 3000) {
                    // Archivo que retuvo la SD mucho rato: dejar rastro para
                    // diagnosticar escaneos atascados (que archivo y cuanto).
                    FILE* lf = fopen("sdmc:/3ds/MonPlayer3ds/log.txt", "a");
                    if (lf) {
                        fprintf(lf, "dur: lento (%llu ms): %s\n",
                                (unsigned long long)dtMs, path.c_str());
                        fclose(lf);
                    }
                }
                LightLock_Lock(&g_durJob.lock);
                if (gen == g_durJob.workGen) {
                    g_durJob.resultPath = path;
                    g_durJob.resultSec  = sec;
                    g_durJob.resultGen  = gen;
                    g_durJob.resultReady.store(true);
                }
                LightLock_Unlock(&g_durJob.lock);
                svcSleepThread(g_metaJob.audioPlaying.load() ? 35*1000000LL : 4*1000000LL);
            } else {
                // Cola vacia: sondeo lento (los scans nuevos tardan <=100ms
                // en arrancar, irrelevante para un escaneo de fondo).
                svcSleepThread(100 * 1000000LL);
            }
        }
    };
    Thread durationThread = threadCreate(durationThreadFn, nullptr, 32*1024, mainPrio+2, -1, false);

    auto metaThreadFn = +[](void*) {
        while (g_metaJob.running.load()) {
            if (g_metaJob.paused.load()) { svcSleepThread(200 * 1000000LL); continue; }
            std::string path; uint32_t gen = 0; bool work = false;
            LightLock_Lock(&g_metaJob.lock);
            if (g_metaJob.nextIndex < g_metaJob.queue.size()) {
                path = g_metaJob.queue[g_metaJob.nextIndex++];
                gen  = g_metaJob.workGen; work = true;
            }
            LightLock_Unlock(&g_metaJob.lock);
            if (work) {
                if (g_metaJob.audioPlaying.load()) svcSleepThread(35 * 1000000LL);
                while (g_metaJob.resultReady.load()) svcSleepThread(5 * 1000000LL);
                size_t sl = path.rfind('/'), dot = path.rfind('.');
                std::string fn = (sl != std::string::npos) ? path.substr(sl+1) : path;
                std::string stem = (dot != std::string::npos && dot > sl)
                                   ? fn.substr(0, fn.size()-(path.size()-dot)) : fn;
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
                svcSleepThread(g_metaJob.audioPlaying.load() ? 30*1000000LL : 5*1000000LL);
            } else {
                // Cola vacia: sondeo lento, igual que el hilo de duraciones.
                svcSleepThread(100 * 1000000LL);
            }
        }
    };
    Thread metaThread = threadCreate(metaThreadFn, nullptr, 32*1024, mainPrio+2, -1, false);

    // -----------------------------------------------------------------------
    // Caratula actual (subida a GPU, liberada al cambiar de pista)
    // -----------------------------------------------------------------------
    // Caratula por defecto: se muestra cuando la cancion no tiene cover embebido.
    LoadedImage defaultCoverImg = loadPngImage(
        "sdmc:/3ds/MonPlayer3ds/icons/default_cover.png");

    LoadedImage currentCover;
    std::string coverForPath;

    // Solicita al hilo de caratula que decodifique la imagen de la pista actual.
    // Solo pide caratula cuando el engine de audio tiene una pista cargada;
    // evita que un stop() o inicio sin audio vuelva a solicitar la ultima imagen.
    auto refreshCover = [&]() {
        const Track* cur = (audioOk && audio.hasTrack()) ? pl.current() : nullptr;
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

    // Sube la caratula decodificada a GPU cuando el hilo de caratula la tiene lista.
    // DEBE llamarse despues de C3D_FrameBegin (GPU libre para recibir la textura).
    auto pollCover = [&]() {
        if (!g_coverJob.resultReady.load()) return;
        LightLock_Lock(&g_coverJob.lock);
        DecodedPixels px    = std::move(g_coverJob.result);
        std::string forPath = g_coverJob.resultPath;
        g_coverJob.resultReady.store(false);
        LightLock_Unlock(&g_coverJob.lock);
        if (forPath == coverForPath && px.ok) {
            currentCover.free();
            // pixelCover > 0: filtro nearest para que la GPU escale la
            // miniatura mostrando pixeles nitidos (estilo pixel art).
            currentCover = uploadPixelsToGpu(px, pixelCover > 0);
        }
    };

    // -----------------------------------------------------------------------
    // Lambdas de scan — solo encolan tracks sin datos en cache
    // -----------------------------------------------------------------------

    // Encola tracks de pl sin metadata cacheada (title, artist, album).
    // La pista actual va primero para que su info aparezca cuanto antes.
    auto startMetaScan = [&]() {
        if (showFilename) return;  // modo nombre-de-archivo: no leer ID3
        uint32_t gen = g_metaJob.generation.fetch_add(1) + 1;
        LightLock_Lock(&g_metaJob.lock);
        g_metaJob.queue.clear();
        g_metaJob.nextIndex = 0;
        g_metaJob.workGen   = gen;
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

    // Encola tracks de pl sin duracion cacheada.
    auto startDurationScan = [&]() {
        uint32_t gen = g_durJob.generation.fetch_add(1) + 1;
        LightLock_Lock(&g_durJob.lock);
        g_durJob.queue.clear();
        g_durJob.nextIndex = 0;
        g_durJob.workGen   = gen;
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

    // Versiones para viewPl (cuando se navega a un playlist diferente al que reproduce)
    auto startViewMetaScan = [&]() {
        if (showFilename) return;
        uint32_t gen = g_metaJob.generation.fetch_add(1) + 1;
        LightLock_Lock(&g_metaJob.lock);
        g_metaJob.queue.clear();
        g_metaJob.nextIndex = 0;
        g_metaJob.workGen   = gen;
        for (size_t i = 0; i < viewPl.size(); ++i) {
            const Track* t = viewPl.trackAtIndex(i);
            if (t && !t->metaCached)
                g_metaJob.queue.push_back(t->path);
        }
        LightLock_Unlock(&g_metaJob.lock);
    };

    auto startViewDurationScan = [&]() {
        uint32_t gen = g_durJob.generation.fetch_add(1) + 1;
        LightLock_Lock(&g_durJob.lock);
        g_durJob.queue.clear();
        g_durJob.nextIndex = 0;
        g_durJob.workGen   = gen;
        for (size_t i = 0; i < viewPl.size(); ++i) {
            const Track* t = viewPl.trackAtIndex(i);
            if (t && t->durationSec <= 0)
                g_durJob.queue.push_back(t->path);
        }
        LightLock_Unlock(&g_durJob.lock);
    };

    // Consume resultados de los hilos y los aplica a pl y viewPl.
    // Llamado cada frame en el bucle principal.
    auto pollDurations = [&]() {
        while (g_durJob.resultReady.load()) {
            LightLock_Lock(&g_durJob.lock);
            std::string path = g_durJob.resultPath;
            int   sec = g_durJob.resultSec;
            uint32_t gen = g_durJob.resultGen;
            g_durJob.resultReady.store(false);
            LightLock_Unlock(&g_durJob.lock);
            if (gen == g_durJob.workGen && sec > 0) {
                pl.setDurationForPath(path, sec);
                viewPl.setDurationForPath(path, sec);
                ++metaAppliedSinceSave;
            }
        }
    };

    auto pollMeta = [&]() {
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
                ++metaAppliedSinceSave;
            }
        }
    };

    // Reconstruye el cache de liked para viewPl.
    // Solo se llama cuando songLikedCacheDirty=true (cambio de playlist o favoritos).
    auto rebuildLikedCache = [&]() {
        size_t n = viewPl.size();
        songLikedCache.assign(n, false);
        for (size_t i = 0; i < n; ++i) {
            const Track* t = viewPl.trackAtOrder(i);
            if (t) songLikedCache[i] = favDB.isLiked(FavoritesDB::pathToKey(t->path));
        }
        songLikedCacheDirty = false;
    };

    // -----------------------------------------------------------------------
    // Helper: carga una entrada de catalogo en el playlist destino
    // -----------------------------------------------------------------------
    auto loadPE = [&](const PlaylistEntry* pe, Playlist& target) -> bool {
        if (!pe) return false;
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

    // -----------------------------------------------------------------------
    // openPlaylist: abre un playlist para visualizarlo.
    // Si no hay audio reproduciendose, tambien lo carga en pl e inicia audio.
    // Si ya hay audio reproduciendose, solo actualiza viewPl (sin interrumpir).
    // -----------------------------------------------------------------------
    auto openPlaylist = [&](size_t i) {
        const PlaylistEntry* pe = catalog.at(i);
        if (!pe) return;
        bool keepAudio = haveMusic && audioOk && audio.hasTrack();

        viewPl.saveMetaCache();
        haveView    = loadPE(pe, viewPl);
        activePlIdx = (int)i;
        songLikedCacheDirty = true;
        viewPl.setRepeat(Playlist::Repeat::All);

        if (!keepAudio) {
            pl.saveMetaCache();
            // viewPl acaba de escanear esta misma playlist: copiarla evita
            // recorrer la carpeta entera otra vez (con playlists grandes la
            // doble carga congelaba la UI y cortaba el audio).
            pl           = viewPl;
            haveMusic    = haveView;
            pl.setRepeat(Playlist::Repeat::All);
            playingPlIdx = (int)i;
            queuedPending = 0;
            startMetaScan();
            startDurationScan();
            // No iniciar audio automaticamente: el usuario elige la cancion
            // tocando una fila en la pestaña Playlists o los controles.
            haveMusic = false;  // playlist cargado pero sin reproduccion activa
            if (pe->isFavorites) saveSession("__favorites__");
            else saveSession(pe->folder);
        } else {
            startViewMetaScan();
            startViewDurationScan();
        }
    };

    // Posicion pendiente de seek al restaurar sesion (debe declararse antes de playFromView)
    float pendingSeekSecs = 0.f;
    // Pausar la cancion una vez cargada (restaurar sesion en pausa). No se puede
    // pausar justo tras play() porque el hilo de audio resetea paused_ al abrir.
    bool  pendingPauseOnLoad = false;

    // -----------------------------------------------------------------------
    // playFromView: reproduce la cancion viewIdx de viewPl.
    // Si viewPl es distinto a pl, sincroniza pl con viewPl antes.
    // -----------------------------------------------------------------------
    auto playFromView = [&](int viewIdx) {
        if (viewIdx < 0 || viewIdx >= (int)viewPl.size()) return;
        if (activePlIdx != playingPlIdx) {
            const PlaylistEntry* pe = (activePlIdx >= 0 && activePlIdx < (int)catalog.size())
                                      ? catalog.at((size_t)activePlIdx) : nullptr;
            if (!pe) return;
            pl.saveMetaCache();
            pl           = viewPl;   // ya escaneada en viewPl: no repetir escaneo
            haveMusic    = haveView;
            pl.setRepeat(viewPl.repeat());
            pl.setShuffle(shuffle);
            playingPlIdx = activePlIdx;
            queuedPending = 0;
            startMetaScan();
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
                if (t && audioOk) {
                    audio.play(t->path);
                    haveMusic = true;
                    // El usuario eligio cancion: cancelar seek/pausa de restauracion.
                    pendingSeekSecs = 0.f;
                    pendingPauseOnLoad = false;
                    refreshCover();
                    nextPreloaded = false;
                }
                return;
            }
        }
    };

    // -----------------------------------------------------------------------
    // Estado de los hilos de UI (una instancia por pestana)
    // -----------------------------------------------------------------------
    TabPlayerState    tabPlayer{};
    TabPlaylistsState tabPlaylists{};
    TabSettingsState  tabSettings{};
    ThemeEditorState  teState{};

    int  activeTab     = TAB_PLAYLISTS;
    bool inThemeEditor = false;

    // Vista de letras (.lrc) en la pantalla superior. lyricsMode lo alterna
    // el boton [letra] de la pestaña Actual; el .lrc se carga perezosamente
    // cuando la vista esta activa y cambia la cancion.
    bool   lyricsMode = false;
    Lyrics lyrics;

    // -----------------------------------------------------------------------
    // Estado de la barra de estado superior
    // -----------------------------------------------------------------------
    TopStatus topStatus{};
    topStatus.battLevel = 100;
    snprintf(topStatus.timeStr, sizeof(topStatus.timeStr), "--:--");
    snprintf(topStatus.dateStr, sizeof(topStatus.dateStr), "--/--");  // NOLINT

    int battTimer = 0;  // se actualiza cada 180 frames (~3s)
    int timeTimer = 0;  // se actualiza cada 60 frames (~1s)

    // Auriculares: estado y timer de sondeo (cada 30 frames ~0.5s con tapa abierta)
    auto checkHeadphone = []() -> bool {
        bool ins = false;
        DSP_GetHeadphoneStatus(&ins);
        return ins;
    };
    topStatus.headphone = checkHeadphone();
    int hpTimer = 0;

    // Casos 4/5 de auriculares (transiciones con pantalla encendida o apagada
    // y tapa abierta): pausar al desconectar, reanudar al conectar si la
    // opcion esta activa. La tapa cerrada tiene semantica propia (casos 1-3 y
    // 6: pausa incondicional sin auriculares) y no usa este helper.
    auto updateHeadphoneCases = [&]() {
        bool hp = checkHeadphone();
        if (topStatus.headphone && !hp && audioOk && !audio.isPaused())
            audio.togglePause();
        if (!topStatus.headphone && hp && audioOk && audio.isPaused() && resumeOnHeadphone)
            audio.togglePause();
        topStatus.headphone = hp;
    };

    // Avance de pista + gapless en segundo plano (tapa cerrada o pantalla
    // apagada, donde no hay UI). thresholdSec = margen de precarga de la
    // siguiente pista: mas amplio cuanto mas lento gire el bucle que llama.
    auto advanceTrackAndPreload = [&](double thresholdSec) {
        if (!audioOk) return;
        if (audio.finished()) {
            audio.clearFinished();
            const Track* t = pl.next();
            if (t) audio.play(t->path);
        }
        if (audio.hasTrack()) {
            double dur = audio.durationSeconds(), pos = audio.positionSeconds();
            if (dur > 0.0 && (dur - pos) < thresholdSec && !nextPreloaded) {
                const Track* nxt = pl.peekNext();
                if (nxt) audio.setNext(nxt->path);
                nextPreloaded = true;
            }
        }
        if (audio.trackSwitched()) {
            audio.clearTrackSwitched();
            pl.next();
            nextPreloaded = false;
        }
    };

    // -----------------------------------------------------------------------
    // Visualizador de barras
    // -----------------------------------------------------------------------
    TopVisualizer vis{};
    for (int i = 0; i < TopVisualizer::N; ++i) {
        vis.val[i]   = 0.f;
        vis.phase[i] = i * (6.2832f / TopVisualizer::N);
    }
    float clock = 0.f;
    const float DT = 1.f / 60.f;

    // -----------------------------------------------------------------------
    // Touch: gestion con tolerancia a microcortes (igual que v1)
    // -----------------------------------------------------------------------
    bool touchActivePrev   = false;
    int  touchReleaseGrace = 0;

    // -----------------------------------------------------------------------
    // Toast
    // -----------------------------------------------------------------------
    Toast toast{};

    // -----------------------------------------------------------------------
    // Cola de reproduccion: X (o el menu de cancion) inserta la cancion justo
    // despues de la actual en el ORDEN de pl. La lista visible (viewPl) no se
    // reordena, asi que el resto del reproductor no se entera: al avanzar, la
    // siguiente es la encolada, y la sesion persiste el orden tal cual.
    // -----------------------------------------------------------------------
    auto queueSongNext = [&](int viewOrderIdx) {
        if (!haveMusic || !audioOk || !audio.hasTrack()) {
            toast.set("No hay reproduccion activa", true);
            return;
        }
        if (activePlIdx != playingPlIdx) {
            toast.set("Solo en el playlist en reproduccion", true);
            return;
        }
        const Track* vt = viewPl.trackAtOrder((size_t)viewOrderIdx);
        if (!vt) return;
        const auto& ord = pl.order();
        size_t cur  = pl.currentOrderIndex();
        size_t from = (size_t)-1;
        for (size_t i = 0; i < ord.size(); ++i) {
            const Track* pt = pl.trackAtOrder(i);
            if (pt && pt->path == vt->path) { from = i; break; }
        }
        if (from == (size_t)-1) return;
        if (from == cur) { toast.set("Ya esta sonando", true); return; }

        std::vector<size_t> newOrd(ord);
        size_t val = newOrd[from];
        newOrd.erase(newOrd.begin() + (long)from);
        // Quitar un elemento anterior a la actual desplaza su indice.
        size_t newCur   = (from < cur) ? cur - 1 : cur;
        // Detras de la actual y de lo ya encolado, para apilar en orden.
        size_t insertAt = newCur + 1 + (size_t)queuedPending;
        if (insertAt > newOrd.size()) insertAt = newOrd.size();
        newOrd.insert(newOrd.begin() + (long)insertAt, val);
        pl.setOrder(newOrd, newCur);
        queuedPending++;
        // El "siguiente" precargado para gapless ya no vale: re-armar.
        audio.setNext("");
        nextPreloaded = false;
        toast.set("Se reproducira a continuacion", false);
    };

    // -----------------------------------------------------------------------
    // Ordenacion de la lista (boton [AZ] del header de Playlists).
    // Reordena viewPl y, si es el playlist en reproduccion, tambien pl
    // manteniendo la cancion actual sonando. Un orden explicito sustituye
    // al shuffle, y la busqueda activa se descarta (sus indices caducan).
    // -----------------------------------------------------------------------
    auto applySort = [&](int mode) {
        size_t n = viewPl.size();
        if (n == 0) return;
        auto sortTitle = [&](const Track* t) -> const std::string& {
            return (showFilename || t->title.empty()) ? t->filename : t->title;
        };
        auto lowered = [](std::string s) {
            for (auto& c : s) c = (char)tolower((unsigned char)c);
            return s;
        };
        std::vector<size_t> ord(n);
        for (size_t i = 0; i < n; ++i) ord[i] = i;
        if (mode != 0) {
            std::sort(ord.begin(), ord.end(), [&](size_t a, size_t b) {
                const Track* ta = viewPl.trackAtIndex(a);
                const Track* tb = viewPl.trackAtIndex(b);
                if (!ta || !tb) return a < b;
                switch (mode) {
                case 1: return lowered(sortTitle(ta)) < lowered(sortTitle(tb));
                case 2: return lowered(ta->artist)    < lowered(tb->artist);
                case 3: return ta->durationSec        < tb->durationSec;
                }
                return a < b;
            });
        }
        if (shuffle) {
            shuffle = false;
            viewPl.setShuffle(false);
            pl.setShuffle(false);
        }
        viewPl.setOrder(ord, 0);
        if (haveMusic && playingPlIdx == activePlIdx) {
            // pl comparte el indexado de tracks con viewPl (misma carpeta,
            // mismo orden de carga): aplicar el mismo orden conservando la
            // posicion de la cancion actual.
            const Track* cur = pl.current();
            std::string curPath = cur ? cur->path : "";
            size_t pos = 0;
            for (size_t i = 0; i < ord.size(); ++i) {
                const Track* t = pl.trackAtIndex(ord[i]);
                if (t && t->path == curPath) { pos = i; break; }
            }
            pl.setOrder(ord, pos);
            queuedPending = 0;
            audio.setNext("");
            nextPreloaded = false;
        }
        songLikedCacheDirty = true;
        tabPlaylists.songScrollF = 0.f;
        tabPlaylists.songCursor  = 0;
        tabPlaylists.searchOpen  = false;
        tabPlaylists.searchResults.clear();
        static const char* kSortNames[4] = {"Original", "Titulo", "Artista", "Duracion"};
        toast.set(std::string("Orden: ") + kSortNames[mode & 3], false);
    };

    // Overlay de progreso para copiar/mover: dibuja un frame minimo en la
    // pantalla inferior (la superior conserva su ultimo frame). Se llama
    // pocas veces (cada ~4%) para no frenar la copia con esperas de VBlank.
    // Seguro aqui: las operaciones corren en la fase de update, antes del
    // C3D_FrameBegin del bucle normal, asi que no hay frame en vuelo.
    auto drawFileOpProgress = [&](const char* verb, const std::string& name,
                                  float frac) {
        if (frac < 0.f) frac = 0.f;
        if (frac > 1.f) frac = 1.f;
        u32 pBg    = theme.getColor("color.bg_bottom", Color(26,26,38)).abgr();
        u32 pPanel = theme.getColor("color.panel",     Color(17,17,32)).abgr();
        u32 pText  = theme.getColor("color.text",      Color(237,237,239)).abgr();
        u32 pAcc   = theme.getColor("color.accent",    Color(90,200,170)).abgr();
        u32 pSep   = theme.getColor("color.separator", Color(37,37,58)).abgr();
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        C2D_TargetClear(bot, pBg);
        C2D_SceneBegin(bot);
        uiDrawRoundRectBorder(40.f, 86.f, 0.5f, 240.f, 68.f, 6.f, pPanel, pAcc, 1.f);
        uiDrawTextEllipsis(textBuf, verb, 52.f, 94.f, 216.f, 0.44f, pText, 0.6f);
        uiDrawTextEllipsis(textBuf, name, 52.f, 112.f, 216.f, 0.36f,
                           pText & 0xAAFFFFFFu, 0.6f);
        C2D_DrawRectSolid(52.f, 132.f, 0.6f,  216.f,        8.f, pSep);
        C2D_DrawRectSolid(52.f, 132.f, 0.65f, 216.f * frac, 8.f, pAcc);
        C3D_FrameEnd(0);
    };

    // -----------------------------------------------------------------------
    // Operaciones de archivo del menu de cancion (port de v1, con sus fixes):
    //  - favoritos: updateKey al mover, quitar al eliminar
    //  - pista actual: parar antes de mover/eliminar y reanudar despues;
    //    al copiar solo se PAUSA (la posicion se conserva) para no pelear
    //    con el decoder por la SD
    //  - copia verificada por tamano: el origen solo se borra si el destino
    //    quedo escrito de verdad
    //  - el .metacache del destino se rellena en el siguiente escaneo
    // op: 0=copiar 1=mover 2=eliminar. destIdx = indice de catalogo (copy/move).
    // -----------------------------------------------------------------------
    auto doSongFileOp = [&](int songIdx, int destIdx, int op) {
        const Track* t = viewPl.trackAtOrder((size_t)songIdx);
        if (!t) return;
        std::string srcPath = t->path;
        std::string srcKey  = FavoritesDB::pathToKey(srcPath);
        bool wasCur     = (haveMusic && pl.current() && pl.current()->path == srcPath);
        bool wasPlaying = audioOk && !audio.isPaused() && audio.hasTrack();

        const PlaylistEntry* activePe =
            (activePlIdx >= 0 && activePlIdx < (int)catalog.size())
            ? catalog.at((size_t)activePlIdx) : nullptr;
        bool activeIsFav = activePe && activePe->isFavorites;
        bool activeIsM3U = activePe && activePe->isM3U;
        std::string activeFolder = (activePe && !activeIsFav) ? activePe->folder : "";
        std::string activeM3U    = activePe ? activePe->m3uFile : "";

        // Identidades de las entradas activas: refreshCounts puede eliminar
        // carpetas vacias y desplazar los indices del catalogo.
        auto entryIdentity = [&](int idx) -> std::string {
            const PlaylistEntry* pe = (idx >= 0 && idx < (int)catalog.size())
                                      ? catalog.at((size_t)idx) : nullptr;
            if (!pe) return "";
            // Prefijos \x01/\x02 separados del resto del literal: un escape
            // hex se traga los digitos hex siguientes ('f','a' lo son).
            if (pe->isFavorites) return "\x01" "fav";
            if (pe->isM3U)       return "\x02" + pe->m3uFile;
            return pe->folder;
        };

        // Recarga viewPl (y pl si reproduce el mismo playlist) tras la op.
        auto reloadActiveView = [&]() {
            if (activeIsFav) {
                std::vector<std::string> paths;
                favDB.buildPaths(paths);
                haveView = viewPl.loadFromPaths("Favoritos", paths);
                if (playingPlIdx == activePlIdx)
                    haveMusic = pl.loadFromPaths("Favoritos", paths);
            } else if (activeIsM3U) {
                std::string m3u = "sdmc:/3ds/MonPlayer3ds/playlists/" + activeM3U;
                haveView = viewPl.loadFromM3U(m3u);
                if (playingPlIdx == activePlIdx)
                    haveMusic = pl.loadFromM3U(m3u);
            } else {
                haveView = viewPl.load(activeFolder);
                if (playingPlIdx == activePlIdx)
                    haveMusic = pl.load(activeFolder);
            }
            songLikedCacheDirty = true;
            queuedPending = 0;
            audio.setNext("");
            nextPreloaded = false;
            startViewDurationScan();
            startViewMetaScan();
            if (playingPlIdx == activePlIdx) { startDurationScan(); startMetaScan(); }
            // Clamp del scroll/cursor a la lista nueva y descartar busqueda.
            int nn = (int)viewPl.size();
            if (tabPlaylists.songCursor >= nn) tabPlaylists.songCursor = nn > 0 ? nn-1 : 0;
            float mx = (float)(nn - 8); if (mx < 0.f) mx = 0.f;
            if (tabPlaylists.songScrollF > mx) {
                tabPlaylists.songScrollF = mx;
                tabPlaylists.songScrollV = 0.f;
            }
            tabPlaylists.searchOpen = false;
            tabPlaylists.searchResults.clear();
        };

        if (op == 2) {
            // ---- Eliminar de la SD ----
            if (wasCur && audioOk) audio.stop();
            remove(srcPath.c_str());
            if (favDB.isLiked(srcKey)) favDB.toggle(srcKey);
            reloadActiveView();
            if (wasCur && haveMusic && audioOk && pl.current())
                audio.play(pl.current()->path);
            refreshCover();
            toast.set("Cancion eliminada", false);
        } else {
            // ---- Copiar / Mover ----
            bool isMove = (op == 1);
            const PlaylistEntry* dest =
                (destIdx >= 0 && destIdx < (int)catalog.size())
                ? catalog.at((size_t)destIdx) : nullptr;
            if (!dest || dest->isFavorites || dest->isM3U) return;

            size_t sl = srcPath.rfind('/');
            std::string fname  = (sl != std::string::npos) ? srcPath.substr(sl+1) : srcPath;
            std::string srcDir = (sl != std::string::npos) ? srcPath.substr(0, sl) : "";
            std::string destDir = "sdmc:/3ds/MonPlayer3ds/playlists/" + dest->folder;
            std::string dstPath = destDir + "/" + fname;

            if (dstPath == srcPath || destDir == srcDir) {
                toast.set("Destino igual al origen", true);
            } else if (fileSizeOf(dstPath) >= 0) {
                toast.set("Ya existe en " + dest->folder, true);
            } else {
                bool stopCur   = isMove && wasCur;      // el archivo actual desaparece
                bool pauseOnly = !stopCur && wasPlaying; // evitar contension de SD
                if (audioOk) {
                    if (stopCur)        audio.stop();
                    else if (pauseOnly) audio.togglePause();
                }
                mkdir(destDir.c_str(), 0777);
                const char* verb = isMove ? "Moviendo..." : "Copiando...";
                long totalSz = fileSizeOf(srcPath);
                int  lastPct = -1;
                drawFileOpProgress(verb, fname, 0.f);   // feedback inmediato
                bool ok = copyFile(srcPath, dstPath,
                    [&](unsigned long long done) {
                        if (totalSz <= 0) return;
                        int pct = (int)((done * 100ull) /
                                        (unsigned long long)totalSz);
                        if (pct - lastPct >= 4) {
                            lastPct = pct;
                            drawFileOpProgress(verb, fname, (float)pct / 100.f);
                        }
                    });
                if (ok && isMove) {
                    favDB.updateKey(srcKey, FavoritesDB::pathToKey(dstPath));
                    remove(srcPath.c_str());
                    reloadActiveView();
                }
                if (audioOk) {
                    if (stopCur && haveMusic && pl.current()) {
                        audio.play(pl.current()->path);
                        refreshCover();
                    } else if (pauseOnly) {
                        audio.togglePause();   // reanudar; la posicion se conserva
                    }
                }
                if (!ok)         toast.set("Error: no se pudo copiar", true);
                else if (isMove) toast.set("Movido a " + dest->folder, false);
                else             toast.set("Copiado a " + dest->folder, false);
            }
        }

        // Recontar el catalogo y relocalizar los indices activos (las
        // entradas pueden moverse si una carpeta quedo vacia).
        std::string activeId  = entryIdentity(activePlIdx);
        std::string playingId = entryIdentity(playingPlIdx);
        catalog.refreshCounts();
        catalog.setFavoritesCount(favDB.count());
        auto findEntry = [&](const std::string& id) -> int {
            if (id.empty()) return -1;
            for (int i = 0; i < (int)catalog.size(); ++i)
                if (entryIdentity(i) == id) return i;
            return -1;
        };
        activePlIdx  = findEntry(activeId);
        playingPlIdx = findEntry(playingId);
    };

    // -----------------------------------------------------------------------
    // Restaurar sesion.
    //  - Siempre: cargar la vista del ultimo playlist (viewPl).
    //  - Si "guardar posicion" esta activo: ademas cargar pl, restaurar el
    //    orden de shuffle y la posicion, y dejar la cancion CARGADA EN PAUSA
    //    en el segundo guardado. El usuario solo tiene que dar play.
    // -----------------------------------------------------------------------
    {
        SessionInfo si = loadSession();
        if (!si.folder.empty()) {
            for (int i = 0; i < (int)catalog.size(); ++i) {
                const PlaylistEntry* pe = catalog.at((size_t)i);
                if (!pe) continue;
                bool match = pe->isFavorites ? (si.folder == "__favorites__")
                                             : (pe->folder == si.folder);
                if (!match) continue;

                viewPl.saveMetaCache();
                haveView    = loadPE(pe, viewPl);
                activePlIdx = i;
                viewPl.setRepeat(Playlist::Repeat::All);
                songLikedCacheDirty = true;
                startViewMetaScan();
                startViewDurationScan();

                if (savePlaybackPos) {
                    // Restaurar reproduccion (en pausa). viewPl ya escaneo la
                    // carpeta: copiar en vez de re-escanear (arranque mas rapido).
                    pl           = viewPl;
                    haveMusic    = haveView;
                    playingPlIdx = i;
                    shuffle      = si.shuffle;
                    pl.setShuffle(shuffle);
                    viewPl.setShuffle(shuffle);
                    pl.setRepeat(Playlist::Repeat::All);
                    // Restaurar el orden de shuffle exacto y la posicion guardada.
                    if (!si.order.empty()) {
                        pl.setOrder(si.order, si.pos);
                        viewPl.setOrder(si.order, si.pos);
                    }
                    if (haveMusic && audioOk && pl.current()) {
                        audio.play(pl.current()->path);
                        pendingPauseOnLoad = true;    // pausar al cargar (en el loop)
                        refreshCover();
                        startMetaScan();
                        startDurationScan();
                        if (si.posSecs > 1.f) pendingSeekSecs = si.posSecs;
                        // Mostrar la pestaña Actual ya que hay cancion cargada.
                        activeTab = TAB_PLAYER;
                    }
                }
                break;
            }
        }
    }

    // -----------------------------------------------------------------------
    // Gestion de energia con la tapa cerrada
    //  - speedupOn:    refleja osSetSpeedupEnable (804MHz + L2 en New 3DS).
    //  - sleepAllowed: refleja aptSetSleepAllowed (sleep real de hardware).
    // Solo se conmutan en la transicion para no llamar a las syscalls cada frame
    // y para re-asegurar el estado tras volver de un sleep real.
    // -----------------------------------------------------------------------
    bool speedupOn    = true;    // arranque: osSetSpeedupEnable(true)
    bool sleepAllowed = false;   // arranque: aptSetSleepAllowed(false)
    auto setSpeedup = [&](bool on) {
        if (on != speedupOn) { osSetSpeedupEnable(on); speedupOn = on; }
    };
    auto setSleepAllowed = [&](bool on) {
        if (on != sleepAllowed) { aptSetSleepAllowed(on); sleepAllowed = on; }
    };

    // -----------------------------------------------------------------------
    // Timeout de pantalla con la tapa abierta (settings.screen_timeout):
    // tras N segundos sin input se atenua el brillo o se apaga la
    // retroiluminacion (settings.screen_off_mode). Cualquier boton o toque
    // despierta. La retroiluminacion es el mayor consumo de la consola.
    // -----------------------------------------------------------------------
    // DimBotOff = pantalla superior atenuada + inferior apagada (modo 3).
    enum class ScrPower { On, Dim, Off, BotOff, DimBotOff };
    ScrPower scrPower        = ScrPower::On;
    int      idleFrames      = 0;
    u32      savedBrightness = 0;      // brillo del usuario antes de atenuar
    bool     prevLidClosed   = false;  // para despertar al abrir la tapa
    bool     wakeRelease     = false;  // esperar a soltar el input que desperto

    // Render a settings.fps: la logica/input sigue a 60Hz, pero solo se
    // dibuja 1 de cada N vueltas (la GPU y el compositor descansan el resto).
    // Declarado aqui para que screenWake pueda forzar un redibujado inmediato.
    int renderPhase = 0;

    // OJO con la API de GSPLCD: PowerOn/OffBacklight reciben un BITMASK de
    // pantallas (GSPLCD_SCREEN_BOTH vale), pero las llamadas de brillo
    // (Get/SetBrightness/SetBrightnessRaw) reciben un INDICE: 1=superior,
    // 2=inferior. Pasarles el bitmask 3 no hace nada. Ademas GetBrightness
    // solo funciona en New 3DS (en Old 3DS esta stubbed), asi que el brillo
    // original puede no ser legible: en ese caso se restaura al nivel 3.
    // Lee el brillo actual si la consola lo permite (New 3DS; en Old 3DS
    // GetBrightness esta stubbed y queda 0 = desconocido).
    auto saveBrightness = [&]() {
        u32 b = 0;
        savedBrightness =
            (R_SUCCEEDED(GSPLCD_GetBrightness(1, &b)) && b >= 0x10 && b <= 0xAC)
            ? b : 0;
    };

    // Restaura el brillo de la pantalla superior (y la inferior si tambien
    // se atenuo). Sin valor guardado (Old 3DS): nivel medio del menu HOME.
    auto restoreBrightness = [&](bool alsoBottom) {
        if (savedBrightness >= 0x10) {
            GSPLCD_SetBrightnessRaw(1, savedBrightness);
            if (alsoBottom) GSPLCD_SetBrightnessRaw(2, savedBrightness);
        } else {
            GSPLCD_SetBrightness(1, 3);
            if (alsoBottom) GSPLCD_SetBrightness(2, 3);
        }
    };

    auto screenWake = [&]() {
        if (scrPower == ScrPower::Off) {
            GSPLCD_PowerOnBacklight(GSPLCD_SCREEN_BOTH);
        } else if (scrPower == ScrPower::BotOff) {
            GSPLCD_PowerOnBacklight(GSPLCD_SCREEN_BOTTOM);
        } else if (scrPower == ScrPower::DimBotOff) {
            // Reencender la inferior y devolver el brillo a la superior
            // (el registro de brillo de la inferior nunca se toco).
            GSPLCD_PowerOnBacklight(GSPLCD_SCREEN_BOTTOM);
            restoreBrightness(false);
        } else if (scrPower == ScrPower::Dim) {
            restoreBrightness(true);
        }
        scrPower = ScrPower::On;
        renderPhase = -1;   // redibujar ya en la siguiente vuelta del bucle
    };

    auto screenIdle = [&]() {
        if (screenOffMode == 1) {
            // Apagar ambas pantallas (maximo ahorro).
            GSPLCD_PowerOffBacklight(GSPLCD_SCREEN_BOTH);
            scrPower = ScrPower::Off;
        } else if (screenOffMode == 2) {
            // Apagar solo la inferior: la caratula sigue visible arriba.
            GSPLCD_PowerOffBacklight(GSPLCD_SCREEN_BOTTOM);
            scrPower = ScrPower::BotOff;
        } else if (screenOffMode == 3) {
            // Superior atenuada + inferior apagada: la caratula se sigue
            // viendo (tenue) con casi el ahorro del modo "solo inferior"
            // mas el del brillo minimo arriba.
            saveBrightness();
            GSPLCD_SetBrightnessRaw(1, 0x10);
            GSPLCD_PowerOffBacklight(GSPLCD_SCREEN_BOTTOM);
            scrPower = ScrPower::DimBotOff;
        } else if (scrPower == ScrPower::On) {
            // Atenuar ambas pantallas al minimo del backlight (raw 0x10).
            saveBrightness();
            GSPLCD_SetBrightnessRaw(1, 0x10);
            GSPLCD_SetBrightnessRaw(2, 0x10);
            scrPower = ScrPower::Dim;
        }
    };

    // El sleep timer cuenta frames a 60fps; las ramas de bajo consumo duermen
    // mas por vuelta, asi que descuentan el equivalente en frames.
    int framesPerIter = 1;

    // -----------------------------------------------------------------------
    // BUCLE PRINCIPAL
    // -----------------------------------------------------------------------
    while (aptMainLoop()) {
        hidScanInput();
        u32 kDown = hidKeysDown();
        u32 kHeld = hidKeysHeld();

        // Con pantalla apagada (total o solo inferior) por inactividad, START
        // solo despierta (el wake consume el input mas abajo); no debe cerrar
        // la app a ciegas.
        if ((kDown & KEY_START) && !inThemeEditor &&
            (scrPower == ScrPower::On || scrPower == ScrPower::Dim)) break;

        // ---- Sleep timer: cuenta atras cada frame (cualquier pestaña / tapa) ----
        // Al llegar a 0 pausa el audio. Se ejecuta antes del manejo de tapa para
        // que siga contando aunque la consola este cerrada reproduciendo.
        // framesPerIter compensa las ramas de bajo consumo, que duermen
        // 100/200ms por vuelta en lugar de 1 frame (16.6ms).
        if (sleepFrames > 0) {
            sleepFrames -= framesPerIter;
            if (sleepFrames <= 0) {
                sleepFrames = 0;
                sleepMins = 0;
                if (audioOk && !audio.isPaused()) audio.togglePause();
            }
        }
        framesPerIter = 1;
        topStatus.sleepRemainMin = (sleepFrames > 0) ? (sleepFrames + 3599) / 3600 : 0;

        // ---- L/R: anterior/siguiente incluso con tapa cerrada ----
        if (haveMusic) {
            if (kDown & KEY_R) {
                const Track* t = pl.next();
                if (t && audioOk) audio.play(t->path);
                refreshCover(); nextPreloaded = false;
            }
            if (kDown & KEY_L) {
                const Track* t = pl.prev();
                if (t && audioOk) audio.play(t->path);
                refreshCover(); nextPreloaded = false;
            }
        }

        // ---- Deteccion de tapa ----
        u8 shellState = 1;
        PTMU_GetShellState(&shellState);
        bool lidClosed = (shellState == 0);

        if (lidClosed) {
            prevLidClosed = true;
            // Ahorro con tapa cerrada (pantalla apagada): aparcar los hilos de
            // metadatos y duraciones para que la SD deje de trabajar en el bolsillo.
            // Se reactivan al abrir la tapa, continuando desde donde se quedaron.
            g_metaJob.paused.store(true);
            g_durJob.paused.store(true);

            bool hp = checkHeadphone();

            // Caso 1: tapa cerrada + sin auriculares → pausar
            // Caso 2: tapa cerrada + auriculares → seguir reproduciendo
            // Caso 3: tapa cerrada + auriculares → se desconectan → pausar
            if (audioOk && !hp && !audio.isPaused())
                audio.togglePause();

            // Caso 6: tapa cerrada + se conectan auriculares (estaba pausado)
            // Solo reanudar si la opcion "resumeOnHeadphone" esta activa.
            // NOTA: con la Opcion 1 (sleep real) esto solo se detecta mientras la
            // consola siga despierta (o sea, mientras haya auriculares). Si dormimos
            // por no tener auriculares, conectarlos no despierta hasta abrir la tapa.
            if (audioOk && hp && !topStatus.headphone && audio.isPaused() && resumeOnHeadphone)
                audio.togglePause();

            topStatus.headphone = hp;

            // --- Opcion 2: bajar el clock (268MHz) con la tapa cerrada ---
            // El decodificado MP3 va sobrado a velocidad estandar; no tiene sentido
            // gastar el modo 804MHz/L2 de New 3DS con las pantallas apagadas.
            setSpeedup(false);

            // --- Opcion 1: dormir de verdad si nada suena y sin auriculares ---
            // Sin auriculares la musica esta pausada: no hay razon para mantener la
            // consola encendida girando el bucle. Permitir el sleep real de hardware
            // ahorra muchisima mas bateria (standby de dias vs. horas).
            bool playingNow = audioOk && audio.hasTrack() && !audio.isPaused();
            if (!playingNow && !hp) {
                setSleepAllowed(true);            // la consola se suspende sola via APT
                g_metaJob.audioPlaying.store(false);
                framesPerIter = 6;                // 100ms ≈ 6 frames
                svcSleepThread(100 * 1000000LL);  // cede mientras APT procesa el sleep
                continue;
            }
            // Hay audio sonando (con auriculares): NO permitir sleep, cortaria la musica.
            setSleepAllowed(false);

            // Avance de pista + gapless (umbral amplio: bucle a 5Hz)
            advanceTrackAndPreload(5.0);
            g_metaJob.audioPlaying.store(audioOk && audio.hasTrack() && !audio.isPaused());
            // No refrescar caratulas con la pantalla apagada: nadie las ve y el
            // decode gasta CPU + SD. Se vuelven a cargar al abrir la tapa (la rama
            // de tapa abierta llama a refreshCover y detecta el cambio de pista).
            pollDurations(); pollMeta();
            framesPerIter = 12;                   // 200ms ≈ 12 frames
            svcSleepThread(200 * 1000000LL);
            continue;
        }

        // ---- Tapa recien abierta: despertar la pantalla ----
        // El timeout de inactividad arranca de cero al abrir.
        if (prevLidClosed) {
            prevLidClosed = false;
            screenWake();
            idleFrames = 0;
        }

        // ---- Pantalla apagada por inactividad (tapa abierta) ----
        // Mismo regimen de ahorro que la tapa cerrada: sin render, clock bajo,
        // hilos de SD aparcados. Cualquier boton o toque (salvo L/R, que son
        // controles "a ciegas" de pista) despierta y se consume como input.
        if (scrPower == ScrPower::Off) {
            u32 wakeKeys = (kDown | kHeld) & ~(u32)(KEY_L | KEY_R);
            if (wakeKeys) {
                screenWake();
                idleFrames  = 0;
                wakeRelease = true;   // ignorar input hasta que se suelte
                g_metaJob.paused.store(false);
                g_durJob.paused.store(false);
                continue;   // el input que despierta no ejecuta acciones de UI
            }
            setSpeedup(false);
            g_metaJob.paused.store(true);
            g_durJob.paused.store(true);

            updateHeadphoneCases();
            // Avance de pista + gapless (umbral amplio: bucle a 10Hz)
            advanceTrackAndPreload(5.0);
            g_metaJob.audioPlaying.store(audioOk && audio.hasTrack() && !audio.isPaused());
            pollDurations(); pollMeta();
            framesPerIter = 6;                    // 100ms ≈ 6 frames
            svcSleepThread(100 * 1000000LL);
            continue;
        }

        // ---- Pantalla inferior apagada ("Solo inferior" / "Tenue + inferior") ----
        // La superior sigue encendida (normal o atenuada) y renderizando.
        // Cualquier boton o toque (salvo L/R) reenciende/restaura y se
        // consume, porque la UI tactil esta invisible.
        if (scrPower == ScrPower::BotOff || scrPower == ScrPower::DimBotOff) {
            u32 wakeKeys = (kDown | kHeld) & ~(u32)(KEY_L | KEY_R);
            if (wakeKeys) {
                screenWake();
                idleFrames  = 0;
                wakeRelease = true;   // ignorar input hasta que se suelte
                continue;
            }
        }

        // ---- Tras despertar: esperar a que se suelte el boton/toque ----
        // Si no, el toque que desperto la pantalla ejecutaria una accion de
        // UI en los frames siguientes (tap fantasma sobre lo que hubiera).
        // L/R se excluyen (igual que en el wake): mantener L para saltar
        // pistas no debe congelar la UI recien despertada.
        if (wakeRelease) {
            if (((kDown | kHeld) & ~(u32)(KEY_L | KEY_R)) == 0) {
                wakeRelease = false;
            } else {
                gspWaitForVBlank();
                continue;
            }
        }

        // ---- Tapa abierta: restaurar clock alto y bloquear el sleep ----
        // Tras volver de un sleep real (o en uso normal) recuperar el modo rapido
        // (si el usuario lo tiene activado) y evitar que la consola se duerma
        // reproduciendo.
        setSpeedup(speedupEnabled);
        setSleepAllowed(false);

        // Reactivar los hilos de metadatos/duraciones aparcados con la tapa cerrada.
        // Continuan desde donde se quedaron (queue y nextIndex se conservan), asi
        // que los datos no cacheados se rellenan al volver a abrir.
        g_metaJob.paused.store(false);
        g_durJob.paused.store(false);

        // ---- Timeout de pantalla: contar inactividad ----
        // Cualquier boton mantenido o toque cuenta como actividad. Al agotar
        // el tiempo se atenua (Dim) o se apaga (Off) segun el ajuste.
        if (screenTimeoutSec > 0) {
            if ((kDown | kHeld) != 0) {
                if (scrPower == ScrPower::Dim) screenWake();
                idleFrames = 0;
            } else if (scrPower == ScrPower::On &&
                       ++idleFrames >= screenTimeoutSec * 60) {
                screenIdle();
                idleFrames = 0;
            }
        } else if (scrPower != ScrPower::On) {
            screenWake();   // el usuario acaba de poner "Nunca"
        }

        // ---- Tapa abierta: sondeo de auriculares cada 30 frames ----
        if (++hpTimer >= 30) {
            hpTimer = 0;
            updateHeadphoneCases();
        }

        // ---- Gapless: precargar siguiente cuando quedan ~3s ----
        if (audioOk && haveMusic && audio.hasTrack() && !audio.isPaused()) {
            double dur = audio.durationSeconds(), pos = audio.positionSeconds();
            if (dur > 0.0 && (dur - pos) < 3.0 && !nextPreloaded) {
                const Track* nxt = pl.peekNext();
                if (nxt) audio.setNext(nxt->path);
                nextPreloaded = true;
            } else if (dur <= 0.0 || (dur - pos) >= 3.0) {
                nextPreloaded = false;
            }
        }

        // ---- Gapless: engine cambio de pista automaticamente ----
        if (audioOk && audio.trackSwitched()) {
            audio.clearTrackSwitched();
            const Track* t = pl.next();
            if (t) { refreshCover(); startDurationScan(); }
            nextPreloaded = false;
        }

        // ---- ReplayGain + historial: al detectar cambio de pista ----
        if (audioOk) {
            const Track* cur = pl.current();
            std::string curPath = cur ? cur->path : "";
            if (curPath != lastGainPath) {
                audio.setGain(cur ? cur->replayGainDb : 0.f);
                if (cur) logHistory(cur->title, cur->artist, cur->path);
                lastGainPath = curPath;
                // Una encolada menos pendiente al cambiar de pista (la cola
                // vive dentro del orden de pl; esto solo apila las nuevas).
                if (queuedPending > 0) queuedPending--;
                // Guardar sesion al cambiar de cancion: cubre el apagado abrupto
                // (sin pasar por START). No se guarda durante la restauracion
                // (seek/pausa pendiente) para no sobrescribir pos_secs con 0.
                if (savePlaybackPos && cur && playingPlIdx >= 0 &&
                    playingPlIdx < (int)catalog.size() &&
                    pendingSeekSecs <= 1.f && !pendingPauseOnLoad) {
                    const PlaylistEntry* ppe = catalog.at((size_t)playingPlIdx);
                    if (ppe) saveSession(ppe->isFavorites ? "__favorites__" : ppe->folder);
                }
            }
        }

        // ---- Audio: pista termino ----
        if (audioOk && audio.finished()) {
            audio.clearFinished();
            const Track* t = pl.next();
            if (t) { audio.play(t->path); refreshCover(); }
        }

        g_metaJob.audioPlaying.store(audioOk && audio.hasTrack() && !audio.isPaused());
        refreshCover();
        pollDurations();
        pollMeta();

        // ---- Restaurar sesion: pausar y hacer seek una vez cargado el track ----
        // Se espera a que el decoder abra (hasTrack + duracion conocida).
        if ((pendingPauseOnLoad || pendingSeekSecs > 1.f) &&
            audioOk && audio.hasTrack() && audio.durationSeconds() > 0.0) {
            if (pendingSeekSecs > 1.f) {
                audio.seekTo((double)pendingSeekSecs);
                pendingSeekSecs = 0.f;
            }
            if (pendingPauseOnLoad) {
                if (!audio.isPaused()) audio.togglePause();
                pendingPauseOnLoad = false;
            }
        }

        // ---- Auto-guardar cache al terminar el escaneo de fondo ----
        // Persistir cuando ambas colas se vacian evita perder los metadatos si
        // la consola se apaga sin salir limpiamente.
        {
            bool durIdle, metaIdle;
            LightLock_Lock(&g_durJob.lock);
            durIdle = (g_durJob.nextIndex >= g_durJob.queue.size());
            LightLock_Unlock(&g_durJob.lock);
            LightLock_Lock(&g_metaJob.lock);
            metaIdle = (g_metaJob.nextIndex >= g_metaJob.queue.size());
            LightLock_Unlock(&g_metaJob.lock);

            if (!durIdle || !metaIdle) {
                scanPending = true;          // hay trabajo en curso
                // Guardado incremental cada N resultados: si la app se cierra
                // a mitad del escaneo de una playlist grande, lo ya escaneado
                // queda persistido y la proxima sesion retoma donde iba (antes
                // se perdia todo y el escaneo lento se repetia en cada arranque).
                if (metaAppliedSinceSave >= 30) {
                    pl.saveMetaCache();
                    viewPl.saveMetaCache();
                    metaAppliedSinceSave = 0;
                }
            } else if (scanPending) {
                // El escaneo acaba de completarse: persistir y no repetir.
                pl.saveMetaCache();
                viewPl.saveMetaCache();
                scanPending = false;
                metaAppliedSinceSave = 0;
            }
        }

        // ---- Estado de audio para UI ----
        bool  playing  = audioOk && !audio.isPaused() && audio.hasTrack();
        float trackPos = audioOk ? (float)audio.positionSeconds() : 0.f;
        float trackLen = audioOk ? (float)audio.durationSeconds() : 0.f;
        if (trackLen <= 0.f) trackLen = 1.f;

        // Duracion en tiempo real (motor de audio la conoce antes que el scanner)
        if (audioOk && haveMusic && pl.current() && (int)audio.durationSeconds() > 0)
            pl.setDurationForPath(pl.current()->path, (int)audio.durationSeconds());

        // ---- Liked cache ----
        if (songLikedCacheDirty) rebuildLikedCache();

        // ---- Actualizacion periodica de bateria y hora ----
        if (++battTimer >= 180) {
            battTimer = 0;
            MCUHWC_GetBatteryLevel(&topStatus.battLevel);
            u8 charging = 0;
            PTMU_GetBatteryChargeState(&charging);
            topStatus.battCharging = (charging != 0);
        }
        if (++timeTimer >= 60) {
            timeTimer = 0;
            time_t now = time(nullptr);
            struct tm* lt = localtime(&now);
            if (lt) {
                snprintf(topStatus.timeStr, sizeof(topStatus.timeStr),
                         "%02d:%02d", lt->tm_hour, lt->tm_min);
                snprintf(topStatus.dateStr, sizeof(topStatus.dateStr),
                         "%02d/%02d", lt->tm_mday & 0xFF, (lt->tm_mon+1) & 0xFF);
            }
        }

        // (El visualizador se actualiza en la seccion de DIBUJO: solo hace
        // falta en los frames que de verdad se dibujan.)

        // ---- Touch: lectura con tolerancia a microcortes ----
        touchPosition touch; hidTouchRead(&touch);
        bool touchRaw = (touch.px != 0 || touch.py != 0) && (kHeld & KEY_TOUCH);
        bool touchActive;
        if (touchRaw) { touchReleaseGrace=0; touchActive=true; }
        else { if (++touchReleaseGrace>=3) touchActive=false; else touchActive=touchActivePrev; }
        bool tJustPressed  =  touchActive && !touchActivePrev;
        bool tJustReleased = !touchActive &&  touchActivePrev;
        touchActivePrev = touchActive;

        // ---- Editor de tema (modal sobre toda la app) ----
        if (inThemeEditor) {
            bool saved = false;
            bool stillIn = teUpdate(teState, kDown, kHeld, saved);
            if (!stillIn) {
                inThemeEditor = false;
                if (saved) reloadTheme();
            }
            C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
            u32 bgT = teState.params.size() > 0
                      ? teState.params[0].colorVal.abgr()
                      : theme.getColor("color.bg_top", Color(20,20,28)).abgr();
            u32 bgB = teState.params.size() > 1
                      ? teState.params[1].colorVal.abgr()
                      : theme.getColor("color.bg_bottom", Color(26,26,38)).abgr();
            C2D_TargetClear(top, bgT); C2D_SceneBegin(top); teDrawTop(textBuf, teState);
            C2D_TargetClear(bot, bgB); C2D_SceneBegin(bot); teDrawBot(textBuf, teState);
            C3D_FrameEnd(0);
            continue;
        }

        // ---- Cambio de pestana: D-pad ←/→ o toque en tab bar ----
        // Con el menu contextual de cancion abierto, el input es del modal.
        bool songMenuModal = (activeTab == TAB_PLAYLISTS && tabPlaylists.menuOpen != 0);
        if (!(kHeld & KEY_Y) && !songMenuModal) {
            if (kDown & KEY_DLEFT  && activeTab > 0) activeTab--;
            if (kDown & KEY_DRIGHT && activeTab < 2) activeTab++;
        }
        if (tJustPressed && !songMenuModal && (int)touch.py < (int)TABBAR_H) {
            int tTab = (int)touch.px / (int)TABBAR_W;
            if (tTab >= 0 && tTab <= 2) activeTab = tTab;
        }

        // SELECT: abrir editor de tema rapidamente
        if ((kDown & KEY_SELECT) && !songMenuModal) {
            teInit(teState, theme);
            inThemeEditor = true;
        }

        // (Los colores del tema se construyen en la seccion de DIBUJO: ~25
        // busquedas por clave de texto que solo consume el codigo de dibujo.)

        // ---- Update de la pestana activa ----
        if (activeTab == TAB_PLAYER) {
            TabPlayerResult res = uiTabPlayerUpdate(
                tabPlayer, kDown, touch, tJustPressed, tJustReleased, touchActive);

            if (res.togglePause && audioOk) audio.togglePause();
            if (res.stop && audioOk) {
                audio.stop();
                haveMusic   = false;
                coverForPath = "";
                currentCover.free();
                queuedPending = 0;
            }
            if (res.prevTrack && haveMusic) {
                const Track* t = pl.prev();
                if (t && audioOk) audio.play(t->path);
                refreshCover(); nextPreloaded = false;
            }
            if (res.nextTrack && haveMusic) {
                const Track* t = pl.next();
                if (t && audioOk) audio.play(t->path);
                refreshCover(); nextPreloaded = false;
            }
            if (res.toggleShuffle) {
                shuffle = !shuffle;
                pl.setShuffle(shuffle);
                viewPl.setShuffle(shuffle);
                songLikedCacheDirty = true;
                queuedPending = 0;            // el nuevo orden invalida la cola
                tabPlaylists.sortMode = 0;    // shuffle sustituye al orden [AZ]
            }
            if (res.cycleRepeat) {
                auto r = pl.repeat();
                r = (r==Playlist::Repeat::Off) ? Playlist::Repeat::All :
                    (r==Playlist::Repeat::All) ? Playlist::Repeat::One :
                                                  Playlist::Repeat::Off;
                pl.setRepeat(r);
                viewPl.setRepeat(r);
            }
            if (res.toggleLike && haveMusic && pl.current()) {
                std::string key = FavoritesDB::pathToKey(pl.current()->path);
                bool nowLiked = favDB.toggle(key);
                catalog.setFavoritesCount(favDB.count());
                songLikedCacheDirty = true;
                toast.set(nowLiked ? "Agregado a Favoritos" : "Quitado de Favoritos", false);
            }
            if (res.seekDone && audioOk)
                audio.seekTo((double)(res.seekFrac * trackLen));
            if (res.toggleLyrics) {
                lyricsMode = !lyricsMode;
            }
            if (res.cycleSleepTimer) {
                // Ciclar: 0 → 15 → 30 → 45 → 60 → 0 minutos
                static const int kOpts[] = {0, 15, 30, 45, 60};
                static const int kN = (int)(sizeof(kOpts)/sizeof(kOpts[0]));
                int idx = 0;
                for (int i = 0; i < kN; ++i) if (kOpts[i] == sleepMins) { idx = (i+1) % kN; break; }
                sleepMins   = kOpts[idx];
                sleepFrames = sleepMins * 60 * 60;   // min * seg * fps
                if (sleepMins > 0)
                    toast.set(std::string("Apagado en ") + std::to_string(sleepMins) + " min", false);
                else
                    toast.set("Temporizador apagado", false);
            }
        }

        else if (activeTab == TAB_PLAYLISTS) {
            // Calcula la fila de la cancion actual en viewPl para resaltado
            int curSongRow = -1;
            if (haveMusic && pl.current()) {
                const std::string& cp = pl.current()->path;
                for (int i = 0; i < (int)viewPl.size(); ++i) {
                    const Track* vt = viewPl.trackAtOrder((size_t)i);
                    if (vt && vt->path == cp) { curSongRow = i; break; }
                }
            }

            TabPlaylistsResult res = uiTabPlaylistsUpdate(
                tabPlaylists, kDown, kHeld, touch, tJustPressed, tJustReleased, touchActive,
                (int)viewPl.size(), catalog, curSongRow);

            if (res.openCatalogEntry && res.catalogIdx >= 0) {
                openPlaylist((size_t)res.catalogIdx);
                tabPlaylists.songScrollF = 0.f;
                tabPlaylists.songCursor  = 0;
                tabPlaylists.subView     = 0;
                tabPlaylists.sortMode    = 0;   // la lista nueva llega sin ordenar
                tabPlaylists.menuOpen    = 0;
                // Descartar la busqueda: sus indices apuntaban al playlist anterior
                tabPlaylists.searchOpen = false;
                tabPlaylists.searchResults.clear();
                tabPlaylists.searchQuery.clear();
            }
            if (res.playSong) {
                playFromView(res.songOrderIdx);
            }
            if (res.queueSong && res.queueSongIdx >= 0) {
                queueSongNext(res.queueSongIdx);
            }
            if (res.cycleSort) {
                tabPlaylists.sortMode = (tabPlaylists.sortMode + 1) % 4;
                applySort(tabPlaylists.sortMode);
            }
            if (res.deleteSong && res.fileOpSongIdx >= 0)
                doSongFileOp(res.fileOpSongIdx, -1, 2);
            if (res.copySong && res.fileOpSongIdx >= 0)
                doSongFileOp(res.fileOpSongIdx, res.fileOpDestIdx, 0);
            if (res.moveSong && res.fileOpSongIdx >= 0)
                doSongFileOp(res.fileOpSongIdx, res.fileOpDestIdx, 1);
            if (res.jumpToCurrent && haveMusic && pl.current()) {
                // Volver al playlist en reproduccion si se esta viendo otro
                if (activePlIdx != playingPlIdx && playingPlIdx >= 0) {
                    const PlaylistEntry* pe = catalog.at((size_t)playingPlIdx);
                    if (pe) {
                        viewPl.saveMetaCache();
                        haveView    = loadPE(pe, viewPl);
                        activePlIdx = playingPlIdx;
                        viewPl.setRepeat(pl.repeat());
                        songLikedCacheDirty = true;
                        startViewMetaScan();
                        startViewDurationScan();
                    }
                }
                // Centrar en la cancion actual
                const std::string& cp = pl.current()->path;
                int cur = 0;
                for (size_t si = 0; si < viewPl.size(); ++si) {
                    const Track* vt = viewPl.trackAtOrder(si);
                    if (vt && vt->path == cp) { cur = (int)si; break; }
                }
                int mx = (int)viewPl.size() - 8; if (mx < 0) mx = 0;
                tabPlaylists.songScrollF = clampf((float)(cur - 4), 0.f, (float)mx);
                tabPlaylists.songCursor  = cur;
                tabPlaylists.subView     = 0;
            }
            if (res.renamePlaylist && res.renamePlIdx >= 0) {
                const PlaylistEntry* pe = catalog.at((size_t)res.renamePlIdx);
                if (pe && !pe->isFavorites && !pe->isM3U) {
                    SwkbdState swkbd;
                    swkbdInit(&swkbd, SWKBD_TYPE_NORMAL, 2, 32);
                    swkbdSetHintText(&swkbd, pe->folder.c_str());
                    swkbdSetValidation(&swkbd, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
                    char nameBuf[33] = {};
                    SwkbdButton btn = swkbdInputText(&swkbd, nameBuf, sizeof(nameBuf));
                    if (btn == SWKBD_BUTTON_RIGHT && nameBuf[0]) {
                        std::string base = "sdmc:/3ds/MonPlayer3ds/playlists/";
                        std::string oldPath = base + pe->folder;
                        std::string newPath = base + nameBuf;
                        ::rename(oldPath.c_str(), newPath.c_str());
                        std::string newName = nameBuf;
                        catalog.scan(); catalog.setFavoritesCount(favDB.count());
                        // Actualizar indices tras el rescan
                        activePlIdx = playingPlIdx = -1;
                        for (int i = 0; i < (int)catalog.size(); ++i) {
                            const PlaylistEntry* e = catalog.at((size_t)i);
                            if (e && !e->isFavorites && e->folder == newName) {
                                activePlIdx = i; break;
                            }
                        }
                        songLikedCacheDirty = true;
                        toast.set("Playlist renombrado", false);
                    }
                }
            }
            if (res.toggleLikeSong && res.likeSongIdx >= 0) {
                const Track* t = viewPl.trackAtOrder((size_t)res.likeSongIdx);
                if (t) {
                    std::string key = FavoritesDB::pathToKey(t->path);
                    bool nowLiked = favDB.toggle(key);
                    catalog.setFavoritesCount(favDB.count());
                    songLikedCacheDirty = true;
                    toast.set(nowLiked ? "Agregado a Favoritos" : "Quitado de Favoritos", false);
                }
            }
            if (res.openSearch) {
                // Teclado del sistema para buscar
                if (viewPl.size() > 0) {
                    SwkbdState swkbd;
                    swkbdInit(&swkbd, SWKBD_TYPE_NORMAL, 2, 64);
                    swkbdSetHintText(&swkbd, "Buscar en playlist...");
                    swkbdSetValidation(&swkbd, SWKBD_ANYTHING, 0, 0);
                    char srchBuf[65] = {};
                    SwkbdButton btn = swkbdInputText(&swkbd, srchBuf, sizeof(srchBuf));
                    if (btn == SWKBD_BUTTON_RIGHT && srchBuf[0] != '\0') {
                        tabPlaylists.searchQuery = srchBuf;
                        tabPlaylists.searchResults.clear();
                        tabPlaylists.searchScrollF = 0.f;
                        tabPlaylists.searchCursor  = 0;
                        std::string qLow = srchBuf;
                        for (auto& c : qLow) c = (char)tolower((unsigned char)c);
                        for (size_t si = 0; si < viewPl.size(); ++si) {
                            const Track* t = viewPl.trackAtOrder(si);
                            if (!t) continue;
                            auto has = [&](const std::string& s) {
                                std::string sL = s;
                                for (auto& c : sL) c = (char)tolower((unsigned char)c);
                                return sL.find(qLow) != std::string::npos;
                            };
                            // Buscar tambien en el nombre de archivo: cubre el
                            // modo "Nombre de archivo" y pistas cuyos metadatos
                            // aun no se han escaneado (title/artist vacios).
                            size_t sl  = t->path.rfind('/');
                            std::string fn = (sl != std::string::npos)
                                             ? t->path.substr(sl + 1) : t->path;
                            if (has(t->title) || has(t->artist) || has(t->album) || has(fn))
                                tabPlaylists.searchResults.push_back((int)si);
                        }
                        tabPlaylists.searchOpen = true;
                    }
                }
            }
        }

        else if (activeTab == TAB_SETTINGS) {
            AppSettings curSettings{ showFilename, resumeOnHeadphone, savePlaybackPos,
                                     audio.eqPreset(),
                                     screenTimeoutSec, screenOffMode, wifiOff, speedupEnabled,
                                     renderFps, pixelCover };

            TabSettingsResult res = uiTabSettingsUpdate(
                tabSettings, curSettings, kDown, touch,
                tJustPressed, tJustReleased, touchActive);

            if (res.settingsChanged) {
                bool wifiWasOff   = wifiOff;
                showFilename      = res.newSettings.showFilename;
                resumeOnHeadphone = res.newSettings.resumeOnHeadphone;
                savePlaybackPos   = res.newSettings.savePlaybackPos;
                screenTimeoutSec  = res.newSettings.screenTimeoutSec;
                screenOffMode     = res.newSettings.screenOffMode;
                wifiOff           = res.newSettings.wifiOff;
                speedupEnabled    = res.newSettings.speedupEnabled;
                renderFps         = res.newSettings.renderFps;
                int pixelWas      = pixelCover;
                pixelCover        = res.newSettings.pixelCover;
                // Aplicar el cambio de WiFi al momento (el de speedup lo aplica
                // setSpeedup(speedupEnabled) en la siguiente vuelta del bucle).
                if (wifiOff != wifiWasOff) setWifiEnabled(!wifiOff);
                // Caratula pixelada: avisar al hilo y re-decodificar la
                // caratula actual con el nuevo modo, para verlo al instante.
                if (pixelCover != pixelWas) {
                    g_coverJob.pixelSize.store(pixelCover);
                    coverForPath.clear();
                    refreshCover();
                }
                // Reescribir theme.cfg preservando las lineas NO-settings
                // (colores/layout, que gestiona el editor) y actualizando las
                // settings. Evita los duplicados que generaba el append.
                static const char* kCfg = "sdmc:/3ds/MonPlayer3ds/themes/default/theme.cfg";
                std::vector<std::string> keep;
                FILE* fr = fopen(kCfg, "r");
                if (fr) {
                    char line[256];
                    while (fgets(line, sizeof(line), fr)) {
                        if (strncmp(line, "settings.", 9) == 0) continue;
                        size_t n = strlen(line);
                        while (n>0 && (line[n-1]=='\n'||line[n-1]=='\r')) line[--n]='\0';
                        keep.push_back(line);
                    }
                    fclose(fr);
                }
                FILE* fw = fopen(kCfg, "w");
                if (fw) {
                    for (auto& l : keep) fprintf(fw, "%s\n", l.c_str());
                    fprintf(fw, "settings.show_filename = %d\n",       showFilename ? 1 : 0);
                    fprintf(fw, "settings.resume_on_headphone = %d\n", resumeOnHeadphone ? 1 : 0);
                    fprintf(fw, "settings.save_playback_pos = %d\n",   savePlaybackPos ? 1 : 0);
                    fprintf(fw, "settings.screen_timeout = %d\n",      screenTimeoutSec);
                    fprintf(fw, "settings.screen_off_mode = %d\n",     screenOffMode);
                    fprintf(fw, "settings.wifi_off = %d\n",            wifiOff ? 1 : 0);
                    fprintf(fw, "settings.speedup = %d\n",             speedupEnabled ? 1 : 0);
                    fprintf(fw, "settings.fps = %d\n",                 renderFps);
                    fprintf(fw, "settings.pixel_cover = %d\n",         pixelCover);
                    fclose(fw);
                }
            }
            if (res.cycleEq && audioOk) {
                audio.cycleEqPreset();
                toast.set(std::string("EQ: ") + AudioEngine::eqPresetName(audio.eqPreset()), false);
            }
            if (res.openThemeEditor) {
                teInit(teState, theme);
                inThemeEditor = true;
            }
        }

        if (toast.timer > 0) toast.timer--;


        // ================================================================
        // DIBUJO — a settings.fps (15/20/30/60): solo se dibuja 1 de cada
        // "renderDiv" vueltas. La logica e input de arriba siguen corriendo
        // a 60Hz, asi que el scroll y los botones responden igual; la GPU
        // trabaja menos cuanto mas bajo el fps.
        // ================================================================
        int renderDiv = (renderFps >= 60) ? 1
                      : (renderFps >= 30) ? 2
                      : (renderFps >= 20) ? 3 : 4;
        renderPhase = (renderPhase + 1) % renderDiv;
        if (renderPhase != 0) {
            gspWaitForVBlank();   // mantener el ritmo de 60Hz sin dibujar
            continue;
        }

        // ---- Visualizador (solo en frames dibujados) ----
        // dtR compensa los frames saltados para que la animacion vaya a la
        // misma velocidad con cualquier fps; el factor de suavizado tambien.
        {
            const float dtR    = DT * (float)renderDiv;
            const float smooth = clampf(0.16f * (float)renderDiv, 0.f, 1.f);
            clock += dtR;
            for (int i = 0; i < TopVisualizer::N; ++i) {
                vis.phase[i] += dtR * (1.8f + i * 0.25f);
                float lvl    = playing ? audio.level() : 0.f;
                float target = lvl * (0.55f + 0.45f * (0.5f + 0.5f * sinf(vis.phase[i])));
                vis.val[i]  += (target - vis.val[i]) * smooth;
            }
        }

        // ---- Construir colores del tema para cada modulo ----
        // Busquedas por clave de texto: solo en frames dibujados, que es
        // donde se consumen.
        Color cBgTop  = theme.getColor("color.bg_top",    Color(20,20,28));
        Color cBgBot  = theme.getColor("color.bg_bottom", Color(26,26,38));
        Color cText   = theme.getColor("color.text",      Color(237,237,239));
        Color cDim    = theme.getColor("color.text_dim",  Color(122,122,142));
        Color cAccent = theme.getColor("color.accent",    Color(90,200,170));
        Color cBar    = theme.getColor("color.progress",  Color(90,200,170));
        u32 cPanel    = theme.getColor("color.panel",     Color(17,17,32)).abgr();
        u32 cSep      = theme.getColor("color.separator", Color(37,37,58)).abgr();
        u32 cRowHl    = theme.getColor("color.row_active",Color(45,45,60)).abgr();
        u32 cBtn      = theme.getColor("color.button",    Color(32,32,54)).abgr();

        TopColors topColors{ cBgTop.abgr(), cPanel, cSep,
                             cText.abgr(), cAccent.abgr(), cDim.abgr(), cBar.abgr() };

        // Layout de la caratula (editable desde el editor de tema).
        TopLayout topLayout;
        topLayout.coverSize       = theme.getFloat("layout.cover_size",    180.f);
        topLayout.coverRadius     = theme.getFloat("layout.cover_radius",    8.f);
        topLayout.coverPad        = theme.getFloat("layout.cover_border",    4.f);
        topLayout.coverOutline    = theme.getFloat("layout.cover_outline",  1.5f);
        topLayout.coverFillCol    = theme.getColor("color.cover_fill",    Color(0,0,0)).abgr();
        topLayout.coverOutlineCol = theme.getColor("color.cover_outline", Color(77,73,73)).abgr();

        // Colores de boton derivados del tema:
        //  - inactivo: relleno color.button, borde color.separator
        //  - activo:   relleno = acento oscurecido, borde = acento
        Color cAccDark((uint8_t)(cAccent.r/4), (uint8_t)(cAccent.g/4),
                       (uint8_t)(cAccent.b/4), 255);
        PlayerColors playerColors{
            cBgBot.abgr(), cPanel, cSep,
            cText.abgr(), cDim.abgr(), cAccent.abgr(),
            cBar.abgr(), cSep,
            cBtn,            // btnFill   (inactivo)
            cSep,            // btnBorder (inactivo)
            cAccDark.abgr(), // btnOnFill (activo)
            cAccent.abgr()   // btnOnBorder (activo)
        };

        PlaylistsColors plColors{
            cBgBot.abgr(), cPanel, cSep,
            cText.abgr(), cDim.abgr(), cAccent.abgr(), cRowHl
        };

        SettingsColors setColors{
            cBgBot.abgr(), cPanel, cSep,
            cText.abgr(), cDim.abgr(), cAccent.abgr(), cRowHl
        };

        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        pollCover();   // seguro hacerlo aqui: GPU ya termino el frame anterior

        // ---- Pantalla superior ----
        C2D_TargetClear(top, theme.getColor("color.bg_top", Color(20,20,28)).abgr());
        C2D_SceneBegin(top);

        bool liked = haveMusic && pl.current() &&
                     favDB.isLiked(FavoritesDB::pathToKey(pl.current()->path));

        {
            // Si la cancion no tiene caratula embebida, usar el default_cover.png.
            const LoadedImage& coverToShow =
                currentCover.ok ? currentCover : defaultCoverImg;
            const Track* curT = haveMusic ? pl.current() : nullptr;

            // Vista de letras: activa, con cancion sonando. Sin cancion se
            // vuelve a la vista normal (que muestra su propio placeholder).
            if (lyricsMode && curT && audioOk && audio.hasTrack()) {
                // (Re)cargar el .lrc si cambio la cancion. forPath se queda
                // apuntando a la cancion aunque no haya .lrc: no se reintenta.
                if (lyrics.forPath != curT->path)
                    lyrics.loadForSong(curT->path);

                const char* pv = nullptr;
                const char* cu = nullptr;
                const char* nx = nullptr;
                if (lyrics.ok) {
                    int li = lyrics.indexAt(audio.positionSeconds());
                    if (li >= 0)
                        cu = lyrics.lines[(size_t)li].text.c_str();
                    if (li - 1 >= 0)
                        pv = lyrics.lines[(size_t)(li - 1)].text.c_str();
                    if (li + 1 < (int)lyrics.lines.size())
                        nx = lyrics.lines[(size_t)(li + 1)].text.c_str();
                    // Antes de la primera linea: mostrarla como "siguiente".
                    if (li < 0 && !lyrics.lines.empty())
                        nx = lyrics.lines[0].text.c_str();
                }
                uiTopDrawLyrics(textBuf, topStatus, topColors,
                                coverToShow, curT,
                                trackPos, trackLen, showFilename,
                                pv, cu, nx, !lyrics.ok);
            } else {
                uiTopDraw(textBuf, topStatus, topColors, topLayout,
                          coverToShow,
                          curT,
                          trackPos, trackLen,
                          vis,
                          showFilename, liked,
                          clock);
            }
        }

        // ---- Pantalla inferior ----
        // Con el backlight inferior apagado ("Solo inferior" o "Tenue +
        // inferior") no se dibuja nada en ella: nadie la ve y la GPU
        // trabaja la mitad.
        if (scrPower != ScrPower::BotOff && scrPower != ScrPower::DimBotOff) {
        C2D_TargetClear(bot, theme.getColor("color.bg_bottom", Color(26,26,38)).abgr());
        C2D_SceneBegin(bot);

        // Contenido de la pestana activa (se dibuja primero)
        if (activeTab == TAB_PLAYER) {
            const char* plName = "";
            if (playingPlIdx >= 0) {
                const PlaylistEntry* pe = catalog.at((size_t)playingPlIdx);
                if (pe) plName = pe->isFavorites ? "Favoritos" : pe->folder.c_str();
            }
            int posIdx = haveMusic ? (int)pl.currentOrderIndex() + 1 : 0;
            int total  = haveMusic ? (int)pl.size() : 0;
            int rpt    = (pl.repeat() == Playlist::Repeat::Off) ? 0 :
                         (pl.repeat() == Playlist::Repeat::All) ? 1 : 2;
            int sleepRemain = (sleepFrames > 0) ? (sleepFrames + 3599) / 3600 : 0;

            uiTabPlayerDraw(textBuf, tabPlayer, playerColors,
                            plName, posIdx, total,
                            playing, shuffle, rpt,
                            trackPos, trackLen, liked, sleepRemain,
                            lyricsMode);
        }
        else if (activeTab == TAB_PLAYLISTS) {
            std::string curSongPath = (haveMusic && pl.current()) ? pl.current()->path : "";
            uiTabPlaylistsDraw(textBuf, tabPlaylists, plColors,
                               viewPl, catalog,
                               curSongPath, activePlIdx,
                               songLikedCache, showFilename, clock);
        }
        else if (activeTab == TAB_SETTINGS) {
            AppSettings curSettings{ showFilename, resumeOnHeadphone, savePlaybackPos,
                                     audio.eqPreset(),
                                     screenTimeoutSec, screenOffMode, wifiOff, speedupEnabled,
                                     renderFps, pixelCover };
            uiTabSettingsDraw(textBuf, tabSettings, setColors,
                              curSettings, audio.eqPreset());
        }

        // Tab bar DESPUES del contenido para que siempre quede por encima
        // (evita que items del scroll de Ajustes se sobrepongan al header).
        drawTabBar(textBuf, activeTab,
                   cBgBot.abgr(), cPanel, cSep,
                   cText.abgr(), cAccent.abgr());


        // Toast sobre la pantalla inferior
        drawToast(textBuf, toast);
        }   // fin del if de pantalla inferior encendida

        C3D_FrameEnd(0);

    }

    // -----------------------------------------------------------------------
    // Limpieza
    // -----------------------------------------------------------------------
    // Guardar la sesion con la posicion ACTUAL al salir (para "guardar posicion").
    if (haveMusic && playingPlIdx >= 0 && playingPlIdx < (int)catalog.size()) {
        const PlaylistEntry* pe = catalog.at((size_t)playingPlIdx);
        if (pe) saveSession(pe->isFavorites ? "__favorites__" : pe->folder);
    }

    pl.saveMetaCache();
    viewPl.saveMetaCache();
    historyFlush();   // persistir las entradas de historial pendientes

    g_coverJob.running.store(false);
    g_durJob.running.store(false);
    g_metaJob.running.store(false);
    if (coverThread)   { threadJoin(coverThread,   U64_MAX); threadFree(coverThread); }
    if (durationThread){ threadJoin(durationThread,U64_MAX); threadFree(durationThread); }
    if (metaThread)    { threadJoin(metaThread,    U64_MAX); threadFree(metaThread); }

    currentCover.free();
    defaultCoverImg.free();
    catalog.clear();
    audio.exit();
    mpg123_exit();
    dspExit();
    screenWake();   // restaurar brillo/retroiluminacion si se sale atenuado
    gspLcdExit();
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
