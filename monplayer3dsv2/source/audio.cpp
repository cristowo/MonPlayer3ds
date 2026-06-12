#include "audio.h"
#include "metadata.h"
#include <3ds.h>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <algorithm>
#include <sys/stat.h>
#include <unistd.h>
#include <cctype>
#include <mpg123.h>

// Decoders opcionales: se incluyen solo si las librerias estan instaladas.
// Instalar con: dkp-pacman -S 3ds-libvorbisidec 3ds-opusfile 3ds-flac
#if __has_include(<tremor/ivorbisfile.h>)
#  define HAVE_VORBIS 1
#  include <tremor/ivorbisfile.h>
#endif
#if __has_include(<opusfile.h>)
#  define HAVE_OPUS 1
#  include <opusfile.h>
#endif
#if __has_include(<FLAC/stream_decoder.h>)
#  define HAVE_FLAC 1
#  include <FLAC/stream_decoder.h>
#endif

// ------------------------------------------------------------------
// Motor de audio multi-formato para 3DS (NDSP + hilo dedicado).
// Siempre disponibles: MP3 (mpg123), WAV (PCM nativo).
// Opcionales segun librerias instaladas: OGG Vorbis, Opus, FLAC.
// ------------------------------------------------------------------

static constexpr int    IMPL_WAVEBUFS = 3;
static constexpr size_t IMPL_SAMPLES  = 8 * 1024;  // ~91ms por buffer a 44.1kHz

#ifdef HAVE_FLAC
static constexpr size_t kFlacRingCap  = 65536; // int16_t samples (128 KB)
#endif

enum class FmtType { None, Mp3, Ogg, Opus, Flac, Wav };

// ---- Estado FLAC (solo si disponible) -----------------------------
#ifdef HAVE_FLAC
struct FlacState {
    FLAC__StreamDecoder* dec = nullptr;
    FILE* f = nullptr;
    int16_t* ring = nullptr;
    size_t cap = 0, wpos = 0, rpos = 0, avail = 0;
    int rate = 0, channels = 0;
    double duration = 0.0;
    bool eof = false, error = false;
};
#endif

// ---- Estado WAV (siempre disponible) ------------------------------
struct WavState {
    FILE* f = nullptr;
    uint32_t dataOffset = 0, dataEnd = 0;
    uint32_t pos = 0;
    int rate = 0, channels = 0, bitsPerSample = 0;
    bool pcmFloat = false;
    uint8_t* convBuf = nullptr;
    size_t convBufCap = 0;
};

// ------------------------------------------------------------------
// Ecualizador: filtros biquad peaking — debe ir ANTES de struct Impl
// ------------------------------------------------------------------
struct Biquad {
    float b0=1,b1=0,b2=0,a1=0,a2=0;
    float x1=0,x2=0,y1=0,y2=0;
    float process(float x) noexcept {
        float y = b0*x + b1*x1 + b2*x2 - a1*y1 - a2*y2;
        x2=x1; x1=x; y2=y1; y1=y; return y;
    }
    void setFlat()  { b0=1;b1=b2=a1=a2=0;x1=x2=y1=y2=0; }
    void setPeaking(float freq, float fs, float dBGain, float Q=1.4f) {
        if (fabsf(dBGain) < 0.1f) { setFlat(); return; }
        float A  = powf(10.f, dBGain/40.f);
        float w0 = 2.f*3.14159265f*freq/fs;
        float al = sinf(w0)/(2.f*Q);
        float cw = cosf(w0);
        float a0 = 1.f + al/A;
        b0=(1.f+al*A)/a0; b1=(-2.f*cw)/a0; b2=(1.f-al*A)/a0;
        a1=(-2.f*cw)/a0;  a2=(1.f-al/A)/a0;
        x1=x2=y1=y2=0;
    }
};

static constexpr float kEqFreqs[5] = {60.f,250.f,1000.f,4000.f,12000.f};
static const float kPresetGains[6][5] = {
    { 0, 0, 0, 0, 0 },      // 0: Plano
    { 6, 4, 0,-1,-2 },      // 1: Bajos
    {-2, 0, 0, 3, 6 },      // 2: Agudos
    { 5, 3,-2, 3, 5 },      // 3: V-Shape
    { 3, 2, 0, 0, 2 },      // 4: Clasico
    {-1, 3, 6, 3,-1 },      // 5: Pop
};
static const char* kPresetNames[6] = {
    "Plano","Bajos","Agudos","V-Shape","Clasico","Pop"
};

// ---- Impl completo ------------------------------------------------
struct Impl {
    ndspWaveBuf waveBufs[IMPL_WAVEBUFS];
    int16_t*    audioBuffer = nullptr;

    FmtType fmt = FmtType::None;
    bool    decoderOpen = false;
    int     bitrateKbps = 0;
    Biquad  eq[5][2];       // 5 bandas × 2 canales (L/R)
    int     eqPreset = 0;   // preset activo (0=Plano)

