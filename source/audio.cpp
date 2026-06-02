#include "audio.h"
#include <3ds.h>
#include <cstring>
#include <cmath>
#include <vector>
#include <sys/stat.h>
#include <mpg123.h>

// ------------------------------------------------------------------
// Detalle de implementacion. Mantiene los tipos de libctru/mpg123 fuera
// del header para que el resto del proyecto no dependa de ellos.
//
// Patron de streaming (igual a 3ds-examples/audio): se mantienen
// kWaveBufs ndspWaveBuf en cola. El hilo busca uno con estado
// NDSP_WBUF_DONE, lo rellena con PCM decodificado y lo re-encola con
// ndspChnWaveBufAdd. Cuando el decoder se agota, marca finished_.
// ------------------------------------------------------------------

// Redefinimos localmente los parametros de buffering con el mismo valor
// que el header (no exponemos tipos de libctru en audio.h).
static constexpr int   IMPL_WAVEBUFS  = 3;
static constexpr size_t IMPL_SAMPLES  = 16 * 1024;

struct Impl {
    ndspWaveBuf waveBufs[IMPL_WAVEBUFS];
    int16_t*    audioBuffer = nullptr;   // linearAlloc, estereo PCM16
    mpg123_handle* mh = nullptr;
    bool decoderOpen = false;
};

// Helpers de acceso al Impl guardado en impl_.
static Impl* I(void* p){ return reinterpret_cast<Impl*>(p); }

AudioEngine::~AudioEngine() { exit(); }

bool AudioEngine::init() {
    LightLock_Init(&lock_);

    if (ndspInit() != 0) return false;   // requiere dsp firm dumpeado

    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspChnSetInterp(kChannel, NDSP_INTERP_POLYPHASE);
    ndspChnSetRate(kChannel, 44100.0f);
    ndspChnSetFormat(kChannel, NDSP_FORMAT_STEREO_PCM16);
    float mix[12]; memset(mix, 0, sizeof(mix));
    mix[0] = mix[1] = 1.0f;
    ndspChnSetMix(kChannel, mix);

    // mpg123 se inicializa globalmente en main() antes de usar audio o
    // metadatos. Aqui no se vuelve a llamar mpg123_init().

    Impl* impl = new Impl();
    // Buffer lineal grande: IMPL_WAVEBUFS * IMPL_SAMPLES * estereo.
    size_t totalSamples = IMPL_SAMPLES * IMPL_WAVEBUFS * 2; // *2 canales
    impl->audioBuffer = (int16_t*)linearAlloc(totalSamples * sizeof(int16_t));
    if (!impl->audioBuffer) { delete impl; ndspExit(); return false; }

    memset(impl->waveBufs, 0, sizeof(impl->waveBufs));
    int16_t* p = impl->audioBuffer;
    for (int i = 0; i < IMPL_WAVEBUFS; ++i) {
        impl->waveBufs[i].data_vaddr = p;
        impl->waveBufs[i].status     = NDSP_WBUF_DONE; // libre para rellenar
        p += IMPL_SAMPLES * 2;
    }
    impl_ = impl;

    running_.store(true);
    // Prioridad ligeramente mayor que el hilo principal para no cortar audio.
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    thread_ = threadCreate(&AudioEngine::threadMain, this,
                           32 * 1024, prio - 1, -1, false);
    if (!thread_) { running_.store(false); return false; }
    return true;
}

void AudioEngine::exit() {
    if (!running_.exchange(false)) {
        // ya cerrado; aun asi liberar ndsp si quedo algo
    }
    if (thread_) { threadJoin(thread_, U64_MAX); threadFree(thread_); thread_ = nullptr; }

    if (impl_) {
        Impl* impl = I(impl_);
        if (impl->mh) { mpg123_close(impl->mh); mpg123_delete(impl->mh); }
        if (impl->audioBuffer) linearFree(impl->audioBuffer);
        delete impl;
        impl_ = nullptr;
        // mpg123_exit() lo llama main() al final.
    }
    ndspExit();
}

