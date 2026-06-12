#include "metadata.h"
#include <3ds.h>
#include <mpg123.h>

#if __has_include(<tremor/ivorbisfile.h>)
#  define HAVE_VORBIS 1
#  include <tremor/ivorbisfile.h>
#endif
#if __has_include(<opusfile.h>)
#  define HAVE_OPUS 1
#  include <opusfile.h>
#endif
#if __has_include(<FLAC/metadata.h>)
#  define HAVE_FLAC 1
#  include <FLAC/metadata.h>
#endif
#include <cstring>
#include <cstdio>
#include <cstdint>
#include <cctype>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>

// ------------------------------------------------------------------
// Lock recursivo global que serializa TODO el acceso a la SD (ver metadata.h).
// ------------------------------------------------------------------
static RecursiveLock g_sdLock;
static bool          g_sdLockReady = false;
void sdLockInit()    { RecursiveLock_Init(&g_sdLock); g_sdLockReady = true; }
void sdLockAcquire() { if (g_sdLockReady) RecursiveLock_Lock(&g_sdLock); }
void sdLockRelease() { if (g_sdLockReady) RecursiveLock_Unlock(&g_sdLock); }

// ------------------------------------------------------------------
// Parser ID3v2 minimo para extraer SOLO la caratula (frame APIC/PIC).
// Lee unos pocos KB del inicio del archivo, sin mpg123 ni scan -> rapido.
//
// Estructura del tag ID3v2:
//   "ID3" | version(2) | flags(1) | size(4, synchsafe)
// Luego frames. Cada frame v2.3/2.4:
//   ID(4) | size(4) | flags(2) | datos
// Frame v2.2:
//   ID(3) | size(3) | datos
//
// Frame APIC (v2.3/2.4):
//   encoding(1) | mime(string \0) | picture_type(1) | desc(string \0) | imagen
// Frame PIC (v2.2):
//   encoding(1) | formato(3) | picture_type(1) | desc(string \0) | imagen
// ------------------------------------------------------------------

// Entero synchsafe de 32 bits (7 bits utiles por byte).
static uint32_t synchsafe(const uint8_t* p) {
    return ((uint32_t)(p[0] & 0x7F) << 21) |
           ((uint32_t)(p[1] & 0x7F) << 14) |
           ((uint32_t)(p[2] & 0x7F) << 7)  |
            (uint32_t)(p[3] & 0x7F);
}
// Entero normal de 32 bits big-endian (tamano de frame en ID3v2.3).
static uint32_t be32(const uint8_t* p) {
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|
           ((uint32_t)p[2]<<8)|(uint32_t)p[3];
}

std::vector<uint8_t> readCoverFast(const std::string& path) {
    SdLockGuard _sd;
    FILE* f = pathFopen(path, "rb");
    if (!f) return {};

    uint8_t hdr[10];
    if (fread(hdr, 1, 10, f) != 10 || memcmp(hdr, "ID3", 3) != 0) { 
        fclose(f); return {}; 
    }

    int major = hdr[3];
    uint32_t tagSize = synchsafe(hdr + 6);
    if (tagSize == 0) { fclose(f); return {}; }

    uint32_t bytesRead = 0;

    if (major >= 3) {
        // ID3v2.3 / 2.4
        while (bytesRead + 10 <= tagSize) {
            uint8_t fhdr[10];
            if (fread(fhdr, 1, 10, f) != 10) break;
            bytesRead += 10;

            if (fhdr[0] == 0) break; // Padding, fin de los metadatos

            uint32_t fsize = (major == 4) ? synchsafe(fhdr + 4) : be32(fhdr + 4);
            // Comparacion sin desbordamiento: fsize > tagSize-bytesRead en vez
            // de bytesRead+fsize > tagSize (que overflowea con fsize=0xFFFFFFFF).
            if (fsize == 0 || fsize > tagSize - bytesRead) break;

            if (memcmp(fhdr, "APIC", 4) == 0) {
                // Limite duro: rechazar caratulas mayores a 5 MB.
                if (fsize > 5u * 1024u * 1024u) { fclose(f); return {}; }
                std::vector<uint8_t> frame(fsize);
                if (fread(frame.data(), 1, fsize, f) != fsize) break;
                fclose(f);

                uint8_t enc = frame[0];          // encoding de los textos
                // Terminador de string: 1 byte para ISO-8859-1(0)/UTF-8(3),
                // 2 bytes para UTF-16(1)/UTF-16BE(2).
                int term = (enc == 1 || enc == 2) ? 2 : 1;

                size_t p = 1;                    // saltar byte de encoding
                while (p < fsize && frame[p] != 0) ++p;  // saltar MIME (siempre Latin-1)
                ++p;                             // \0 del MIME (1 byte siempre)
                if (p >= fsize) return {};
                ++p;                             // saltar picture type
                if (p >= fsize) return {};
                // Saltar la descripcion: avanzar hasta el terminador segun enc.
                if (term == 1) {
                    while (p < fsize && frame[p] != 0) ++p;
                    p += 1;                      // \0
                } else {
                    // UTF-16: buscar par 00 00 alineado.
                    while (p + 1 < fsize && !(frame[p]==0 && frame[p+1]==0)) p += 2;
                    p += 2;                      // \0\0
                }

                if (p < fsize) {
                    // Verificacion: los datos deben empezar con firma de
                    // imagen valida (JPEG FFD8 o PNG 89504E47). Si no, el
                    // tag tiene un formato raro y devolvemos vacio.
                    bool jpeg = (p+2 < fsize) && frame[p]==0xFF &&
                                frame[p+1]==0xD8 && frame[p+2]==0xFF;
                    bool png  = (p+3 < fsize) && frame[p]==0x89 &&
                                frame[p+1]==0x50 && frame[p+2]==0x4E && frame[p+3]==0x47;
                    if (!jpeg && !png) return {};
                    frame.erase(frame.begin(), frame.begin() + p);
                    return frame; // std::move se aplica automáticamente
                }
                return {};
            } else {
                // No es la imagen: saltamos los datos en el disco (Magia I/O)
                fseek(f, fsize, SEEK_CUR);
                bytesRead += fsize;
            }
        }
    } else if (major == 2) {
        // ID3v2.2
        while (bytesRead + 6 <= tagSize) {
            uint8_t fhdr[6];
            if (fread(fhdr, 1, 6, f) != 6) break;
            bytesRead += 6;

            if (fhdr[0] == 0) break;

            uint32_t fsize = ((uint32_t)fhdr[3]<<16) | ((uint32_t)fhdr[4]<<8) | fhdr[5];
            if (fsize == 0 || fsize > tagSize - bytesRead) break;

            if (memcmp(fhdr, "PIC", 3) == 0) {
                if (fsize > 5u * 1024u * 1024u) { fclose(f); return {}; }
                std::vector<uint8_t> frame(fsize);
                if (fread(frame.data(), 1, fsize, f) != fsize) break;
                fclose(f);

                uint8_t enc = frame[0];
                int term = (enc == 1 || enc == 2) ? 2 : 1;

                size_t p = 1;        // saltar encoding
                p += 3;              // saltar formato (3 bytes: "JPG"/"PNG")
                if (p >= fsize) return {};
                ++p;                 // saltar picture type
                if (p >= fsize) return {};
                if (term == 1) {
                    while (p < fsize && frame[p] != 0) ++p;
                    p += 1;
                } else {
                    while (p + 1 < fsize && !(frame[p]==0 && frame[p+1]==0)) p += 2;
                    p += 2;
                }

                if (p < fsize) {
                    bool jpeg = (p+2 < fsize) && frame[p]==0xFF &&
                                frame[p+1]==0xD8 && frame[p+2]==0xFF;
                    bool png  = (p+3 < fsize) && frame[p]==0x89 &&
                                frame[p+1]==0x50 && frame[p+2]==0x4E && frame[p+3]==0x47;
                    if (!jpeg && !png) return {};
                    frame.erase(frame.begin(), frame.begin() + p);
                    return frame;
                }
                return {};
            } else {
                fseek(f, fsize, SEEK_CUR);
                bytesRead += fsize;
            }
        }
    }
    
    fclose(f);
    return {};
}