    mpg123_handle* mh = nullptr;
    // fd asociado a mh via mpg123_open_fd. mpg123_close() NO lo cierra (solo
    // cierra streams que abrio la propia libreria): hay que hacer close()
    // manual o se fuga 1 descriptor por pista y a los ~16 la app entera se
    // queda sin poder abrir archivos.
    int mp3Fd = -1;   // MP3: reutilizado entre pistas

#ifdef HAVE_VORBIS
    OggVorbis_File* vf = nullptr;
#endif
#ifdef HAVE_OPUS
    OggOpusFile* of = nullptr;
#endif
#ifdef HAVE_FLAC
    FlacState flac;
#endif
    WavState  wav;
};

const char* AudioEngine::eqPresetName(int p) {
    if (p < 0 || p >= kEqPresets) return "?";
    return kPresetNames[p];
}

static Impl* I(void* p) { return reinterpret_cast<Impl*>(p); }

// ------------------------------------------------------------------
// Deteccion de formato por extension (case-insensitive)
// Solo registra formatos cuya libreria esta disponible.
// ------------------------------------------------------------------
static FmtType detectFormat(const std::string& path) {
    auto ends = [&](const char* e) {
        size_t n = strlen(e), m = path.size();
        if (m < n) return false;
        for (size_t i = 0; i < n; ++i)
            if (tolower((unsigned char)path[m-n+i]) != e[i]) return false;
        return true;
    };
    if (ends(".mp3"))  return FmtType::Mp3;
    if (ends(".wav"))  return FmtType::Wav;
#ifdef HAVE_VORBIS
    if (ends(".ogg"))  return FmtType::Ogg;
#endif
#ifdef HAVE_OPUS
    if (ends(".opus")) return FmtType::Opus;
#endif
#ifdef HAVE_FLAC
    if (ends(".flac")) return FmtType::Flac;
#endif
    // Extension desconocida: intentar por magic bytes (max 36 bytes)
    uint8_t hdr[36] = {};
    FILE* mf = pathFopen(path, "rb");
    if (!mf) return FmtType::None;
    size_t mn = fread(hdr, 1, sizeof(hdr), mf);
    fclose(mf);
    if (mn >= 3 && memcmp(hdr, "ID3", 3) == 0) return FmtType::Mp3;
    if (mn >= 2 && hdr[0] == 0xFF && (hdr[1] & 0xE0) == 0xE0) return FmtType::Mp3;
    if (mn >= 4 && memcmp(hdr, "RIFF", 4) == 0) return FmtType::Wav;
#ifdef HAVE_FLAC
    if (mn >= 4 && memcmp(hdr, "fLaC", 4) == 0) return FmtType::Flac;
#endif
#ifdef HAVE_OPUS
    if (mn >= 36 && memcmp(hdr, "OggS", 4) == 0 && memcmp(hdr+28, "OpusHead", 8) == 0)
        return FmtType::Opus;
#endif
#ifdef HAVE_VORBIS
    if (mn >= 4 && memcmp(hdr, "OggS", 4) == 0) return FmtType::Ogg;
#endif
    return FmtType::None;
}

// ------------------------------------------------------------------
// Callbacks FLAC
// ------------------------------------------------------------------
#ifdef HAVE_FLAC
static FLAC__StreamDecoderWriteStatus flacWrite(
    const FLAC__StreamDecoder*, const FLAC__Frame* frame,
    const FLAC__int32* const* buffer, void* client)
{
    FlacState* fs = (FlacState*)client;
    uint32_t n = frame->header.blocksize;
    int ch  = (int)frame->header.channels;
    int bps = (int)frame->header.bits_per_sample;

    for (uint32_t i = 0; i < n; ++i) {
        if (fs->avail + 2 > fs->cap) break;

        FLAC__int32 L = buffer[0][i];
        FLAC__int32 R = (ch >= 2) ? buffer[1][i] : L;
        int16_t pL, pR;

        if (bps == 16) {
            pL = (int16_t)L; pR = (int16_t)R;
        } else if (bps == 24) {
            pL = (int16_t)(L >> 8); pR = (int16_t)(R >> 8);
        } else if (bps == 8) {
            pL = (int16_t)(L << 8); pR = (int16_t)(R << 8);
        } else {
            int sh = bps - 16;
            pL = (int16_t)(sh > 0 ? L >> sh : L << (-sh));
            pR = (int16_t)(sh > 0 ? R >> sh : R << (-sh));
        }

        fs->ring[fs->wpos] = pL; fs->wpos = (fs->wpos + 1) % fs->cap;
        fs->ring[fs->wpos] = pR; fs->wpos = (fs->wpos + 1) % fs->cap;
        fs->avail += 2;
    }
    return FLAC__STREAM_DECODER_WRITE_STATUS_CONTINUE;
}

static void flacMeta(const FLAC__StreamDecoder*,
    const FLAC__StreamMetadata* m, void* client)
{
    if (m->type != FLAC__METADATA_TYPE_STREAMINFO) return;
    FlacState* fs = (FlacState*)client;
    const FLAC__StreamMetadata_StreamInfo& si = m->data.stream_info;
    fs->rate = (int)si.sample_rate;
    fs->channels = (int)si.channels;
    if (si.sample_rate > 0 && si.total_samples > 0)
        fs->duration = (double)si.total_samples / (double)si.sample_rate;
}

