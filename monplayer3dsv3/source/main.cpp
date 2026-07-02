// MonPlayer3DS v3 — Spotify Connect nativo.
//
// Flujo: credenciales guardadas en SD (o zeroconf si no hay/caducaron) ->
// Session::authenticate -> SpircHandler -> TrackPlayer decodifica Vorbis ->
// SpotifyPlayer lo vuelca a NDSP. La 3DS suena; el movil actua de mando.

#include "ctru_compat.h"
#include <arpa/inet.h>
#include <malloc.h>
#include <sys/stat.h>
#include <atomic>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>

#include <CSpotContext.h>
#include <LoginBlob.h>
#include <SpircHandler.h>

#include "file_logger.h"
#include "spotify_player.h"
#include "zeroconf.h"

static constexpr u32 kSocBufSize = 0x100000;  // 1 MiB, alineado a 0x1000
static const char* kCredsPath = "sdmc:/3ds/MonPlayer3ds/spotify_credentials.json";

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
    consoleInit(GFX_TOP, nullptr);
    printf("MonPlayer3DS v3 - Spotify Connect\n\n");

    // Imprescindible: CSPOT_LOG hace bellGlobalLogger->... sin comprobar
    // null. Sin esto, el primer log de Session crashea el hilo de sesion.
    // Ademas duplica todo a sdmc:/monplayer3ds3_log.txt (la consola pierde
    // lineas con el scroll).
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
        // true si esta tanda de credenciales viene de la SD (si fallan se
        // borra el archivo y se vuelve al zeroconf, sin bucle infinito)
        std::atomic<bool> fromDisk{false};
        ZeroconfServer zc;

        // El zeroconf corre siempre: permite re-emparejar desde el movil en
        // cualquier momento, haya o no credenciales guardadas.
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
                printf("mDNS multicast: %s\n",
                       zc.multicastOk ? "OK" : "plan B (anuncios)");
                printf("\nElige 'MonPlayer 3DS' en la app de Spotify\n(misma WiFi, cuenta Premium).\n\nEsperando...\n");
            }
        }

        std::unique_ptr<SpotifyPlayer> player;
        std::atomic<bool> sessionUp{false};
        // Auto-takeover: al conectar, si hay musica sonando en otro
        // dispositivo, traerla a la consola sin tocar el movil.
        std::atomic<int> autoTakeoverTicks{0};  // frames restantes (60/s)

        while (aptMainLoop()) {
            hidScanInput();
            if (hidKeysDown() & KEY_START) break;

            // A = robar la reproduccion manualmente en cualquier momento
            if (player && !player->active &&
                ((hidKeysDown() & KEY_A) ||
                 (autoTakeoverTicks > 0 && autoTakeoverTicks % 60 == 0))) {
                if (player->takeover()) {
                    printf("Reproduccion traida a la consola.\n");
                    autoTakeoverTicks = 0;
                }
            }
            if (autoTakeoverTicks > 0) autoTakeoverTicks--;
            if (player && player->active) autoTakeoverTicks = 0;

            if (authed.exchange(false) && !sessionUp) {
                sessionUp = true;
                printf("\nConectando como %s...\n", blob->getUserName().c_str());

                // Hilo suelto (detach): puede haber varios intentos por
                // sesion (creds caducadas -> re-emparejar via zeroconf).
                std::thread([&] {
                    bool usedDisk = fromDisk.load();
                    try {
                        auto ctx = cspot::Context::createFromBlob(blob);
                        ctx->session->connectWithRandomAp();
                        ctx->config.authData = ctx->session->authenticate(blob);
                        if (ctx->config.authData.empty())
                            throw std::runtime_error("autenticacion rechazada");

                        // Login OK: guardar credenciales reutilizables
                        writeFileAll(kCredsPath, ctx->getCredentialsJson());
                        printf("Sesion OK.\nSi ya suena musica en el movil, se\ntraera sola a la consola (o pulsa A).\nSi no, dale play en el movil y elige\n'MonPlayer 3DS' en dispositivos.\n");

                        auto handler = std::make_shared<cspot::SpircHandler>(ctx);
                        ctx->session->startTask();
                        player = std::make_unique<SpotifyPlayer>(handler);
                        // ~10s intentando traer la musica que ya suene en
                        // otro dispositivo (1 intento/s desde el hilo UI)
                        autoTakeoverTicks = 10 * 60;

                        while (sessionUp)
                            ctx->session->handlePacket();
                    } catch (const std::exception& e) {
                        printf("ERROR de sesion: %s\n", e.what());
                        if (usedDisk) {
                            // Credenciales de SD invalidas: fuera, y a
                            // esperar re-emparejamiento por zeroconf.
                            remove(kCredsPath);
                            printf("Credenciales borradas. Re-empareja desde\nla app de Spotify del movil.\n");
                        }
                        // el player viejo (si lo hay) queda mudo; el
                        // siguiente login lo reemplaza — no lo tocamos desde
                        // este hilo para no correr contra el hilo principal
                        sessionUp = false;
                    }
                }).detach();
            }

            if (player && player->trackChanged.exchange(false))
                printf("\n> %s - %s\n", player->trackArtist.c_str(),
                       player->trackName.c_str());

            gfxFlushBuffers();
            gfxSwapBuffers();
            gspWaitForVBlank();
        }

        // salida: parar sesion y player antes de tirar los servicios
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
