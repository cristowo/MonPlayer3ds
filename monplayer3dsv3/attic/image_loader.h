#pragma once
#include <citro2d.h>
#include <string>
#include <vector>
#include <cstdint>

// Carga un PNG de la SD a una textura GPU lista para dibujar con citro2d.
//
// La PICA200 usa texturas en formato "tiled" (bloques de 8x8 reordenados
// en Z-order Morton) y dimensiones potencia de dos. Este cargador:
//   1. Lee el PNG a RGBA8 lineal con libpng.
//   2. Crea un C3D_Tex con lado potencia de dos (>= tamano de la imagen).
//   3. Reordena los pixeles al patron tiled y los sube a la GPU.
//
// Pensado para iconos de playlist (icon.png 128x128) y caratulas de MP3.

struct LoadedImage {
    C2D_Image img{};
    bool ok = false;

    // Libera la textura. Llamar cuando ya no se use para no fugar memoria.
    void free();
};

// Carga desde un archivo PNG en la SD (ej: "sdmc:/.../icon.png").
LoadedImage loadPngImage(const std::string& path);

// Carga desde un buffer PNG en memoria (ej: caratula embebida en ID3).
LoadedImage loadPngFromMemory(const unsigned char* data, size_t size);

// Carga desde un buffer JPEG en memoria (caratulas APIC suelen ser JPEG).
LoadedImage loadJpegFromMemory(const unsigned char* data, size_t size);

// Detecta PNG vs JPEG por los bytes magicos y delega al decoder correcto.
// Util para caratulas embebidas, cuyo formato no se conoce de antemano.
LoadedImage loadImageFromMemory(const unsigned char* data, size_t size);

// --- Carga en dos fases (para no bloquear el hilo principal) ---
//
// Subir una textura a la GPU (C3D_TexUpload) DEBE hacerse en el hilo
// principal. Pero decodificar la imagen a pixeles (lo lento) puede hacerse
// en un hilo de fondo. Por eso separamos:
//
//   1. decodeImageToPixels(...)  -> corre en el hilo de fondo. Solo CPU,
//      no toca la GPU. Devuelve pixeles RGBA en memoria.
//   2. uploadPixelsToGpu(...)    -> corre en el hilo principal. Sube esos
//      pixeles a una textura y devuelve un LoadedImage listo para dibujar.

struct DecodedPixels {
    std::vector<uint32_t> rgba;   // pixeles RGBA lineales
    uint32_t w = 0, h = 0;
    bool ok = false;
};

// Fase 1 (hilo de fondo): decodifica PNG/JPEG en memoria a pixeles RGBA.
// targetSize es el tamano (px) al que se mostrara: para JPEG se usa para
// decodificar ya reducido (1/2, 1/4, 1/8) y ganar mucha velocidad. Pasa 0
// para decodificar a tamano completo.
DecodedPixels decodeImageToPixels(const unsigned char* data, size_t size,
                                  unsigned targetSize = 0);

// Fase 2 (hilo principal): sube los pixeles a una textura GPU.
// nearestFilter=true dibuja con muestreo nearest-neighbor (sin suavizado):
// al escalar una imagen pequena se ven los pixeles nitidos (estilo pixel art).
LoadedImage uploadPixelsToGpu(const DecodedPixels& px, bool nearestFilter = false);

// Reduce la imagen a targetSize px (lado mayor) promediando areas (box
// filter). Para el modo "caratula pixelada": reducir aqui y escalar luego
// en GPU con nearest da pixeles limpios y sin ruido.
void downscalePixels(DecodedPixels& px, unsigned targetSize);

// Recorta esquinas con radio en pixeles (alpha=0 fuera del rect redondeado).
void applyRoundCornerMask(DecodedPixels& px, float cornerRadiusPx);