static void flacErr(const FLAC__StreamDecoder*,
    FLAC__StreamDecoderErrorStatus, void* client)
{
    ((FlacState*)client)->error = true;
}
#endif // HAVE_FLAC

// ------------------------------------------------------------------
// Conversion WAV crudo -> PCM16 estereo
// ------------------------------------------------------------------
static size_t wavToStereo16(const uint8_t* src, size_t srcBytes,
    int channels, int bps, bool isFloat, int16_t* dst)
{
    int srcFrameBytes = channels * (bps / 8);
    if (srcFrameBytes == 0) return 0;
    size_t frames = srcBytes / (size_t)srcFrameBytes;

    auto toS16 = [&](const uint8_t* p) -> int16_t {
        if (isFloat && bps == 32) {
            float fv; memcpy(&fv, p, 4);
            int32_t v = (int32_t)(fv * 32767.0f);
            return (int16_t)(v < -32768 ? -32768 : (v > 32767 ? 32767 : v));
        }
        switch (bps) {
        case 8:  return (int16_t)(((int)p[0] - 128) << 8);
        case 16: return (int16_t)((uint16_t)(p[0] | (p[1] << 8)));
        case 24: {
            uint32_t u = (uint32_t)p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16);
            return (int16_t)((int32_t)(u & 0x800000 ? u|0xFF000000u : u) >> 8);
        }
        case 32: {
            int32_t s = (int32_t)((uint32_t)p[0]|((uint32_t)p[1]<<8)|
                                   ((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24));
            return (int16_t)(s >> 16);
        }
        default: return 0;
        }
    };

    int srcSampleBytes = bps / 8;
    for (size_t i = 0; i < frames; ++i) {
        const uint8_t* s = src + i * (size_t)srcFrameBytes;
        dst[i*2]   = toS16(s);
        dst[i*2+1] = (channels >= 2) ? toS16(s + srcSampleBytes) : dst[i*2];
    }
    return frames * 2 * sizeof(int16_t);
}

// ------------------------------------------------------------------
// Cierre del decoder activo
// ------------------------------------------------------------------
static void closeDecoder(Impl* impl) {
    if (!impl->decoderOpen) return;
    switch (impl->fmt) {
    case FmtType::Mp3:
        if (impl->mh) mpg123_close(impl->mh);
        if (impl->mp3Fd >= 0) { close(impl->mp3Fd); impl->mp3Fd = -1; }
        break;
#ifdef HAVE_VORBIS
    case FmtType::Ogg:
        if (impl->vf) { ov_clear(impl->vf); delete impl->vf; impl->vf = nullptr; }
        break;
#endif
#ifdef HAVE_OPUS
    case FmtType::Opus:
        if (impl->of) { op_free(impl->of); impl->of = nullptr; }
        break;
#endif
#ifdef HAVE_FLAC
    case FmtType::Flac:
        if (impl->flac.dec) {
            // OJO: finish() cierra el FILE* pasado a init_FILE (libFLAC toma
            // posesion del handle). Cerrarlo aqui de nuevo seria double-fclose.
            FLAC__stream_decoder_finish(impl->flac.dec);
            FLAC__stream_decoder_delete(impl->flac.dec);
            impl->flac.dec = nullptr;
            impl->flac.f   = nullptr;
        }
        if (impl->flac.f) { fclose(impl->flac.f); impl->flac.f = nullptr; }
        delete[] impl->flac.ring; impl->flac.ring = nullptr;
        impl->flac.avail = impl->flac.wpos = impl->flac.rpos = 0;
        impl->flac.eof = impl->flac.error = false;
        break;
#endif
    case FmtType::Wav:
        if (impl->wav.f) { fclose(impl->wav.f); impl->wav.f = nullptr; }
        delete[] impl->wav.convBuf; impl->wav.convBuf = nullptr;
        impl->wav.convBufCap = 0;
        break;
    default: break;
    }
    impl->decoderOpen = false;
}