static void trimInPlace(std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    if (a > 0 || b < s.size()) s = s.substr(a, b - a);
}

// Quita del final SOLO una secuencia UTF-8 incompleta (p. ej. un texto
// cortado a mitad de caracter por el limite de 30 bytes de ID3v1).
// OJO: la version anterior quitaba los bytes de continuacion aunque el
// caracter estuviera COMPLETO, dejando el byte lider suelto: cualquier
// texto acabado en tilde/ñ ("...de mí") quedaba invalido y luego se
// mostraba como mojibake ("...de mÃ"). Este era el bug de fondo.
static void stripIncompleteUtf8Tail(std::string& s) {
    if (s.empty()) return;
    size_t k = 0;   // bytes de continuacion al final
    while (k < s.size() && ((unsigned char)s[s.size()-1-k] & 0xC0) == 0x80) ++k;
    if (k >= s.size()) { s.clear(); return; }   // todo continuaciones: basura
    unsigned char lead = (unsigned char)s[s.size()-1-k];
    size_t expect;
    if      (lead < 0x80)           expect = 0;  // ASCII
    else if ((lead & 0xE0) == 0xC0) expect = 1;
    else if ((lead & 0xF0) == 0xE0) expect = 2;
    else if ((lead & 0xF8) == 0xF0) expect = 3;
    else { s.resize(s.size() - 1 - k); return; } // byte invalido: quitar todo
    if (expect == 0) {
        // Ultimo caracter completo es ASCII; continuaciones sueltas detras.
        if (k > 0) s.resize(s.size() - k);
    } else if (k != expect) {
        // Secuencia incompleta (o con sobra): quitar lider + continuaciones.
        s.resize(s.size() - 1 - k);
    }
    // k == expect: el caracter final esta completo — NO tocar.
}

// Quita bytes nulos y secuencias UTF-8 incompletas al final.
static std::string cleanMetaText(std::string s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c != 0) out += (char)c;
    }
    stripIncompleteUtf8Tail(out);
    trimInPlace(out);
    return out;
}

// ¿Son los bytes una secuencia UTF-8 valida? (rechaza bytes sueltos Latin-1)
static bool isValidUtf8(const unsigned char* p, size_t len) {
    size_t i = 0;
    while (i < len) {
        unsigned char c = p[i];
        size_t cont;                        // bytes de continuacion esperados
        if      (c < 0x80)          { ++i; continue; }
        else if ((c & 0xE0) == 0xC0) cont = 1;
        else if ((c & 0xF0) == 0xE0) cont = 2;
        else if ((c & 0xF8) == 0xF0) cont = 3;
        else return false;
        if (i + cont >= len) return false;
        for (size_t k = 1; k <= cont; ++k)
            if ((p[i + k] & 0xC0) != 0x80) return false;
        i += cont + 1;
    }
    return true;
}

// Codepoints Unicode del rango 0x80-0x9F de Windows-1252. En la practica
// los tags "Latin-1" vienen de Windows, donde ese rango son comillas curvas,
// apostrofes, guiones largos, etc. (en ISO-8859-1 puro serian controles).
static const uint16_t kCp1252High[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};

static void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += (char)cp;
    } else if (cp < 0x800) {
        out += (char)(0xC0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3F));
    } else {
        out += (char)(0xE0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    }
}

