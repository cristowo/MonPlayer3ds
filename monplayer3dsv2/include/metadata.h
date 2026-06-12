#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include <cstdio>
#include <sys/stat.h>

// Lee metadatos de archivos de audio. Soporta ID3v2 (MP3/WAV), Vorbis
// comments (OGG/Opus) y FLAC metadata. Devuelve titulo, artista, album
// (UTF-8) y, opcionalmente, los bytes de la caratula embebida.
//
// Cada funcion abre un handle propio de corta vida para no interferir
// con el hilo de audio.

struct TrackMeta {
    std::string title;     // vacio si no hay tag -> el caller usa el nombre de archivo
    std::string artist;
    std::string album;
    float replayGainDb = 0.0f; // REPLAYGAIN_TRACK_GAIN en dB (0 = sin ajuste)
    bool hasTags = false;

    // Caratula embebida (si se pidio leerla). Formato original (JPEG/PNG).
    std::vector<uint8_t> coverData;
    std::string coverMime;     // "image/jpeg", "image/png", ...
    bool hasCover() const { return !coverData.empty(); }
};

// Lee solo los textos (rapido). loadCover=true tambien extrae la caratula.
TrackMeta readTrackMeta(const std::string& path, bool loadCover);

// Titulo/artista/album finales usando filename como ultimo recurso.
void applyTrackMetaDefaults(TrackMeta& meta, const std::string& filenameStem);

// Duracion en segundos (0 si no se pudo estimar). Abre el archivo brevemente
// y usa mpg123_length / bitrate sin escanear el MP3 completo.
int readTrackDurationSec(const std::string& path);

// Lee SOLO titulo/artista/album de forma rapida (~1ms/archivo en SD).
// Despacha por extension: ID3v2 para MP3/WAV, Vorbis comments para OGG/Opus,
// metadata FLAC para .flac. Siempre rapido: no escanea el archivo completo.
TrackMeta readTrackMetaText(const std::string& path);

// Extrae SOLO la caratula, parseando el tag ID3v2 a mano leyendo unos pocos
// KB del inicio del archivo. No usa mpg123 ni escanea: es casi instantaneo,
// muchisimo mas rapido que readTrackMeta(path, true) en hardware lento.
// Devuelve los bytes de la imagen (JPEG/PNG) o un vector vacio si no hay.
std::vector<uint8_t> readCoverFast(const std::string& path);

// Garantiza UTF-8 valido para renderizar: si los bytes ya son UTF-8 valido
// se devuelven tal cual; si no, se interpretan como Latin-1 (ISO-8859-1) y
// se convierten. Para tags ID3 con encoding 0 (donde ademas muchos taggers
// guardan UTF-8 mintiendo en el encoding) y para archivos .lrc en ANSI.
// Sin esto, una "é" Latin-1 (0xE9) es UTF-8 invalido y se pinta como "?".
std::string textToUtf8(const std::string& s);

// Repara nombres de archivo corruptos por ciertos descargadores, que
// escriben cada BYTE UTF-8 del nombre como una unidad UTF-16 0xFF00+byte:
// "Adiós" acaba en disco como "Adiￃﾳs" (U+FFC3 U+FFB3 = bytes C3 B3 de "ó").
// El FS del 3DS lista esos nombres pero NO puede abrirlos. Devuelve el
// nombre corregido, o "" si el patron no aplica a este nombre.
std::string repairFf00Name(const std::string& s);

// Apertura de archivos tolerante a nombres con tildes/acentos y nombres
// FF00 corruptos: prueba variantes de ruta y, si hace falta, re-escanea el
// directorio padre para usar los bytes exactos que devuelve readdir.
FILE* pathFopen(const std::string& path, const char* mode);
int   pathStat(const std::string& path, struct stat* st);
std::string pathResolve(const std::string& path);

// --- Serializacion del acceso a la SD -------------------------------------
// El FS de la 3DS (sdmc/FAT de devkitPro) se corrompe si varios hilos tocan
// la tarjeta a la vez: bajo carga, un readdir concurrente con una lectura de
// archivo puede devolver bytes basura en d_name. Eso disparaba el renombrado
// automatico de playlist.cpp sobre archivos buenos, dejandolos con nombres
// rotos en la SD (y sin poder reproducirse). Estas funciones serializan TODO
// el acceso a la SD con un lock recursivo global: lecturas del decoder de
// audio, escaneo de metadatos/duracion/caratula y enumeracion de directorios.
// sdLockInit() debe llamarse UNA vez al arrancar, antes de tocar la SD.
void sdLockInit();
void sdLockAcquire();
void sdLockRelease();

// RAII para tomar/soltar el lock de SD. Recursivo: anidar guards en el mismo
// hilo es seguro (p.ej. una funcion guardada que llama a pathFopen guardado).
struct SdLockGuard {
    SdLockGuard()  { sdLockAcquire(); }
    ~SdLockGuard() { sdLockRelease(); }
    SdLockGuard(const SdLockGuard&)            = delete;
    SdLockGuard& operator=(const SdLockGuard&) = delete;
};