// ------------------------------------------------------------------
// Apertura de pista
// ------------------------------------------------------------------
static bool openTrack(Impl* impl, const std::string& path,
                      int& outRate, int& outChannels, double& outDuration)
{
    closeDecoder(impl);
    FmtType fmt = detectFormat(path);
    if (fmt == FmtType::None) return false;
    impl->fmt = fmt;
    impl->bitrateKbps = 0;
    outChannels = 2;
    outDuration = 0.0;

    // ---- MP3 (mpg123) ------------------------------------------
    if (fmt == FmtType::Mp3) {
        if (!impl->mh) {
            int err = 0;
            impl->mh = mpg123_new(nullptr, &err);
            if (!impl->mh) return false;
        }
        mpg123_param(impl->mh, MPG123_ADD_FLAGS, MPG123_FUZZY, 0.0);
        {
            FILE* pf = pathFopen(path, "rb");
            if (!pf) return false;
            int fd = dup(fileno(pf));
            fclose(pf);
            if (fd < 0 || mpg123_open_fd(impl->mh, fd) != MPG123_OK) {
                if (fd >= 0) close(fd);
                return false;
            }
            impl->mp3Fd = fd;
        }

        long rate = 44100; int ch = 2, enc = 0;
        if (mpg123_getformat(impl->mh, &rate, &ch, &enc) != MPG123_OK) {
            mpg123_close(impl->mh);
            close(impl->mp3Fd); impl->mp3Fd = -1;
            return false;
        }
        mpg123_format_none(impl->mh);
        mpg123_format(impl->mh, rate, MPG123_STEREO, MPG123_ENC_SIGNED_16);

        off_t lenS = mpg123_length(impl->mh);
        if (lenS > 0) {
            outDuration = (double)lenS / (double)rate;
        } else {
            struct mpg123_frameinfo fi;
            if (mpg123_info(impl->mh, &fi) == MPG123_OK && fi.bitrate > 0) {
                struct stat st;
                if (pathStat(path, &st) == 0 && st.st_size > 0)
                    outDuration = (double)st.st_size / ((double)fi.bitrate * 125.0);
            }
        }
        outRate = (int)rate;
        impl->decoderOpen = true;
        // Leer bitrate (CBR exacto, VBR = frame actual)
        { struct mpg123_frameinfo fi;
          if (mpg123_info(impl->mh, &fi) == MPG123_OK && fi.bitrate > 0)
              impl->bitrateKbps = fi.bitrate; }
        return true;
    }

#ifdef HAVE_VORBIS
    // ---- OGG Vorbis (Tremor) -----------------------------------
    if (fmt == FmtType::Ogg) {
        impl->vf = new (std::nothrow) OggVorbis_File();
        if (!impl->vf) return false;
        FILE* ovf = pathFopen(path, "rb");
        if (!ovf || ov_open(ovf, impl->vf, nullptr, 0) != 0) {
            if (ovf) fclose(ovf);
            delete impl->vf; impl->vf = nullptr; return false;
        }
        vorbis_info* vi = ov_info(impl->vf, -1);
        if (!vi) { ov_clear(impl->vf); delete impl->vf; impl->vf = nullptr; return false; }
        outRate = (int)vi->rate;
        ogg_int64_t ms = ov_time_total(impl->vf, -1); // Tremor: ms
        if (ms > 0) outDuration = ms / 1000.0;
        impl->decoderOpen = true;
        return true;
    }
#endif

#ifdef HAVE_OPUS
    // ---- Opus (siempre 48000 Hz) --------------------------------
    if (fmt == FmtType::Opus) {
        int err = 0;
        {
            FILE* pf = pathFopen(path, "rb");
            if (!pf) return false;
            int fd = dup(fileno(pf));
            fclose(pf);
            if (fd < 0) return false;
            impl->of = op_fdopen(fd, path.c_str(), &err);
            if (!impl->of) { close(fd); return false; }
        }
        outRate = 48000;
        ogg_int64_t total = op_pcm_total(impl->of, -1);
        if (total > 0) outDuration = (double)total / 48000.0;
        impl->decoderOpen = true;
        return true;
    }
#endif

#ifdef HAVE_FLAC
    // ---- FLAC (callback-based) ----------------------------------
    if (fmt == FmtType::Flac) {
        FlacState& fs = impl->flac;
        fs.ring = new (std::nothrow) int16_t[kFlacRingCap];
        if (!fs.ring) return false;
        fs.cap = kFlacRingCap;
        fs.wpos = fs.rpos = fs.avail = 0;
        fs.eof = fs.error = false;
        fs.rate = 0; fs.channels = 0; fs.duration = 0.0;

        fs.dec = FLAC__stream_decoder_new();
        if (!fs.dec) { delete[] fs.ring; fs.ring = nullptr; return false; }

        fs.f = pathFopen(path, "rb");
        if (!fs.f) {
            FLAC__stream_decoder_delete(fs.dec); fs.dec = nullptr;
            delete[] fs.ring; fs.ring = nullptr;
            return false;
        }
        FLAC__StreamDecoderInitStatus st = FLAC__stream_decoder_init_FILE(
            fs.dec, fs.f, flacWrite, flacMeta, flacErr, &fs);
        if (st != FLAC__STREAM_DECODER_INIT_STATUS_OK) {
            fclose(fs.f); fs.f = nullptr;
            FLAC__stream_decoder_delete(fs.dec); fs.dec = nullptr;
            delete[] fs.ring; fs.ring = nullptr;
            return false;
        }
        FLAC__stream_decoder_process_until_end_of_metadata(fs.dec);
        if (fs.rate <= 0) {
            FLAC__stream_decoder_finish(fs.dec);   // tambien cierra fs.f
            FLAC__stream_decoder_delete(fs.dec); fs.dec = nullptr;
            fs.f = nullptr;
            delete[] fs.ring; fs.ring = nullptr;
            return false;
        }
        outRate = fs.rate;
        outDuration = fs.duration;
        impl->decoderOpen = true;
        return true;
    }
#endif

    // ---- WAV (PCM/float, hasta 32-bit, mono/estereo) -----------
    if (fmt == FmtType::Wav) {
        WavState& ws = impl->wav;
        FILE* f = pathFopen(path, "rb");
        if (!f) return false;

        auto rU16 = [](const uint8_t* p){ return (uint16_t)(p[0]|(p[1]<<8)); };
        auto rU32 = [](const uint8_t* p){
            return (uint32_t)(p[0]|(p[1]<<8)|(p[2]<<16)|(p[3]<<24)); };

        uint8_t riff[12];
        if (fread(riff,1,12,f) != 12 ||
            memcmp(riff,"RIFF",4) != 0 || memcmp(riff+8,"WAVE",4) != 0)
        { fclose(f); return false; }

        uint16_t audioFmt=0, channels=0, bps=0;
        uint32_t sampleRate=0, dataOffset=0, dataSize=0;

        uint8_t cHdr[8];
        while (fread(cHdr,1,8,f) == 8) {
            uint32_t csz = rU32(cHdr+4);
            if (memcmp(cHdr,"fmt ",4) == 0) {
                if (csz < 16) { fclose(f); return false; }
                uint8_t fmt[16];
                if (fread(fmt,1,16,f) != 16) { fclose(f); return false; }
                if (csz > 16) fseek(f, (long)(csz-16+(csz&1)), SEEK_CUR);
                audioFmt   = rU16(fmt);
                channels   = rU16(fmt+2);
                sampleRate = rU32(fmt+4);
                bps        = rU16(fmt+14);
            } else if (memcmp(cHdr,"data",4) == 0) {
                dataOffset = (uint32_t)ftell(f);
                dataSize   = csz;
                break;
            } else {
                fseek(f, (long)(csz+(csz&1)), SEEK_CUR);
            }
        }

        if (!sampleRate || !channels || channels>2 || !dataOffset ||
            (audioFmt!=1 && audioFmt!=3) ||
            (bps!=8 && bps!=16 && bps!=24 && bps!=32))
        { fclose(f); return false; }

        ws.f          = f;
        ws.dataOffset = dataOffset;
        ws.dataEnd    = dataOffset + dataSize;
        ws.pos        = 0;
        ws.rate       = (int)sampleRate;
        ws.channels   = (int)channels;
        ws.bitsPerSample = (int)bps;
        ws.pcmFloat   = (audioFmt == 3);

        ws.convBufCap = IMPL_SAMPLES * (size_t)channels * (bps/8);
        ws.convBuf    = new (std::nothrow) uint8_t[ws.convBufCap];
        if (!ws.convBuf) { fclose(f); ws.f = nullptr; return false; }

        outRate = (int)sampleRate;
        int bpf = channels * (bps/8);
        if (bpf > 0) outDuration = (double)dataSize / ((double)bpf * sampleRate);
        impl->decoderOpen = true;
        return true;
    }

    return false;
}

