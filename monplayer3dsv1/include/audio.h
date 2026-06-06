#pragma once
#include <string>
#include <atomic>
#include <mutex>
#include <3ds.h>

// Motor de audio para 3DS basado en NDSP (DSP de Nintendo) con triple
// wave buffer y un hilo dedicado que rellena los buffers a medida que
// se consumen. Soporta: MP3, OGG Vorbis, Opus, FLAC, WAV.
//
// Uso tipico:
//   AudioEngine audio;
//   audio.init();
//   audio.play("sdmc:/.../cancion.mp3");
//   ... en el loop: leer audio.positionSeconds(), audio.finished() ...
//   audio.togglePause();
//   audio.stop();
//   audio.exit();
//
// La UI NO debe bloquearse: toda la decodificacion ocurre en el hilo.

class AudioEngine {
public:
    AudioEngine() = default;
    ~AudioEngine();

    bool init();          // inicializa ndsp + arranca el hilo de audio
    void exit();          // detiene el hilo y libera ndsp

    // Carga y empieza a reproducir un archivo. Reemplaza lo que sonaba.
    // Devuelve false si no se pudo abrir/decodificar.
    bool play(const std::string& path);

    void stop();          // detiene y libera el decoder actual
    void togglePause();
    bool isPaused() const { return paused_.load(); }

    // Salta a una posicion en segundos (la UI la usa al arrastrar la barra).
    // Se procesa en el hilo de audio para no tocar mpg123 de forma concurrente.
    void seekTo(double seconds);

    // Pre-carga la siguiente pista para transicion gapless.
    // Llamar cuando queden ~3s de la pista actual.
    void setNext(const std::string& path);

    // True cuando el engine hizo un cambio de pista gapless (sin pasar por finished_).
    // El hilo principal debe llamar pl.next() y refrescar la UI.
    bool trackSwitched() const { return trackSwitched_.load(); }
    void clearTrackSwitched() { trackSwitched_.store(false); }

    // True cuando la cancion termino sola (para que la UI haga next()).
    bool finished() const { return finished_.load(); }
    void clearFinished() { finished_.store(false); }

    // Bitrate en kbps del track actual (0 si desconocido o no es MP3).
    int bitrateKbps() const { return bitrateKbps_.load(); }

    // Aplica ganancia ReplayGain en dB al canal NDSP (0 = sin ajuste).
    void setGain(float dB);

    // Ecualizador 5 bandas (60/250/1k/4k/12kHz).
    // Presets: 0=Plano 1=Bajos 2=Agudos 3=V-Shape 4=Clasico 5=Pop
    static constexpr int kEqPresets = 6;
    static const char*   eqPresetName(int p);
    void cycleEqPreset();
    int  eqPreset() const { return eqPresetIdx_.load(); }

    // Posicion y duracion en segundos (aprox, segun samples reproducidos).
    double positionSeconds() const;
    double durationSeconds() const { return duration_.load(); }

    // Nivel de salida 0..1 (RMS reciente) para alimentar las barras de
    // ritmo de la UI sin tener que hacer FFT.
    float level() const { return level_.load(); }

    bool hasTrack() const { return hasTrack_.load(); }

private:
    // --- parametros NDSP ---
    static constexpr int   kChannel    = 0;
    static constexpr int   kWaveBufs   = 3;             // buffers en cola
    static constexpr size_t kSamplesBuf = 16 * 1024;    // samples por buffer

    // Estado compartido con el hilo.
    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> finished_{false};
    std::atomic<bool> hasTrack_{false};
    std::atomic<bool> trackSwitched_{false};
    std::atomic<double> duration_{0.0};
    std::atomic<unsigned long long> samplesPlayed_{0};
    std::atomic<int> sampleRate_{44100};
    std::atomic<int> channels_{2};
    std::atomic<float> level_{0.0f};
    std::atomic<int>  bitrateKbps_{0};
    std::atomic<int>  eqPresetIdx_{0};   // 0=Plano (sin filtros)

    Thread thread_ = nullptr;
    LightLock lock_;            // protege el cambio de pista
    std::string pendingPath_;   // pista a cargar (si la hay)
    std::string nextPath_;      // siguiente pista para gapless (bajo lock_)
    std::atomic<bool> changeRequested_{false};
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> seekRequested_{false};
    std::atomic<double> seekTarget_{0.0};

    // Buffers NDSP (definidos en el .cpp para no exponer libctru aqui).
    void* impl_ = nullptr;

    static void threadMain(void* arg);
    void run();                 // bucle del hilo
};