// Decodifica el siguiente caracter UTF-8 (solo se llama sobre UTF-8 ya
// validado). Avanza i. Secuencias de 4 bytes devuelven >0xFFFF (no CP1252).
static uint32_t utf8Next(const unsigned char* p, size_t len, size_t& i) {
    unsigned char c = p[i];
    if (c < 0x80) { ++i; return c; }
    if ((c & 0xE0) == 0xC0 && i + 1 < len) {
        uint32_t cp = ((uint32_t)(c & 0x1F) << 6) | (uint32_t)(p[i+1] & 0x3F);
        i += 2; return cp;
    }
    if ((c & 0xF0) == 0xE0 && i + 2 < len) {
        uint32_t cp = ((uint32_t)(c & 0x0F) << 12) |
                      ((uint32_t)(p[i+1] & 0x3F) << 6) |
                      (uint32_t)(p[i+2] & 0x3F);
        i += 3; return cp;
    }
    i += 4;            // secuencia de 4 bytes: codepoint fuera de CP1252
    return 0x110000;
}

// Byte CP1252 que produce ese codepoint, o -1 si no es representable.
static int cp1252Byte(uint32_t cp) {
    if (cp < 0x80) return (int)cp;
    if (cp >= 0xA0 && cp <= 0xFF) return (int)cp;
    for (int k = 0; k < 32; ++k)
        if (kCp1252High[k] == cp) return 0x80 + k;
    return -1;
}

// Deshace el mojibake clasico: texto UTF-8 que en algun momento se volvio a
// convertir como si fuera Latin-1/CP1252 y quedo guardado asi (en el tag del
// archivo o en una cache vieja): "Háblate" → "HÃ¡blate". Heuristica segura:
// se mapean los codepoints a bytes CP1252 y SOLO si el resultado vuelve a
// ser UTF-8 valido con algun multibyte se acepta (un texto legitimo con
// tildes no cumple eso: "Há..." → bytes 48 E1... que no son UTF-8 valido).
static std::string demojibake(std::string s) {
    for (int pass = 0; pass < 4; ++pass) {   // hasta deshacer corrupcion multiple
        const unsigned char* p = (const unsigned char*)s.data();
        size_t len = s.size(), i = 0;
        std::string bytes;
        bytes.reserve(len);
        bool anyHigh = false, decodable = true;
        while (i < len) {
            int b = cp1252Byte(utf8Next(p, len, i));
            if (b < 0) { decodable = false; break; }
            if (b >= 0x80) anyHigh = true;
            bytes += (char)b;
        }
        if (!decodable || !anyHigh) break;
        if (!isValidUtf8((const unsigned char*)bytes.data(), bytes.size())) break;
        s = std::move(bytes);
    }
    return s;
}

std::string repairFf00Name(const std::string& s) {
    const unsigned char* p = (const unsigned char*)s.data();
    size_t len = s.size(), i = 0;
    std::string bytes;
    bytes.reserve(len);
    bool any = false;
    while (i < len) {
        uint32_t cp = utf8Next(p, len, i);
        if (cp < 0x80) {
            bytes += (char)cp;
        } else if (cp >= 0xFF80 && cp <= 0xFFFF) {
            // Unidad 0xFF00+byte: recuperar el byte UTF-8 original.
            bytes += (char)(cp - 0xFF00);
            any = true;
        } else {
            return "";   // contiene otros caracteres: no es este patron
        }
    }
    if (!any) return "";
    // Los bytes recuperados deben formar UTF-8 valido ("ó" = C3 B3, etc.);
    // si no, era otra cosa y no se toca.
    if (!isValidUtf8((const unsigned char*)bytes.data(), bytes.size()))
        return "";
    return bytes;
}

// ------------------------------------------------------------------
// Rutas con tildes / nombres FF00: el VFS de la 3DS y algunas librerias
// (mpg123, opusfile, FLAC metadata) fallan si la ruta no coincide exactamente
// con lo que hay en FAT. Estas utilidades prueban variantes y, en ultimo
// recurso, re-leen el directorio padre para recuperar los bytes de readdir.
// ------------------------------------------------------------------

static std::string pathJoinDir(const std::string& dir, const std::string& name) {
    if (dir.empty() || dir == ".") return name;
    if (dir.back() == '/') return dir + name;
    return dir + "/" + name;
}

static bool pathNamesMatch(const std::string& a, const std::string& b) {
    if (a == b) return true;
    std::string ra = repairFf00Name(a);
    std::string rb = repairFf00Name(b);
    if (!ra.empty() && ra == b) return true;
    if (!rb.empty() && a == rb) return true;
    if (!ra.empty() && !rb.empty() && ra == rb) return true;
    return false;
}

static std::string pathResolveViaReaddir(const std::string& path) {
    SdLockGuard _sd;
    size_t slash = path.rfind('/');
    std::string dir  = (slash == std::string::npos) ? "." : path.substr(0, slash);
    std::string base = (slash == std::string::npos) ? path : path.substr(slash + 1);

    DIR* d = opendir(dir.c_str());
    if (!d) return "";
    struct dirent* e;
    std::string found;
    while ((e = readdir(d)) != nullptr) {
        std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        if (pathNamesMatch(name, base)) {
            found = pathJoinDir(dir, name);
            break;
        }
    }
    closedir(d);
    return found;
}

FILE* pathFopen(const std::string& path, const char* mode) {
    SdLockGuard _sd;
    FILE* f = fopen(path.c_str(), mode);
    if (f) return f;

    size_t slash = path.rfind('/');
    std::string dir  = (slash == std::string::npos) ? "." : path.substr(0, slash);
    std::string base = (slash == std::string::npos) ? path : path.substr(slash + 1);
    std::string fixed = repairFf00Name(base);
    if (!fixed.empty() && fixed != base) {
        f = fopen(pathJoinDir(dir, fixed).c_str(), mode);
        if (f) return f;
    }

    std::string via = pathResolveViaReaddir(path);
    if (!via.empty() && via != path)
        f = fopen(via.c_str(), mode);
    return f;
}

