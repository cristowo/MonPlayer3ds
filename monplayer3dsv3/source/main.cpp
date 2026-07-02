// MonPlayer3DS v3 — Spotify Connect nativo, version minima.
//
// La 3DS es un altavoz Spotify Connect puro: todo se controla desde el
// movil (play/pausa/pista/volumen/dispositivo). La consola solo muestra
// estado en la consola de texto. Sin UI grafica, sin caratulas, sin
// botones: es la arquitectura de la primera version que sono estable.

#include "ctru_compat.h"
#include <arpa/inet.h>
#include <malloc.h>
#include <pthread.h>
#include <sys/stat.h>
#include <atomic>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>

#include <BellLogger.h>
#include <CSpotContext.h>
#include <LoginBlob.h>
#include <SpircHandler.h>

#include "file_logger.h"
#include "spotify_player.h"
#include "zeroconf.h"

static constexpr u32 kSocBufSize = 0x100000;  // 1 MiB, alineado a 0x1000
static const char* kCredsPath = "sdmc:/3ds/MonPlayer3ds/spotify_credentials.json";

// std::thread usa el stack por defecto de devkitARM (pequeno). El hilo de
// sesion ejecuta TLS y los callbacks de Mercury: necesita stack de verdad.
static void runDetachedBigStack(std::function<void()> fn) {
    auto* f = new std::function<void()>(std::move(fn));
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 128 * 1024);
    pthread_create(&t, &a, [](void* p) -> void* {
        auto* fp = (std::function<void()>*)p;
        (*fp)();
        delete fp;
        return nullptr;
    }, f);
    pthread_detach(t);
    pthread_attr_destroy(&a);
}

// ---------------------------------------------------------------------------
// Botones tactiles en la pantalla inferior (consola de texto, cero GPU).
// Layout en celdas de 8x8 px (consola inferior: 40x30 celdas, 320x240 px).
// ---------------------------------------------------------------------------
struct TouchZone { int x1, y1, x2, y2; };
static const TouchZone kZonePrev  = {  8,  32,  88,  80 };
static const TouchZone kZonePlay  = { 120,  32, 200,  80 };
static const TouchZone kZoneNext  = { 232,  32, 312,  80 };
static const TouchZone kZoneShuf  = {  8, 128, 152, 168 };
static const TouchZone kZoneRep   = { 168, 128, 312, 168 };

static bool inZone(const TouchZone& z, const touchPosition& t) {
    return t.px >= z.x1 && t.px <= z.x2 && t.py >= z.y1 && t.py <= z.y2;
}

static void drawButtons(PrintConsole* bot, PrintConsole* top,
                        bool paused, bool shuf, bool rep, bool active) {
    // El mutex del logger evita que un log de otro hilo caiga en la
    // consola inferior mientras esta seleccionada.
    std::scoped_lock lk(loggerMutex());
    consoleSelect(bot);
    printf("\x1b[2J");

    printf("\x1b[2;13H%s", active ? "* CONTROLES *" : "(esperando)");

    // Transporte: filas 5-10, cajas de 10 celdas
    printf("\x1b[5;2H+---------+ +---------+ +---------+");
    for (int r = 6; r <= 9; r++)
        printf("\x1b[%d;2H|         | |         | |         |", r);
    printf("\x1b[10;2H+---------+ +---------+ +---------+");
    printf("\x1b[7;6H|<<");
    printf("\x1b[7;18H%s", paused ? "|>" : "||");
    printf("\x1b[7;31H>>|");

    // Shuffle / Repeat: filas 17-21
    printf("\x1b[17;2H+-----------------+ +-----------------+");
    for (int r = 18; r <= 20; r++)
        printf("\x1b[%d;2H|                 | |                 |", r);
    printf("\x1b[21;2H+-----------------+ +-----------------+");
    printf("\x1b[19;5HSHUFFLE: %s", shuf ? "ON " : "off");
    printf("\x1b[19;25HREPEAT: %s", rep ? "ON " : "off");

    printf("\x1b[28;3HSTART: salir");
    consoleSelect(top);
}

static std::string readFileAll(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return "";
    std::string out;
    char buf[512];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
    fclose(f);
    return out;
}

static void writeFileAll(const char* path, const std::string& data) {
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/MonPlayer3ds", 0777);
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fwrite(data.data(), 1, data.size(), f);
    fclose(f);
}

