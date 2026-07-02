// MonPlayer3DS v3 — paso 3: reproduccion Spotify Connect completa.
//
// Flujo: zeroconf (el movil nos pasa credenciales) -> Session::authenticate
// -> SpircHandler -> TrackPlayer decodifica Vorbis -> SpotifyPlayer lo
// vuelca a NDSP. La 3DS suena; el movil actua de mando.

#include "ctru_compat.h"
#include <arpa/inet.h>
#include <malloc.h>
#include <atomic>
#include <cstdio>
#include <memory>
#include <thread>

#include <BellLogger.h>
#include <CSpotContext.h>
#include <LoginBlob.h>
#include <SpircHandler.h>

#include "file_logger.h"
#include "spotify_player.h"
#include "zeroconf.h"

static constexpr u32 kSocBufSize = 0x100000;  // 1 MiB, alineado a 0x1000

int main() {
    gfxInitDefault();
    consoleInit(GFX_TOP, nullptr);
    printf("MonPlayer3DS v3 - Spotify Connect (paso 3)\n\n");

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
        ZeroconfServer zc;

        if (!zc.start(blob.get(), [&] { authed = true; })) {
            printf("FALLO al iniciar zeroconf\n");
            goto netExit;
        }
        printf("mDNS multicast: %s\n", zc.multicastOk ? "OK" : "plan B (anuncios)");
        printf("\nElige 'MonPlayer 3DS' en la app de Spotify\n(misma WiFi, cuenta Premium).\n\nEsperando...\n");

        std::unique_ptr<SpotifyPlayer> player;
        std::thread session;
        std::atomic<bool> sessionUp{false};

        while (aptMainLoop()) {
            hidScanInput();
            if (hidKeysDown() & KEY_START) break;

            if (authed.exchange(false) && !sessionUp) {
                sessionUp = true;
                printf("\nCredenciales de %s\nConectando a Spotify...\n",
                       blob->getUserName().c_str());

                session = std::thread([&] {
                    try {
                        auto ctx = cspot::Context::createFromBlob(blob);
                        ctx->session->connectWithRandomAp();
                        ctx->config.authData = ctx->session->authenticate(blob);
                        if (ctx->config.authData.empty()) {
                            printf("FALLO de autenticacion\n");
                            sessionUp = false;
                            return;
                        }
                        printf("Sesion OK. Dale play en el movil.\n");

                        auto handler = std::make_shared<cspot::SpircHandler>(ctx);
                        ctx->session->startTask();
                        player = std::make_unique<SpotifyPlayer>(handler);

                        while (sessionUp)
                            ctx->session->handlePacket();
                    } catch (const std::exception& e) {
                        printf("ERROR de sesion: %s\n", e.what());
                        sessionUp = false;
                    }
                });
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
        if (session.joinable()) session.detach();  // handlePacket puede estar bloqueado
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