int pathStat(const std::string& path, struct stat* st) {
    SdLockGuard _sd;
    if (stat(path.c_str(), st) == 0) return 0;

    size_t slash = path.rfind('/');
    std::string dir  = (slash == std::string::npos) ? "." : path.substr(0, slash);
    std::string base = (slash == std::string::npos) ? path : path.substr(slash + 1);
    std::string fixed = repairFf00Name(base);
    if (!fixed.empty() && fixed != base) {
        if (stat(pathJoinDir(dir, fixed).c_str(), st) == 0) return 0;
    }

    std::string via = pathResolveViaReaddir(path);
    if (!via.empty() && via != path)
        return stat(via.c_str(), st);
    return -1;
}

std::string pathResolve(const std::string& path) {
    SdLockGuard _sd;
    struct stat st;
    if (stat(path.c_str(), &st) == 0) return path;

    size_t slash = path.rfind('/');
    std::string dir  = (slash == std::string::npos) ? "." : path.substr(0, slash);
    std::string base = (slash == std::string::npos) ? path : path.substr(slash + 1);
    std::string fixed = repairFf00Name(base);
    if (!fixed.empty() && fixed != base) {
        std::string alt = pathJoinDir(dir, fixed);
        if (stat(alt.c_str(), &st) == 0) return alt;
    }

    std::string via = pathResolveViaReaddir(path);
    if (!via.empty()) return via;
    return path;
}

// Abre el archivo y lo asocia al handle. Devuelve el fd, o -1 si fallo.
// OJO: mpg123_close() NO cierra un fd pasado con mpg123_open_fd (solo cierra
// streams que abrio la propia libreria): el caller DEBE hacer close(fd) tras
// mpg123_close. No cerrarlo fugaba 1 descriptor por cancion escaneada y a los
// ~16 la app entera se quedaba sin poder abrir archivos (ni reproducir, ni
// leer metadata, ni escribir el log: parecia que "todo se buggeaba").
static int mpg123OpenPath(mpg123_handle* mh, const std::string& path) {
    FILE* f = pathFopen(path, "rb");
    if (!f) return -1;
    int fd = dup(fileno(f));
    fclose(f);
    if (fd < 0) return -1;
    if (mpg123_open_fd(mh, fd) != MPG123_OK) {
        close(fd);
        return -1;
    }
    return fd;
}

// Precompone acentos combinantes (texto NFD, tipico de archivos creados en
// macOS): "a" + U+0301 (CC 81 en UTF-8) → "á". La fuente de la 3DS no tiene
// marcas combinantes y las pintaria como un acento suelto junto a la letra.
static std::string precomposeLatin(const std::string& s) {
    // Las marcas U+0300-U+0308 se codifican como 0xCC 0x80-0x88.
    if (s.find('\xCC') == std::string::npos) return s;

    struct Combo { char base; uint8_t mark; uint16_t outCp; };
    static const Combo kCombos[] = {
        // U+0301 acute (0x81)         U+0300 grave (0x80)
        {'a',0x81,0x00E1},{'e',0x81,0x00E9},{'i',0x81,0x00ED},
        {'o',0x81,0x00F3},{'u',0x81,0x00FA},{'A',0x81,0x00C1},
        {'E',0x81,0x00C9},{'I',0x81,0x00CD},{'O',0x81,0x00D3},
        {'U',0x81,0x00DA},
        {'a',0x80,0x00E0},{'e',0x80,0x00E8},{'i',0x80,0x00EC},
        {'o',0x80,0x00F2},{'u',0x80,0x00F9},
        // U+0303 tilde (0x83)         U+0308 dieresis (0x88)
        {'n',0x83,0x00F1},{'N',0x83,0x00D1},{'a',0x83,0x00E3},
        {'o',0x83,0x00F5},
        {'u',0x88,0x00FC},{'U',0x88,0x00DC},{'o',0x88,0x00F6},
        {'a',0x88,0x00E4},{'e',0x88,0x00EB},{'i',0x88,0x00EF},
    };

    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (!out.empty() && (unsigned char)s[i] == 0xCC && i + 1 < s.size()) {
            uint8_t mark = (unsigned char)s[i + 1];
            char base = out.back();
            bool combined = false;
            for (const Combo& c : kCombos) {
                if (c.base == base && c.mark == mark) {
                    out.pop_back();
                    appendUtf8(out, c.outCp);
                    combined = true;
                    break;
                }
            }
            if (combined) { ++i; continue; }  // saltar el byte de la marca
        }
        out += s[i];
    }
    return out;
}

std::string textToUtf8(const std::string& s) {
    const unsigned char* p = (const unsigned char*)s.data();
    size_t len = s.size();
    bool ascii = true;
    for (size_t i = 0; i < len; ++i)
        if (p[i] >= 0x80) { ascii = false; break; }
    if (ascii) return s;
    if (isValidUtf8(p, len)) return precomposeLatin(demojibake(s));
    // No es UTF-8: interpretar como Windows-1252 (superset practico de
    // Latin-1: las tildes coinciden y 0x80-0x9F son puntuacion real).
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = p[i];
        if (c < 0x80)      appendUtf8(out, c);
        else if (c < 0xA0) appendUtf8(out, kCp1252High[c - 0x80]);
        else               appendUtf8(out, c);
    }
    return out;
}

static bool iequals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (std::tolower(ca) != std::tolower(cb)) return false;
    }
    return true;
}

static std::string utf16ToUtf8(const uint8_t* data, size_t byteLen, bool littleEndian) {
    std::string out;
    out.reserve(byteLen / 2 + 4);
    for (size_t i = 0; i + 1 < byteLen; i += 2) {
        uint16_t cu = littleEndian
            ? (uint16_t)(data[i] | (data[i + 1] << 8))
            : (uint16_t)((data[i] << 8) | data[i + 1]);
        if (cu == 0) break;
        if (cu < 0x80) {
            out += (char)cu;
        } else if (cu < 0x800) {
            out += (char)(0xC0 | (cu >> 6));
            out += (char)(0x80 | (cu & 0x3F));
        } else {
            out += (char)(0xE0 | (cu >> 12));
            out += (char)(0x80 | ((cu >> 6) & 0x3F));
            out += (char)(0x80 | (cu & 0x3F));
        }
    }
    return cleanMetaText(out);
}