// ------------------------------------------------------------------
// Lectura de samples. Devuelve -1 en EOF/error.
// ------------------------------------------------------------------
static int readSamples(Impl* impl, int16_t* dst,
                       size_t wantBytes, size_t& doneBytes)
{
    doneBytes = 0;
    if (!impl->decoderOpen) return -1;

    switch (impl->fmt) {

    case FmtType::Mp3: {
        int rc = mpg123_read(impl->mh, (unsigned char*)dst, wantBytes, &doneBytes);
        if (rc == MPG123_DONE || (doneBytes == 0 && rc != MPG123_OK)) return -1;
        return 0;
    }

#ifdef HAVE_VORBIS
    case FmtType::Ogg: {
        vorbis_info* vi = ov_info(impl->vf, -1);
        int ch = vi ? vi->channels : 2;
        int bs = 0;
        if (ch == 2) {
            size_t done = 0;
            while (done < wantBytes) {
                long n = ov_read(impl->vf, (char*)dst+done, (int)(wantBytes-done), &bs);
                if (n <= 0) break;
                done += (size_t)n;
            }
            doneBytes = done;
        } else {
            // Mono → expandir in-place de atras hacia adelante
            size_t monoWant = wantBytes / 2;
            size_t done = 0;
            while (done < monoWant) {
                long n = ov_read(impl->vf, (char*)dst+done, (int)(monoWant-done), &bs);
                if (n <= 0) break;
                done += (size_t)n;
            }
            size_t monoSamples = done / sizeof(int16_t);
            for (size_t i = monoSamples; i-- > 0; ) {
                int16_t s = dst[i]; dst[i*2] = s; dst[i*2+1] = s;
            }
            doneBytes = monoSamples * 2 * sizeof(int16_t);
        }
        if (doneBytes == 0) return -1;
        return 0;
    }
#endif

#ifdef HAVE_OPUS
    case FmtType::Opus: {
        int n = op_read_stereo(impl->of, (opus_int16*)dst,
                               (int)(wantBytes / sizeof(int16_t)));
        if (n <= 0) return -1;
        doneBytes = (size_t)n * 2 * sizeof(int16_t);
        return 0;
    }
#endif

#ifdef HAVE_FLAC
    case FmtType::Flac: {
        FlacState& fs = impl->flac;
        size_t samplesWant = wantBytes / sizeof(int16_t);

        while (fs.avail < samplesWant && !fs.eof && !fs.error) {
            if (fs.cap - fs.avail < 4096) break;
            FLAC__bool ok = FLAC__stream_decoder_process_single(fs.dec);
            if (!ok) { fs.error = true; break; }
            if (FLAC__stream_decoder_get_state(fs.dec) ==
                FLAC__STREAM_DECODER_END_OF_STREAM) { fs.eof = true; break; }
        }

        size_t toCopy = std::min(fs.avail, samplesWant);
        size_t first = std::min(toCopy, fs.cap - fs.rpos);
        memcpy(dst, &fs.ring[fs.rpos], first * sizeof(int16_t));
        fs.rpos = (fs.rpos + first) % fs.cap;
        if (first < toCopy) {
            size_t rest = toCopy - first;
            memcpy(dst + first, &fs.ring[fs.rpos], rest * sizeof(int16_t));
            fs.rpos += rest;
        }
        fs.avail -= toCopy;
        doneBytes = toCopy * sizeof(int16_t);
        if (doneBytes == 0 && (fs.eof || fs.error)) return -1;
        return 0;
    }
#endif

    case FmtType::Wav: {
        WavState& ws = impl->wav;
        uint32_t remaining = ws.dataEnd - (ws.dataOffset + ws.pos);
        if (remaining == 0) return -1;

        if (ws.bitsPerSample == 16 && ws.channels == 2 && !ws.pcmFloat) {
            size_t toRead = std::min((size_t)remaining, wantBytes) & ~3u;
            doneBytes = fread(dst, 1, toRead, ws.f);
            ws.pos += (uint32_t)doneBytes;
        } else {
            int srcFrameBytes = ws.channels * (ws.bitsPerSample/8);
            size_t dstFrames = wantBytes / (2*sizeof(int16_t));
            size_t srcFrames = std::min(dstFrames,
                                 (size_t)remaining / (size_t)srcFrameBytes);
            srcFrames = std::min(srcFrames, ws.convBufCap / (size_t)srcFrameBytes);
            if (srcFrames == 0) return -1;
            size_t nRead = fread(ws.convBuf, 1, srcFrames*(size_t)srcFrameBytes, ws.f);
            ws.pos += (uint32_t)nRead;
            doneBytes = wavToStereo16(ws.convBuf, nRead,
                                      ws.channels, ws.bitsPerSample,
                                      ws.pcmFloat, dst);
        }
        if (doneBytes == 0) return -1;
        return 0;
    }

    default: return -1;
    }
}

