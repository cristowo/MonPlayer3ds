#pragma once
#include <string>
#include <vector>

// -----------------------------------------------------------------------
// lyrics — letras sincronizadas en formato LRC estandar.
//
// El archivo .lrc debe llamarse igual que la cancion:
//   sdmc:/.../playlists/Rock/cancion.mp3 → sdmc:/.../playlists/Rock/cancion.lrc
//
// Formato soportado:
//   [mm:ss.xx]Texto de la linea     (tambien [mm:ss] sin centesimas)
//   [00:12.00][01:24.00]Estribillo  (varios timestamps por linea)
//   [offset:+500]                   (ajuste global en ms; + adelanta la letra)
//   [ti:...] [ar:...] etc.          (metadatos: se ignoran)
// -----------------------------------------------------------------------

struct LrcLine {
    double      t;      // segundos desde el inicio de la cancion
    std::string text;
};

struct Lyrics {
    std::vector<LrcLine> lines;   // ordenadas por tiempo
    std::string forPath;          // cancion a la que corresponden
    bool ok = false;              // true si hay lineas con timestamp

    void clear();

    // Carga el .lrc de la cancion (mismo nombre, extension .lrc).
    // Deja forPath apuntando a songPath aunque falle, para no reintentar
    // la carga en cada frame. Devuelve true si encontro lineas.
    bool loadForSong(const std::string& songPath);

    // Indice de la linea que suena en el segundo `sec`
    // (-1 si aun no llego la primera linea).
    int indexAt(double sec) const;
};