static std::string decodeId3TextPayload(const uint8_t* data, size_t size) {
    if (!data || size < 2) return "";
    uint8_t enc = data[0];
    const uint8_t* p = data + 1;
    size_t len = size - 1;

    if (enc == 0 || enc == 3) {
        // Latin-1 (0) / UTF-8 (3): terminador de 1 byte
        if (len > 0 && p[len - 1] == 0) --len;
        if (len == 0) return "";
        if (len >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) {
            p += 3;
            len -= 3;
        }
        std::string raw((const char*)p, len);
        // enc 0 declara Latin-1, pero muchos taggers guardan UTF-8 con
        // encoding 0: textToUtf8 respeta el UTF-8 valido y solo convierte
        // los bytes que de verdad son Latin-1 (antes una "é" salia como "?").
        if (enc == 0) raw = textToUtf8(raw);
        return cleanMetaText(std::move(raw));
    }
    if (enc == 1) {
        // UTF-16 con BOM: utf16ToUtf8 ya para en cu==0, no stripear aqui
        bool le = true;
        if (len >= 2 && p[0] == 0xFF && p[1] == 0xFE) { p += 2; len -= 2; le = true; }
        else if (len >= 2 && p[0] == 0xFE && p[1] == 0xFF) { p += 2; len -= 2; le = false; }
        if (len % 2 == 1) --len;
        return utf16ToUtf8(p, len, le);
    }
    if (enc == 2) {
        // UTF-16 BE: idem
        if (len % 2 == 1) --len;
        return utf16ToUtf8(p, len, false);
    }
    return "";
}

static void assignFromFrameId(const char* id, int idLen, const std::string& text,
                              TrackMeta& meta) {
    if (text.empty()) return;
    if (idLen == 4) {
        if (memcmp(id, "TIT2", 4) == 0 && meta.title.empty()) meta.title = text;
        else if (memcmp(id, "TIT1", 4) == 0 && meta.title.empty()) meta.title = text;
        else if (memcmp(id, "TPE1", 4) == 0 && meta.artist.empty()) meta.artist = text;
        else if (memcmp(id, "TPE2", 4) == 0 && meta.artist.empty()) meta.artist = text;
        else if (memcmp(id, "TALB", 4) == 0 && meta.album.empty()) meta.album = text;
    } else if (idLen == 3) {
        if (memcmp(id, "TT2", 3) == 0 && meta.title.empty()) meta.title = text;
        else if (memcmp(id, "TP1", 3) == 0 && meta.artist.empty()) meta.artist = text;
        else if (memcmp(id, "TP2", 3) == 0 && meta.artist.empty()) meta.artist = text;
        else if (memcmp(id, "TAL", 3) == 0 && meta.album.empty()) meta.album = text;
    }
}

static bool isMetaTextFrame(const uint8_t* id, int idLen) {
    if (idLen == 4)
        return memcmp(id, "TIT2", 4) == 0 || memcmp(id, "TIT1", 4) == 0 ||
               memcmp(id, "TPE1", 4) == 0 || memcmp(id, "TPE2", 4) == 0 ||
               memcmp(id, "TALB", 4) == 0;
    if (idLen == 3)
        return memcmp(id, "TT2", 3) == 0 || memcmp(id, "TP1", 3) == 0 ||
               memcmp(id, "TP2", 3) == 0 || memcmp(id, "TAL", 3) == 0;
    return false;
}

// ------------------------------------------------------------------
// Lectura de tags para formatos no-MP3
// ------------------------------------------------------------------

// Parsea una entrada "CLAVE=valor" de Vorbis comments al TrackMeta.
static void applyVorbisComment(const char* comment, TrackMeta& meta) {
    const char* eq = strchr(comment, '=');
    if (!eq) return;
    size_t klen = (size_t)(eq - comment);
    const char* val = eq + 1;
    // Comparacion de clave case-insensitive (los campos son ASCII puro)
    char key[16] = {};
    if (klen >= sizeof(key)) return;
    for (size_t i = 0; i < klen; ++i)
        key[i] = (char)toupper((unsigned char)comment[i]);
    if (strcmp(key, "TITLE")  == 0 && meta.title.empty())  meta.title  = val;
    else if (strcmp(key, "ARTIST") == 0 && meta.artist.empty()) meta.artist = val;
    else if (strcmp(key, "ALBUM")  == 0 && meta.album.empty())  meta.album  = val;
    else if (strcmp(key, "REPLAYGAIN_TRACK_GAIN") == 0 && meta.replayGainDb == 0.0f)
        meta.replayGainDb = strtof(val, nullptr);  // ej: "-3.5 dB" -> -3.5
}

#ifdef HAVE_VORBIS
static TrackMeta readOggMeta(const std::string& path) {
    TrackMeta meta;
    OggVorbis_File vf;
    FILE* f = pathFopen(path, "rb");
    if (!f) return meta;
    if (ov_open(f, &vf, nullptr, 0) != 0) { fclose(f); return meta; }
    vorbis_comment* vc = ov_comment(&vf, -1);
    if (vc) {
        for (int i = 0; i < vc->comments; ++i)
            applyVorbisComment(vc->user_comments[i], meta);
    }
    ov_clear(&vf);
    return meta;
}
#endif

#ifdef HAVE_OPUS
static TrackMeta readOpusMeta(const std::string& path) {
    TrackMeta meta;
    int err = 0;
    FILE* f = pathFopen(path, "rb");
    if (!f) return meta;
    int fd = dup(fileno(f));
    fclose(f);
    if (fd < 0) return meta;
    OggOpusFile* of = op_fdopen(fd, path.c_str(), &err);
    if (!of) { close(fd); return meta; }
    const OpusTags* tags = op_tags(of, -1);
    if (tags) {
        for (int i = 0; i < tags->comments; ++i)
            applyVorbisComment(tags->user_comments[i], meta);
    }
    op_free(of);
    return meta;
}
#endif

