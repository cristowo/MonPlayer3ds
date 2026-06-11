// Silencia las "notes" de GCC sobre el cambio de ABI de ARM en GCC 7.1
// (-Wpsabi), que dispara std::sort sobre structs con std::string. Son
// puramente informativas: solo importarian al enlazar con codigo compilado
// con GCC <7.1, que aqui no existe. Se silencia en el fuente (y no solo en
// el Makefile) para que aplique tambien en entornos de build que ignoran
// o sobreescriben las flags del proyecto.
#pragma GCC diagnostic ignored "-Wpsabi"

#include "lyrics.h"
#include "metadata.h"   // textToUtf8: .lrc guardados en ANSI/Latin-1
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <algorithm>

void Lyrics::clear() {
    lines.clear();
    forPath.clear();
    ok = false;
}

bool Lyrics::loadForSong(const std::string& songPath) {
    lines.clear();
    ok = false;
    forPath = songPath;   // recordar el intento aunque no haya .lrc

    // Ruta del .lrc: reemplazar la extension de la cancion.
    size_t sl  = songPath.rfind('/');
    size_t dot = songPath.rfind('.');
    std::string lrcPath =
        (dot != std::string::npos && (sl == std::string::npos || dot > sl))
        ? songPath.substr(0, dot) + ".lrc"
        : songPath + ".lrc";

    FILE* f = fopen(lrcPath.c_str(), "rb");
    if (!f) return false;

    double offsetSec = 0.0;
    bool   firstLine = true;
    char   raw[512];
    while (fgets(raw, sizeof(raw), f)) {
        size_t n = strlen(raw);
        while (n > 0 && (raw[n-1] == '\n' || raw[n-1] == '\r')) raw[--n] = '\0';

        char* p = raw;
        // Saltar el BOM UTF-8 si el archivo lo trae.
        if (firstLine) {
            firstLine = false;
            if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB &&
                (unsigned char)p[2] == 0xBF) p += 3;
        }

        // Parsear todos los tags [..] iniciales de la linea.
        double times[8];
        int    nTimes = 0;
        while (*p == '[') {
            char* close = strchr(p, ']');
            if (!close) break;
            std::string tag(p + 1, close);
            if (!tag.empty() && isdigit((unsigned char)tag[0])) {
                int mm = 0; double ss = 0.0;
                if (sscanf(tag.c_str(), "%d:%lf", &mm, &ss) == 2 &&
                    nTimes < (int)(sizeof(times)/sizeof(times[0])))
                    times[nTimes++] = mm * 60.0 + ss;
            } else if (strncasecmp(tag.c_str(), "offset:", 7) == 0) {
                // Convencion LRC: offset positivo adelanta la letra.
                offsetSec = atof(tag.c_str() + 7) / 1000.0;
            }
            // Otros tags ([ti:], [ar:], [al:], ...) se ignoran.
            p = close + 1;
        }
        if (nTimes == 0) continue;   // linea de metadatos o sin timestamp

        while (*p == ' ' || *p == '\t') ++p;
        // Asegurar UTF-8 valido: hay .lrc guardados en ANSI/Latin-1 y sus
        // tildes serian bytes invalidos que la fuente pinta rotos.
        std::string text = textToUtf8(std::string(p));
        for (int i = 0; i < nTimes; ++i)
            lines.push_back({ times[i], text });
    }
    fclose(f);

    if (offsetSec != 0.0)
        for (auto& l : lines) l.t -= offsetSec;

    std::sort(lines.begin(), lines.end(),
              [](const LrcLine& a, const LrcLine& b) { return a.t < b.t; });
    ok = !lines.empty();
    return ok;
}

int Lyrics::indexAt(double sec) const {
    // Busqueda binaria: ultima linea con t <= sec.
    int lo = 0, hi = (int)lines.size() - 1, res = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (lines[(size_t)mid].t <= sec) { res = mid; lo = mid + 1; }
        else                              hi = mid - 1;
    }
    return res;
}