// ------------------------------------------------------------------
// Seek al decoder activo
// ------------------------------------------------------------------
static unsigned long long seekDecoder(Impl* impl, double seconds, int sampleRate) {
    if (!impl->decoderOpen || sampleRate <= 0) return 0;

    switch (impl->fmt) {
    case FmtType::Mp3: {
        off_t target = (off_t)(seconds * sampleRate);
        off_t got = mpg123_seek(impl->mh, target, SEEK_SET);
        return (got >= 0) ? (unsigned long long)got : (unsigned long long)target;
    }
#ifdef HAVE_VORBIS
    case FmtType::Ogg:
        ov_time_seek(impl->vf, (ogg_int64_t)(seconds * 1000.0)); // Tremor: ms
        return (unsigned long long)(seconds * sampleRate);
#endif
#ifdef HAVE_OPUS
    case FmtType::Opus:
        op_pcm_seek(impl->of, (ogg_int64_t)(seconds * 48000.0));
        return (unsigned long long)(seconds * sampleRate);
#endif
#ifdef HAVE_FLAC
    case FmtType::Flac: {
        FlacState& fs = impl->flac;
        if (FLAC__stream_decoder_seek_absolute(fs.dec, (FLAC__uint64)(seconds * fs.rate))) {
            fs.avail = fs.wpos = fs.rpos = 0;
            fs.eof = fs.error = false;
        }
        return (unsigned long long)(seconds * sampleRate);
    }
#endif
    case FmtType::Wav: {
        WavState& ws = impl->wav;
        uint32_t bpf = (uint32_t)(ws.channels * (ws.bitsPerSample/8));
        uint32_t bytePos = (uint32_t)(seconds * ws.rate * bpf);
        uint32_t dataSize = ws.dataEnd - ws.dataOffset;
        if (bytePos > dataSize) bytePos = dataSize;
        ws.pos = bytePos;
        fseek(ws.f, (long)(ws.dataOffset + bytePos), SEEK_SET);
        return (unsigned long long)(seconds * sampleRate);
    }
    default: return 0;
    }
}

// ------------------------------------------------------------------
// AudioEngine
// ------------------------------------------------------------------
AudioEngine::~AudioEngine() { exit(); }