#ifdef HAVE_FLAC
static TrackMeta readFlacMeta(const std::string& path) {
    TrackMeta meta;
    FLAC__StreamMetadata* block = nullptr;
    std::string rp = pathResolve(path);
    if (!FLAC__metadata_get_tags(rp.c_str(), &block)) return meta;
    if (block && block->type == FLAC__METADATA_TYPE_VORBIS_COMMENT) {
        FLAC__StreamMetadata_VorbisComment& vc = block->data.vorbis_comment;
        for (FLAC__uint32 i = 0; i < vc.num_comments; ++i)
            applyVorbisComment((const char*)vc.comments[i].entry, meta);
    }
    if (block) FLAC__metadata_object_delete(block);
    return meta;
}
#endif

// Helper de extension case-insensitive para metadata.cpp
static bool pathEndsWith(const std::string& path, const char* e) {
    size_t n = strlen(e), m = path.size();
    if (m < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (tolower((unsigned char)path[m-n+i]) != e[i]) return false;
    return true;
}

// Parser ID3v2 rapido: solo para MP3 y WAV con tags ID3 embebidos.
static TrackMeta readId3Meta(const std::string& path);

// Parser ID3v2 rapido: lee frames de texto del tag (sin mpg123_scan).
TrackMeta readTrackMetaText(const std::string& path) {
    SdLockGuard _sd;
#ifdef HAVE_VORBIS
    if (pathEndsWith(path, ".ogg"))  return readOggMeta(path);
#endif
#ifdef HAVE_OPUS
    if (pathEndsWith(path, ".opus")) return readOpusMeta(path);
#endif
#ifdef HAVE_FLAC
    if (pathEndsWith(path, ".flac")) return readFlacMeta(path);
#endif
    return readId3Meta(path);  // .mp3 y .wav (ID3v2 opcional en WAV)
}

static TrackMeta readId3Meta(const std::string& path) {
    TrackMeta meta;
    FILE* f = pathFopen(path, "rb");
    if (!f) return meta;

    uint8_t hdr[10];
    if (fread(hdr, 1, 10, f) != 10 || memcmp(hdr, "ID3", 3) != 0) {
        fclose(f);
        return meta;
    }

    int major = hdr[3];
    uint32_t tagSize = synchsafe(hdr + 6);
    if (tagSize == 0) { fclose(f); return meta; }

    uint32_t bytesRead = 0;
    const uint32_t kMaxTextFrame = 64 * 1024;

    if (major >= 3) {
        while (bytesRead + 10 <= tagSize) {
            uint8_t fhdr[10];
            if (fread(fhdr, 1, 10, f) != 10) break;
            bytesRead += 10;
            if (fhdr[0] == 0) break;

            uint32_t fsize = (major == 4) ? synchsafe(fhdr + 4) : be32(fhdr + 4);
            if (fsize == 0 || fsize > tagSize - bytesRead) break;

            if (isMetaTextFrame(fhdr, 4) && fsize <= kMaxTextFrame) {
                std::vector<uint8_t> frame(fsize);
                if (fread(frame.data(), 1, fsize, f) != fsize) break;
                bytesRead += fsize;
                std::string text = decodeId3TextPayload(frame.data(), frame.size());
                assignFromFrameId((const char*)fhdr, 4, text, meta);
            } else {
                fseek(f, fsize, SEEK_CUR);
                bytesRead += fsize;
            }
        }
    } else if (major == 2) {
        while (bytesRead + 6 <= tagSize) {
            uint8_t fhdr[6];
            if (fread(fhdr, 1, 6, f) != 6) break;
            bytesRead += 6;
            if (fhdr[0] == 0) break;

            uint32_t fsize = ((uint32_t)fhdr[3] << 16) |
                             ((uint32_t)fhdr[4] << 8) | fhdr[5];
            if (fsize == 0 || fsize > tagSize - bytesRead) break;

            if (isMetaTextFrame(fhdr, 3) && fsize <= kMaxTextFrame) {
                std::vector<uint8_t> frame(fsize);
                if (fread(frame.data(), 1, fsize, f) != fsize) break;
                bytesRead += fsize;
                std::string text = decodeId3TextPayload(frame.data(), frame.size());
                assignFromFrameId((const char*)fhdr, 3, text, meta);
            } else {
                fseek(f, fsize, SEEK_CUR);
                bytesRead += fsize;
            }
        }
    }

    fclose(f);
    trimInPlace(meta.title);
    trimInPlace(meta.artist);
    trimInPlace(meta.album);
    return meta;
}

// Copia segura de mpg123_string: fill incluye el terminador nulo final.
static std::string fromMpgStr(mpg123_string* s) {
    if (!s || !s->p || s->fill == 0) return "";
    size_t n = s->fill;
    if (n > 0 && s->p[n - 1] == '\0') --n;
    return cleanMetaText(std::string(s->p, n));
}

static void fillFromMpg123Texts(mpg123_id3v2* v2, TrackMeta& meta) {
    if (!v2) return;
    for (size_t i = 0; i < v2->texts; ++i) {
        mpg123_text& e = v2->text[i];
        std::string text = fromMpgStr(&e.text);
        assignFromFrameId(e.id, 4, text, meta);
    }
    if (meta.title.empty() && v2->title) meta.title = fromMpgStr(v2->title);
    if (meta.artist.empty() && v2->artist) meta.artist = fromMpgStr(v2->artist);
    if (meta.album.empty() && v2->album) meta.album = fromMpgStr(v2->album);
}

static void splitFilenameArtistTitle(const std::string& stem,
                                     std::string& artist, std::string& title) {
    size_t sep = stem.find(" - ");
    if (sep == std::string::npos) return;
    std::string a = stem.substr(0, sep);
    std::string t = stem.substr(sep + 3);
    trimInPlace(a);
    trimInPlace(t);
    if (a.empty() || t.empty()) return;
    if (artist.empty()) artist = a;
    if (title.empty() || iequals(title, stem)) title = t;
}

void applyTrackMetaDefaults(TrackMeta& meta, const std::string& filenameStem) {
    std::string stem = textToUtf8(filenameStem);
    // textToUtf8 al final: deja los textos "estables" (UTF-8 valido, sin
    // mojibake ni acentos descompuestos) tal cual se persisten en cache.
    meta.title  = textToUtf8(cleanMetaText(std::move(meta.title)));
    meta.artist = textToUtf8(cleanMetaText(std::move(meta.artist)));
    meta.album  = textToUtf8(cleanMetaText(std::move(meta.album)));

    if (meta.title.empty())
        meta.title = stem;

    if (iequals(meta.title, stem))
        splitFilenameArtistTitle(stem, meta.artist, meta.title);

    if (meta.artist.empty())
        splitFilenameArtistTitle(stem, meta.artist, meta.title);

    trimInPlace(meta.title);
    trimInPlace(meta.artist);
    trimInPlace(meta.album);

    meta.hasTags = !meta.title.empty() || !meta.artist.empty() || !meta.album.empty();
}

int readTrackDurationSec(const std::string& path) {
    SdLockGuard _sd;
    double dur = 0.0;

#ifdef HAVE_VORBIS
    if (dur <= 0.0 && pathEndsWith(path, ".ogg")) {
        OggVorbis_File vf;
        FILE* f = pathFopen(path, "rb");
        if (f) {
            if (ov_open(f, &vf, nullptr, 0) == 0) {
                ogg_int64_t ms = ov_time_total(&vf, -1);
                if (ms > 0) dur = ms / 1000.0;
                ov_clear(&vf);
            } else {
                fclose(f);
            }
        }
    }
#endif
#ifdef HAVE_OPUS
    if (dur <= 0.0 && pathEndsWith(path, ".opus")) {
        int err = 0;
        FILE* pf = pathFopen(path, "rb");
        OggOpusFile* of = nullptr;
        if (pf) {
            int fd = dup(fileno(pf));
            fclose(pf);
            if (fd >= 0) {
                of = op_fdopen(fd, path.c_str(), &err);
                // op_fdopen fallido NO cierra el fd: hacerlo aqui o se fuga
                // un descriptor por intento (mismo bug que mpg123_open_fd).
                if (!of) close(fd);
            } else {
                err = -1;
            }
        }
        if (of) {
            ogg_int64_t total = op_pcm_total(of, -1);
            if (total > 0) dur = (double)total / 48000.0;
            op_free(of);
        }
    }
#endif
#ifdef HAVE_FLAC
    if (dur <= 0.0 && pathEndsWith(path, ".flac")) {
        FLAC__StreamMetadata si;
        std::string rp = pathResolve(path);
        if (FLAC__metadata_get_streaminfo(rp.c_str(), &si)) {
            uint64_t total = si.data.stream_info.total_samples;
            uint32_t rate  = si.data.stream_info.sample_rate;
            if (total > 0 && rate > 0) dur = (double)total / (double)rate;
        }
    }
#endif
    if (dur <= 0.0 && pathEndsWith(path, ".wav")) {
        FILE* f = pathFopen(path, "rb");
        if (f) {
            auto rU16 = [](const uint8_t* p){ return (uint16_t)(p[0]|(p[1]<<8)); };
            auto rU32 = [](const uint8_t* p){
                return (uint32_t)(p[0]|(p[1]<<8)|(p[2]<<16)|(p[3]<<24)); };
            uint8_t riff[12];
            if (fread(riff,1,12,f)==12 &&
                memcmp(riff,"RIFF",4)==0 && memcmp(riff+8,"WAVE",4)==0) {
                uint16_t channels=0, bps=0;
                uint32_t sampleRate=0, dataSize=0;
                uint8_t cHdr[8];
                while (fread(cHdr,1,8,f)==8) {
                    uint32_t csz = rU32(cHdr+4);
                    if (memcmp(cHdr,"fmt ",4)==0 && csz>=16) {
                        uint8_t fmt[16];
                        if (fread(fmt,1,16,f)==16) {
                            channels   = rU16(fmt+2);
                            sampleRate = rU32(fmt+4);
                            bps        = rU16(fmt+14);
                        }
                        if (csz>16) fseek(f,(long)(csz-16+(csz&1)),SEEK_CUR);
                    } else if (memcmp(cHdr,"data",4)==0) {
                        dataSize = csz; break;
                    } else {
                        fseek(f,(long)(csz+(csz&1)),SEEK_CUR);
                    }
                }
                int bpf = channels * (bps/8);
                if (bpf > 0 && sampleRate > 0)
                    dur = (double)dataSize / ((double)bpf * sampleRate);
            }
            fclose(f);
        }
    }
    // MP3: Xing/VBRI header (rapido, exacto para VBR) → mpg123_length → bitrate fallback
    // SOLO para .mp3: sin este filtro, un .ogg/.opus/.flac compilado sin su
    // libreria caia aqui y mpg123 se ponia a buscar frames MP3 dentro de un
    // archivo que no lo es — I/O largo reteniendo el lock de SD, que atascaba
    // el escaneo de fondo y bloqueaba la reproduccion.
    bool isMp3 = pathEndsWith(path, ".mp3");
    if (dur <= 0.0 && isMp3) {
        // Intentar leer Xing o VBRI header sin abrir mpg123 (lectura de ~4KB).
        FILE* fmp = pathFopen(path, "rb");
        if (fmp) {
            uint8_t mb[4096];
            size_t mn = fread(mb, 1, sizeof(mb), fmp);
            fclose(fmp);
            size_t mstart = 0;
            if (mn >= 10 && memcmp(mb, "ID3", 3) == 0)
                mstart = 10 + synchsafe(mb + 6);
            for (size_t mi = mstart; mi + 4 <= mn && mi < mstart + 2048; ++mi) {
                if (mb[mi] != 0xFF || (mb[mi+1] & 0xE0) != 0xE0) continue;
                uint8_t h1=mb[mi+1], h2=mb[mi+2], h3=mb[mi+3];
                int ver   = (h1>>3)&3;  // 3=MPEG1 2=MPEG2 0=MPEG2.5
                int layer = (h1>>1)&3;  // 1=Layer3
                int srIdx = (h2>>2)&3;
                int chMode= (h3>>6)&3;  // 3=mono
                if (layer != 1 || srIdx == 3) continue;
                static const int kSR[3][3] = {
                    {44100,48000,32000},{22050,24000,16000},{11025,12000,8000}
                };
                int vr = (ver==3)?0:(ver==2)?1:2;
                int sr = kSR[vr][srIdx];
                int spf = (ver==3) ? 1152 : 576;
                // Offset al Xing header dentro del frame
                int si = (ver==3) ? (chMode==3?17:32) : (chMode==3?9:17);
                size_t xOff = mi + 4 + si;
                if (xOff + 12 <= mn &&
                    (memcmp(mb+xOff,"Xing",4)==0 || memcmp(mb+xOff,"Info",4)==0)) {
                    uint32_t flags = be32(mb+xOff+4);
                    if (flags & 0x01) {
                        uint32_t frames = be32(mb+xOff+8);
                        if (frames > 0) dur = (double)frames * spf / sr;
                    }
                }
                // VBRI header (Fraunhofer, siempre a offset 32 del frame)
                size_t vOff = mi + 4 + 32;
                if (dur <= 0.0 && vOff + 18 <= mn && memcmp(mb+vOff,"VBRI",4)==0) {
                    uint32_t frames = be32(mb+vOff+14);
                    if (frames > 0) dur = (double)frames * spf / sr;
                }
                break;
            }
        }
    }
    if (dur <= 0.0 && isMp3) {
        int err2 = MPG123_OK;
        mpg123_handle* mh = mpg123_new(nullptr, &err2);
        if (mh) {
            int fd = mpg123OpenPath(mh, path);
            if (fd >= 0) {
                long rate = 44100; int ch2 = 2, enc = 0;
                if (mpg123_getformat(mh, &rate, &ch2, &enc) == MPG123_OK && rate > 0) {
                    off_t lenS = mpg123_length(mh);
                    if (lenS > 0) {
                        dur = (double)lenS / (double)rate;
                    } else {
                        // VBR sin Xing/VBRI: NO escanear el archivo entero.
                        // mpg123_scan lee TODO el MP3 (varios MB en la SD del
                        // 3DS), retiene el lock de SD segundos y congela el
                        // audio. Estimar por bitrate del primer frame y tamano
                        // del archivo: aproximado para VBR puro, pero instantaneo.
                        struct mpg123_frameinfo fi;
                        struct stat st;
                        if (mpg123_info(mh, &fi) == MPG123_OK && fi.bitrate > 0 &&
                            pathStat(path, &st) == 0 && st.st_size > 0)
                            dur = (double)st.st_size / ((double)fi.bitrate * 125.0);
                    }
                }
                mpg123_close(mh);
                close(fd);
            }
            mpg123_delete(mh);
        }
    }

    if (dur <= 0.0) return 0;
    int sec = (int)(dur + 0.5);
    if (sec > 35999) sec = 35999;
    return sec;
}

TrackMeta readTrackMeta(const std::string& path, bool loadCover) {
    SdLockGuard _sd;
    TrackMeta meta = readTrackMetaText(path);

    int err = MPG123_OK;
    mpg123_handle* mh = mpg123_new(nullptr, &err);
    if (!mh) return meta;

    if (loadCover)
        mpg123_param(mh, MPG123_ADD_FLAGS, MPG123_PICTURE, 0.0);

    int fd = mpg123OpenPath(mh, path);
    if (fd < 0) {
        mpg123_delete(mh);
        return meta;
    }

    if (loadCover)
        mpg123_scan(mh);

    int metaFlags = mpg123_meta_check(mh);
    if (metaFlags & MPG123_ID3) {
        mpg123_id3v1* v1 = nullptr;
        mpg123_id3v2* v2 = nullptr;
        if (mpg123_id3(mh, &v1, &v2) == MPG123_OK) {
            if (v2)
                fillFromMpg123Texts(v2, meta);

            if (v1) {
                // ID3v1 es siempre Latin-1: convertir a UTF-8 para que las
                // tildes no salgan como "?" (textToUtf8 tambien tolera tags
                // escritos en UTF-8 por herramientas descuidadas).
                auto field = [](const char* c, size_t n) {
                    size_t len = 0;
                    while (len < n && c[len] != '\0') ++len;
                    while (len > 0 && c[len - 1] == ' ') --len;
                    return textToUtf8(std::string(c, len));
                };
                if (meta.title.empty()) meta.title = field(v1->title, 30);
                if (meta.artist.empty()) meta.artist = field(v1->artist, 30);
                if (meta.album.empty()) meta.album = field(v1->album, 30);
            }

            if (loadCover && v2 && v2->pictures > 0 && v2->picture) {
                size_t pick = 0;
                for (size_t i = 0; i < v2->pictures; ++i) {
                    if (v2->picture[i].type == 3) { pick = i; break; }
                }
                mpg123_picture& pic = v2->picture[pick];
                if (pic.data && pic.size > 0) {
                    meta.coverData.assign(pic.data, pic.data + pic.size);
                    meta.coverMime = fromMpgStr(&pic.mime_type);
                }
            }

            trimInPlace(meta.title);
            trimInPlace(meta.artist);
            trimInPlace(meta.album);
            meta.hasTags = !meta.title.empty() || !meta.artist.empty() ||
                           !meta.album.empty();
        }
    }

    mpg123_close(mh);
    close(fd);
    mpg123_delete(mh);
    return meta;
}