int main() {
    gfxInitDefault();
    PrintConsole topC, botC;
    consoleInit(GFX_TOP, &topC);
    consoleInit(GFX_BOTTOM, &botC);
    consoleSelect(&topC);
    printf("MonPlayer3DS v3 (minimo)\n\n");
    drawButtons(&botC, &topC, false, false, false, false);

    // Imprescindible: CSPOT_LOG deref el logger global sin comprobar null.
    // Tambien copia el log a sdmc:/monplayer3ds3_log.txt.
    installFileLogger();

    u32* socBuf = (u32*)memalign(0x1000, kSocBufSize);
    if (!socBuf || R_FAILED(socInit(socBuf, kSocBufSize))) {
        printf("FALLO socInit (WiFi activado?)\n");
        goto sleepExit;
    }
    psInit();

    {
        struct in_addr ip = {.s_addr = (in_addr_t)gethostid()};
        printf("IP: %s\n", inet_ntoa(ip));

        auto blob = std::make_shared<cspot::LoginBlob>("MonPlayer 3DS");
        std::atomic<bool> authed{false};
        std::atomic<bool> fromDisk{false};
        ZeroconfServer zc;

        // Zeroconf siempre activo: re-emparejar desde el movil cuando sea.
        if (!zc.start(blob.get(), [&] { fromDisk = false; authed = true; })) {
            printf("FALLO al iniciar zeroconf\n");
            goto netExit;
        }

        {
            std::string saved = readFileAll(kCredsPath);
            if (!saved.empty()) {
                printf("Credenciales guardadas encontradas.\n");
                blob->loadJson(saved);
                fromDisk = true;
                authed = true;
            } else {
                printf("Elige 'MonPlayer 3DS' en la app de Spotify\n(misma WiFi, cuenta Premium). Esperando...\n");
            }
        }

        std::unique_ptr<SpotifyPlayer> player;
        std::atomic<bool> sessionUp{false};

        // Estado mostrado en los botones (para redibujar solo al cambiar)
        bool bPaused = false, bShuf = false, bRep = false, bActive = false;
        int skipCooldown = 0;  // frames; protege la cola de skips en rafaga

        while (aptMainLoop()) {
            hidScanInput();
            u32 down = hidKeysDown();
            if (down & KEY_START) break;
            if (skipCooldown > 0) skipCooldown--;

            // Touch en la pantalla inferior
            if (player && (down & KEY_TOUCH)) {
                touchPosition t;
                hidTouchRead(&t);
                if (inZone(kZonePlay, t)) {
                    player->pauseToggle();
                } else if (inZone(kZoneNext, t) && skipCooldown == 0) {
                    player->next();
                    skipCooldown = 30;
                } else if (inZone(kZonePrev, t) && skipCooldown == 0) {
                    player->prev();
                    skipCooldown = 30;
                } else if (inZone(kZoneShuf, t)) {
                    player->toggleShuffle();
                } else if (inZone(kZoneRep, t)) {
                    player->toggleRepeat();
                }
            }

            // Redibuja los botones solo si cambio el estado
            if (player) {
                bool p = player->paused(), s = player->shuffleOn(),
                     r = player->repeatOn(), a = player->active.load();
                if (p != bPaused || s != bShuf || r != bRep || a != bActive) {
                    bPaused = p; bShuf = s; bRep = r; bActive = a;
                    drawButtons(&botC, &topC, p, s, r, a);
                }
            }

            if (authed.exchange(false) && !sessionUp) {
                sessionUp = true;
                printf("Conectando como %s...\n", blob->getUserName().c_str());

                runDetachedBigStack([&] {
                    bool usedDisk = fromDisk.load();
                    try {
                        auto ctx = cspot::Context::createFromBlob(blob);
                        ctx->session->connectWithRandomAp();
                        ctx->config.authData = ctx->session->authenticate(blob);
                        if (ctx->config.authData.empty())
                            throw std::runtime_error("autenticacion rechazada");

                        writeFileAll(kCredsPath, ctx->getCredentialsJson());
                        printf("Sesion OK. Controla todo desde el movil:\ndale play y elige 'MonPlayer 3DS'\nen el menu de dispositivos.\n\n");

                        auto handler = std::make_shared<cspot::SpircHandler>(ctx);
                        ctx->session->startTask();
                        player = std::make_unique<SpotifyPlayer>(handler);

                        while (sessionUp)
                            ctx->session->handlePacket();
                    } catch (const std::exception& e) {
                        printf("ERROR de sesion: %s\n", e.what());
                        if (usedDisk) {
                            remove(kCredsPath);
                            printf("Credenciales borradas. Re-empareja desde\nla app de Spotify del movil.\n");
                        }
                        sessionUp = false;
                    }
                });
            }

            if (player && player->trackChanged.exchange(false)) {
                auto m = player->meta();
                // Diagnostico: heap usado y libre (fuga => "usado" sube
                // sin parar con cada cambio de pista)
                struct mallinfo mi = mallinfo();
                printf("> %s - %s\n", m.artist.c_str(), m.name.c_str());
                bell::bellGlobalLogger->info(
                    "main", 0, "3ds", "heap usado %u KB, libre %u KB",
                    (unsigned)mi.uordblks / 1024, (unsigned)mi.fordblks / 1024);
            }

            gfxFlushBuffers();
            gfxSwapBuffers();
            gspWaitForVBlank();
        }

        sessionUp = false;
        player.reset();
        zc.stop();
    }

netExit:
    psExit();
    socExit();
    free(socBuf);

sleepExit:
    gfxExit();
    return 0;
}
