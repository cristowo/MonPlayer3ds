#pragma once
#include <string>
#include <vector>
#include <cstdint>

// Lee metadatos ID3 de un MP3 usando mpg123. Devuelve titulo, artista,
// album (UTF-8) y, opcionalmente, los bytes de la caratula embebida (APIC).
//
// Diseno: una sola pasada por archivo. El motor de audio NO comparte su
// handle de mpg123 con esto (para no pisarse entre hilos): aqui se abre un
// handle propio, ligero y de corta vida, solo para leer tags.

struct TrackMeta {
    std::string title;     // vacio si no hay tag -> el caller usa el nombre de archivo
    std::string artist;
    std::string album;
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

// Lee SOLO titulo/artista/album parseando el tag ID3v2 directamente, sin
// abrir mpg123. Velocidad: ~1ms/archivo vs ~50-100ms con readTrackMeta.
// Funciona para MP3 con ID3v2. Para OGG/FLAC/WAV devuelve meta vacia;
// el caller debe usar applyTrackMetaDefaults con el nombre de archivo.
TrackMeta readTrackMetaText(const std::string& path);

// Extrae SOLO la caratula, parseando el tag ID3v2 a mano leyendo unos pocos
// KB del inicio del archivo. No usa mpg123 ni escanea: es casi instantaneo,
// muchisimo mas rapido que readTrackMeta(path, true) en hardware lento.
// Devuelve los bytes de la imagen (JPEG/PNG) o un vector vacio si no hay.
std::vector<uint8_t> readCoverFast(const std::string& path);