bool AudioEngine::play(const std::string& path) {
    LightLock_Lock(&lock_);
    pendingPath_ = path;
    changeRequested_.store(true);
    LightLock_Unlock(&lock_);
    return true;   // el resultado real se sabe en el hilo; UI puede sondear hasTrack_
}

void AudioEngine::stop() {
    stopRequested_.store(true);
}

void AudioEngine::seekTo(double seconds) {
    if (seconds < 0) seconds = 0;
    seekTarget_.store(seconds);
    seekRequested_.store(true);
}

void AudioEngine::togglePause() {
    bool p = !paused_.load();
    paused_.store(p);
    if (impl_) { if (p) ndspChnSetPaused(kChannel, true);
                 else    ndspChnSetPaused(kChannel, false); }
}

double AudioEngine::positionSeconds() const {
    int sr = sampleRate_.load();
    if (sr <= 0) return 0.0;
    return (double)samplesPlayed_.load() / (double)sr;
}

void AudioEngine::threadMain(void* arg) {
    static_cast<AudioEngine*>(arg)->run();
}

// Abre un archivo nuevo en mpg123 dentro del hilo.
static bool openTrack(Impl* impl, const std::string& path,
                      int& outRate, int& outChannels, double& outDuration) {
    if (impl->decoderOpen) { mpg123_close(impl->mh); impl->decoderOpen = false; }
    if (!impl->mh) {
        int err = 0;
        impl->mh = mpg123_new(nullptr, &err);
        if (!impl->mh) return false;
    }
    // Seek DIFUSO (fuzzy): permite saltar usando la tabla TOC de la cabecera
    // Xing (o estimando offsets) SIN escanear el archivo. El seek pasa a ser
    // casi instantaneo, a cambio de una precision de +-1 segundo, que para
    // moverse dentro de una cancion es perfectamente aceptable. Sin esto,
    // cada mpg123_seek tiene que recorrer el archivo y es lento en la SD.
    mpg123_param(impl->mh, MPG123_ADD_FLAGS, MPG123_FUZZY, 0.0);

    if (mpg123_open(impl->mh, path.c_str()) != MPG123_OK) return false;

    // NO escaneamos (mpg123_scan recorre todo el archivo y es lentisimo en
    // la SD de una 3DS Old). En su lugar estimamos la duracion a partir del
    // tamano del archivo y el bitrate, que es instantaneo. La cancion
    // arranca de inmediato.

    long rate = 44100; int ch = 2, enc = 0;
    if (mpg123_getformat(impl->mh, &rate, &ch, &enc) != MPG123_OK) {
        mpg123_close(impl->mh); return false;
    }
    // Forzar salida a PCM16 estereo para encajar con NDSP.
    mpg123_format_none(impl->mh);
    mpg123_format(impl->mh, rate, MPG123_STEREO, MPG123_ENC_SIGNED_16);

    // Duracion: mpg123_length lee la cabecera Xing/Info/Lame (que esta en
    // los primeros KB del archivo y se parsea al abrir). Para VBR con esa
    // cabecera, da la duracion EXACTA sin escanear. Solo si no existe la
    // cabecera, caemos a la estimacion por tamano/bitrate. Ambas vias son
    // practicamente instantaneas (leen pocos KB).
    outDuration = 0.0;
    off_t lenSamples = mpg123_length(impl->mh);
    if (lenSamples > 0) {
        outDuration = (double)lenSamples / (double)rate;   // via Xing/Info
    } else {
        // Sin cabecera VBR: estimar por tamano y bitrate de la 1a frame.
        struct mpg123_frameinfo fi;
        if (mpg123_info(impl->mh, &fi) == MPG123_OK && fi.bitrate > 0) {
            struct stat st;
            if (stat(path.c_str(), &st) == 0 && st.st_size > 0) {
                double bytesPerSec = (double)fi.bitrate * 1000.0 / 8.0;
                if (bytesPerSec > 0)
                    outDuration = (double)st.st_size / bytesPerSec;
            }
        }
    }

    outRate = (int)rate; outChannels = 2;
    impl->decoderOpen = true;
    return true;
}

