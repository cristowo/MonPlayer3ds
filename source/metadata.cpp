#include "metadata.h"
#include <mpg123.h>
#include <cstring>
#include <cstdio>
#include <cstdint>
#include <cctype>
#include <sys/stat.h>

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
    FILE* f = fopen(path.c_str(), "rb");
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

// Quita bytes nulos y bytes sueltos al final de secuencias UTF-8.
static std::string cleanMetaText(std::string s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c != 0) out += (char)c;
    }
    while (!out.empty() && ((unsigned char)out.back() & 0xC0) == 0x80)
        out.pop_back();
    trimInPlace(out);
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

    if (len > 0 && p[len - 1] == 0) --len;
    if (len == 0) return "";

    if (enc == 0 || enc == 3) {
        if (len >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) {
            p += 3;
            len -= 3;
        }
        return cleanMetaText(std::string((const char*)p, len));
    }
    if (enc == 1) {
        bool le = true;
        if (len >= 2 && p[0] == 0xFF && p[1] == 0xFE) { p += 2; len -= 2; le = true; }
        else if (len >= 2 && p[0] == 0xFE && p[1] == 0xFF) { p += 2; len -= 2; le = false; }
        if (len % 2 == 1) --len;
        return utf16ToUtf8(p, len, le);
    }
    if (enc == 2) {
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

// Parser ID3v2 rapido: lee frames de texto del tag (sin mpg123_scan).
static TrackMeta readId3MetaFast(const std::string& path) {
    TrackMeta meta;
    FILE* f = fopen(path.c_str(), "rb");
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
    meta.title  = cleanMetaText(std::move(meta.title));
    meta.artist = cleanMetaText(std::move(meta.artist));
    meta.album  = cleanMetaText(std::move(meta.album));

    if (meta.title.empty())
        meta.title = filenameStem;

    if (iequals(meta.title, filenameStem))
        splitFilenameArtistTitle(filenameStem, meta.artist, meta.title);

    if (meta.artist.empty())
        splitFilenameArtistTitle(filenameStem, meta.artist, meta.title);

    trimInPlace(meta.title);
    trimInPlace(meta.artist);
    trimInPlace(meta.album);

    meta.hasTags = !meta.title.empty() || !meta.artist.empty() || !meta.album.empty();
}

int readTrackDurationSec(const std::string& path) {
    int err = MPG123_OK;
    mpg123_handle* mh = mpg123_new(nullptr, &err);
    if (!mh) return 0;

    if (mpg123_open(mh, path.c_str()) != MPG123_OK) {
        mpg123_delete(mh);
        return 0;
    }

    long rate = 44100;
    int ch = 2, enc = 0;
    if (mpg123_getformat(mh, &rate, &ch, &enc) != MPG123_OK || rate <= 0) {
        mpg123_close(mh);
        mpg123_delete(mh);
        return 0;
    }

    double dur = 0.0;
    off_t lenSamples = mpg123_length(mh);
    if (lenSamples > 0) {
        dur = (double)lenSamples / (double)rate;
    } else {
        struct mpg123_frameinfo fi;
        if (mpg123_info(mh, &fi) == MPG123_OK && fi.bitrate > 0) {
            struct stat st;
            if (stat(path.c_str(), &st) == 0 && st.st_size > 0) {
                double bytesPerSec = (double)fi.bitrate * 1000.0 / 8.0;
                if (bytesPerSec > 0.0)
                    dur = (double)st.st_size / bytesPerSec;
            }
        }
    }

    mpg123_close(mh);
    mpg123_delete(mh);

    if (dur <= 0.0) return 0;
    int sec = (int)(dur + 0.5);
    if (sec > 35999) sec = 35999;
    return sec;
}

TrackMeta readTrackMeta(const std::string& path, bool loadCover) {
    TrackMeta meta = readId3MetaFast(path);

    int err = MPG123_OK;
    mpg123_handle* mh = mpg123_new(nullptr, &err);
    if (!mh) return meta;

    if (loadCover)
        mpg123_param(mh, MPG123_ADD_FLAGS, MPG123_PICTURE, 0.0);

    if (mpg123_open(mh, path.c_str()) != MPG123_OK) {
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
                auto field = [](const char* c, size_t n) {
                    size_t len = 0;
                    while (len < n && c[len] != '\0') ++len;
                    while (len > 0 && c[len - 1] == ' ') --len;
                    return std::string(c, len);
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
    mpg123_delete(mh);
    return meta;
}