bool AudioEngine::init() {
    LightLock_Init(&lock_);
    if (ndspInit() != 0) return false;

    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspChnSetInterp(kChannel, NDSP_INTERP_POLYPHASE);
    ndspChnSetRate(kChannel, 44100.0f);
    ndspChnSetFormat(kChannel, NDSP_FORMAT_STEREO_PCM16);
    float mix[12]; memset(mix, 0, sizeof(mix));
    mix[0] = mix[1] = 1.0f;
    ndspChnSetMix(kChannel, mix);

    Impl* impl = new (std::nothrow) Impl();
    if (!impl) { ndspExit(); return false; }

    size_t totalSamples = IMPL_SAMPLES * IMPL_WAVEBUFS * 2;
    impl->audioBuffer = (int16_t*)linearAlloc(totalSamples * sizeof(int16_t));
    if (!impl->audioBuffer) { delete impl; ndspExit(); return false; }

    memset(impl->waveBufs, 0, sizeof(impl->waveBufs));
    int16_t* p = impl->audioBuffer;
    for (int i = 0; i < IMPL_WAVEBUFS; ++i) {
        impl->waveBufs[i].data_vaddr = p;
        impl->waveBufs[i].status     = NDSP_WBUF_DONE;
        p += IMPL_SAMPLES * 2;
    }
    impl_ = impl;

    running_.store(true);
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    thread_ = threadCreate(&AudioEngine::threadMain, this,
                           32 * 1024, prio - 1, -1, false);
    if (!thread_) { running_.store(false); return false; }
    return true;
}

void AudioEngine::exit() {
    if (!running_.exchange(false)) {}
    if (thread_) { threadJoin(thread_, U64_MAX); threadFree(thread_); thread_ = nullptr; }

    if (impl_) {
        Impl* impl = I(impl_);
        { SdLockGuard _sd; closeDecoder(impl); }
        if (impl->mh) { mpg123_delete(impl->mh); impl->mh = nullptr; }
        if (impl->audioBuffer) linearFree(impl->audioBuffer);
        delete impl;
        impl_ = nullptr;
    }
    ndspExit();
}

bool AudioEngine::play(const std::string& path) {
    LightLock_Lock(&lock_);
    pendingPath_ = path;
    nextPath_.clear();   // cancelar cualquier pre-carga pendiente
    LightLock_Unlock(&lock_);
    changeRequested_.store(true);
    return true;
}

void AudioEngine::setNext(const std::string& path) {
    LightLock_Lock(&lock_);
    nextPath_ = path;
    LightLock_Unlock(&lock_);
}

void AudioEngine::cycleEqPreset() {
    int next = (eqPresetIdx_.load() + 1) % kEqPresets;
    eqPresetIdx_.store(next);
    // Los coeficientes se recalculan en el hilo de audio en la proxima iteracion
}

void AudioEngine::setGain(float dB) {
    float linear = (dB == 0.0f) ? 1.0f : powf(10.0f, dB / 20.0f);
    linear = (linear < 0.001f) ? 0.001f : (linear > 4.0f ? 4.0f : linear);
    float mix[12]; memset(mix, 0, sizeof(mix));
    mix[0] = mix[1] = linear;
    ndspChnSetMix(kChannel, mix);
}

void AudioEngine::stop() { stopRequested_.store(true); }

void AudioEngine::seekTo(double seconds) {
    if (seconds < 0) seconds = 0;
    seekTarget_.store(seconds);
    seekRequested_.store(true);
}

void AudioEngine::togglePause() {
    bool p = !paused_.load();
    paused_.store(p);
    if (impl_) ndspChnSetPaused(kChannel, p);
}

double AudioEngine::positionSeconds() const {
    int sr = sampleRate_.load();
    if (sr <= 0) return 0.0;
    return (double)samplesPlayed_.load() / (double)sr;
}

void AudioEngine::threadMain(void* arg) {
    static_cast<AudioEngine*>(arg)->run();
}