void AudioEngine::run() {
    Impl* impl = I(impl_);

    while (running_.load()) {
        // --- Cambio de pista solicitado ---
        if (changeRequested_.exchange(false)) {
            LightLock_Lock(&lock_);
            std::string path = pendingPath_;
            LightLock_Unlock(&lock_);

            ndspChnWaveBufClear(kChannel);
            int sr = 44100, ch = 2;
            double dur = 0.0;
            if (openTrack(impl, path, sr, ch, dur)) {
                sampleRate_.store(sr);
                channels_.store(ch);
                ndspChnSetRate(kChannel, (float)sr);
                samplesPlayed_.store(0);
                finished_.store(false);
                paused_.store(false);
                ndspChnSetPaused(kChannel, false);

                // Duracion estimada (tamano/bitrate), calculada al abrir.
                duration_.store(dur);
                hasTrack_.store(true);
                for (int i = 0; i < IMPL_WAVEBUFS; ++i)
                    impl->waveBufs[i].status = NDSP_WBUF_DONE;
            } else {
                hasTrack_.store(false);
            }
        }

        if (stopRequested_.exchange(false)) {
            ndspChnWaveBufClear(kChannel);
            if (impl->decoderOpen) { mpg123_close(impl->mh); impl->decoderOpen = false; }
            hasTrack_.store(false);
            finished_.store(false);
        }

        // --- Seek solicitado (arrastre de la barra de progreso) ---
        if (seekRequested_.exchange(false) && impl->decoderOpen) {
            int sr = sampleRate_.load();
            off_t targetSample = (off_t)(seekTarget_.load() * sr);
            off_t newPos = mpg123_seek(impl->mh, targetSample, SEEK_SET);
            if (newPos >= 0) {
                ndspChnWaveBufClear(kChannel);   // descarta lo ya encolado
                samplesPlayed_.store((unsigned long long)newPos);
                finished_.store(false);
                for (int i = 0; i < IMPL_WAVEBUFS; ++i)
                    impl->waveBufs[i].status = NDSP_WBUF_DONE;
            }
        }

        if (!hasTrack_.load() || paused_.load()) {
            svcSleepThread(10 * 1000000LL); // 10 ms
            continue;
        }

        // --- Rellenar buffers libres ---
        bool didWork = false;
        for (int i = 0; i < IMPL_WAVEBUFS; ++i) {
            if (impl->waveBufs[i].status != NDSP_WBUF_DONE) continue;

            int16_t* dst = (int16_t*)impl->waveBufs[i].data_vaddr;
            size_t wantBytes = IMPL_SAMPLES * 2 * sizeof(int16_t); // estereo
            size_t doneBytes = 0;
            int rc = mpg123_read(impl->mh, (unsigned char*)dst, wantBytes, &doneBytes);

            if (doneBytes > 0) {
                size_t frames = doneBytes / (2 * sizeof(int16_t)); // por canal
                // Nivel RMS para las barras de ritmo (muestreo barato).
                double acc = 0; size_t n = frames * 2;
                for (size_t s = 0; s < n; s += 16) {
                    double v = dst[s] / 32768.0; acc += v * v;
                }
                size_t cnt = (n + 15) / 16;
                level_.store(cnt ? (float)sqrt(acc / cnt) : 0.0f);

                DSP_FlushDataCache(dst, doneBytes);
                impl->waveBufs[i].nsamples = (u32)frames;
                ndspChnWaveBufAdd(kChannel, &impl->waveBufs[i]);
                samplesPlayed_.fetch_add(frames);
                didWork = true;
            }

            if (rc == MPG123_DONE || (doneBytes == 0 && rc != MPG123_OK)) {
                // Fin del archivo: cuando NDSP termine de reproducir lo
                // encolado, marcamos finished_ para que la UI avance.
                finished_.store(true);
            }
        }

        // Si termino y ya no queda nada sonando, limpiar.
        if (finished_.load()) {
            bool anyPlaying = false;
            for (int i = 0; i < IMPL_WAVEBUFS; ++i)
                if (impl->waveBufs[i].status != NDSP_WBUF_DONE) anyPlaying = true;
            if (!anyPlaying) {
                level_.store(0.0f);
                hasTrack_.store(false);
            }
        }

        svcSleepThread((didWork ? 2 : 8) * 1000000LL);
    }
}