void AudioEngine::run() {
    Impl* impl = I(impl_);

    while (running_.load()) {

        if (changeRequested_.exchange(false)) {
            LightLock_Lock(&lock_);
            std::string path = pendingPath_;
            LightLock_Unlock(&lock_);

            ndspChnWaveBufClear(kChannel);
            int sr = 44100, ch = 2;
            double dur = 0.0;
            bool opened;
            { SdLockGuard _sd; opened = openTrack(impl, path, sr, ch, dur); }
            if (opened) {
                sampleRate_.store(sr);
                channels_.store(ch);
                ndspChnSetRate(kChannel, (float)sr);
                samplesPlayed_.store(0);
                duration_.store(dur);
                bitrateKbps_.store(impl->bitrateKbps);
                finished_.store(false);
                paused_.store(false);
                ndspChnSetPaused(kChannel, false);
                hasTrack_.store(true);
                for (int i = 0; i < IMPL_WAVEBUFS; ++i)
                    impl->waveBufs[i].status = NDSP_WBUF_DONE;
            } else {
                hasTrack_.store(false);
                // Diagnostico: no se pudo abrir el archivo (ruta inaccesible,
                // encoding del nombre, o formato no reconocido).
                FILE* lf = fopen("sdmc:/3ds/MonPlayer3ds/log.txt", "a");
                if (lf) {
                    fprintf(lf, "audio: no se pudo abrir: %s\n", path.c_str());
                    fclose(lf);
                }
            }
        }

        if (stopRequested_.exchange(false)) {
            ndspChnWaveBufClear(kChannel);
            { SdLockGuard _sd; closeDecoder(impl); }
            hasTrack_.store(false);
            finished_.store(false);
        }

        if (seekRequested_.exchange(false) && impl->decoderOpen) {
            int sr = sampleRate_.load();
            unsigned long long newPos;
            { SdLockGuard _sd; newPos = seekDecoder(impl, seekTarget_.load(), sr); }
            ndspChnWaveBufClear(kChannel);
            samplesPlayed_.store(newPos);
            finished_.store(false);
            for (int i = 0; i < IMPL_WAVEBUFS; ++i)
                impl->waveBufs[i].status = NDSP_WBUF_DONE;
        }

        if (!hasTrack_.load() || paused_.load()) {
            // Pausado o sin pista: solo hay que estar atento a ordenes del
            // hilo principal (play/stop/seek, recogidas arriba). 50ms de
            // latencia es imperceptible y reduce 5x los despertares de CPU.
            svcSleepThread(50 * 1000000LL);
            continue;
        }

        bool didWork = false;
        for (int i = 0; i < IMPL_WAVEBUFS; ++i) {
            if (impl->waveBufs[i].status != NDSP_WBUF_DONE) continue;

            int16_t* dst     = (int16_t*)impl->waveBufs[i].data_vaddr;
            size_t wantBytes = IMPL_SAMPLES * 2 * sizeof(int16_t);
            size_t doneBytes = 0;
            int rc;
            { SdLockGuard _sd; rc = readSamples(impl, dst, wantBytes, doneBytes); }

            if (doneBytes > 0) {
                size_t frames = doneBytes / (2 * sizeof(int16_t));

                // Actualizar preset del EQ si cambio (main thread lo solicita)
                int reqPreset = eqPresetIdx_.load();
                if (reqPreset != impl->eqPreset) {
                    impl->eqPreset = reqPreset;
                    float sr = (float)sampleRate_.load();
                    for (int b = 0; b < 5; ++b)
                        for (int ch = 0; ch < 2; ++ch)
                            impl->eq[b][ch].setPeaking(kEqFreqs[b], sr,
                                                       kPresetGains[reqPreset][b]);
                }

                // Aplicar EQ (solo si no es Plano)
                if (impl->eqPreset != 0) {
                    size_t nsamp = frames * 2;
                    for (size_t s = 0; s < nsamp; s += 2) {
                        float L = dst[s]   / 32768.f;
                        float R = dst[s+1] / 32768.f;
                        for (int b = 0; b < 5; ++b) {
                            L = impl->eq[b][0].process(L);
                            R = impl->eq[b][1].process(R);
                        }
                        L = L < -1.f ? -1.f : (L > 1.f ? 1.f : L);
                        R = R < -1.f ? -1.f : (R > 1.f ? 1.f : R);
                        dst[s]   = (int16_t)(L * 32767.f);
                        dst[s+1] = (int16_t)(R * 32767.f);
                    }
                }

                // RMS para el visualizador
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

            if (rc < 0) { finished_.store(true); break; }
        }

        if (finished_.load()) {
            bool anyPlaying = false;
            for (int i = 0; i < IMPL_WAVEBUFS; ++i)
                if (impl->waveBufs[i].status != NDSP_WBUF_DONE) anyPlaying = true;
            if (!anyPlaying) {
                // Intentar transicion gapless si hay siguiente pista pre-cargada
                LightLock_Lock(&lock_);
                std::string nxt = nextPath_;
                nextPath_.clear();
                LightLock_Unlock(&lock_);

                if (!nxt.empty()) {
                    int nsr = 44100, nch = 2; double ndur = 0.0;
                    bool opened2;
                    { SdLockGuard _sd; opened2 = openTrack(impl, nxt, nsr, nch, ndur); }
                    if (opened2) {
                        ndspChnSetRate(kChannel, (float)nsr);
                        sampleRate_.store(nsr); channels_.store(nch);
                        samplesPlayed_.store(0); duration_.store(ndur);
                        bitrateKbps_.store(impl->bitrateKbps);
                        finished_.store(false); hasTrack_.store(true);
                        for (int i = 0; i < IMPL_WAVEBUFS; ++i)
                            impl->waveBufs[i].status = NDSP_WBUF_DONE;
                        trackSwitched_.store(true);  // avisar al hilo principal
                    } else {
                        level_.store(0.0f); hasTrack_.store(false);
                    }
                } else {
                    level_.store(0.0f); hasTrack_.store(false);
                }
            }
        }

        // Con los 3 buffers llenos hay ~560ms de audio encolado (3 x ~186ms
        // a 44.1kHz), asi que dormir 40ms entre comprobaciones no arriesga
        // ningun corte y reduce ~5x los despertares respecto a los 8ms de
        // antes. Mientras se esta rellenando (didWork) se mantiene el ritmo.
        svcSleepThread((didWork ? 2 : 40) * 1000000LL);
    }
}
