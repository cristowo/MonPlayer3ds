#include "image_loader.h"
#include <3ds.h>
#include <png.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <vector>
#include <csetjmp>
#include <jpeglib.h>   // libjpeg-turbo (provee JCS_EXT_RGBA y jpeg_mem_src)

// ------------------------------------------------------------------
// Conversion de RGBA lineal -> textura tiled de la PICA200.
//
// El GPU del 3DS guarda las texturas en mosaicos de 8x8 pixeles, y dentro
// de cada mosaico los pixeles siguen un orden Morton (Z-order). Ademas el
// eje Y esta invertido respecto a una imagen normal. Esta funcion hace esa
// reordenacion. El formato de pixel destino es ABGR8 (lo que espera RGBA8).
// ------------------------------------------------------------------

static inline u32 mortonInterleave(u32 x, u32 y) {
    // Entrelaza los 3 bits bajos de x e y (mosaico de 8x8).
    u32 i = (x & 7) | ((y & 7) << 8);
    i = (i ^ (i << 2)) & 0x1313;
    i = (i ^ (i << 1)) & 0x1515;
    i = (i | (i >> 7)) & 0x3F;
    return i;
}

static void linearToTiled(const u32* src, u32* dst,
                          u32 imgW, u32 imgH, u32 texW, u32 texH) {
    for (u32 y = 0; y < imgH; ++y) {
        for (u32 x = 0; x < imgW; ++x) {
            u32 srcIdx = y * imgW + x;

            u32 tileX = x / 8, tileY = y / 8;
            u32 tilesPerRow = texW / 8;
            u32 tileNum = tileY * tilesPerRow + tileX;
            u32 inTile = mortonInterleave(x, y);
            u32 dstIdx = tileNum * 64 + inTile;

            u32 px = src[srcIdx];
            // libpng entrega RGBA en orden de bytes R,G,B,A. C3D_Tex RGBA8
            // espera ABGR en memoria; convertimos.
            u8 r =  px        & 0xFF;
            u8 g = (px >> 8)  & 0xFF;
            u8 b = (px >> 16) & 0xFF;
            u8 a = (px >> 24) & 0xFF;
            dst[dstIdx] = (r << 24) | (g << 16) | (b << 8) | a;
        }
    }
}

static u32 nextPow2(u32 n) {
    if (n < 64) return 64;          // minimo de textura en PICA200
    n--; n|=n>>1; n|=n>>2; n|=n>>4; n|=n>>8; n|=n>>16; n++;
    return n;
}

void LoadedImage::free() {
    if (img.tex) { C3D_TexDelete(img.tex); delete img.tex; img.tex = nullptr; }
    if (img.subtex) { delete (Tex3DS_SubTexture*)img.subtex; img.subtex = nullptr; }
    ok = false;
}

// Construye el C2D_Image a partir de pixeles RGBA lineales ya decodificados.
// nearest=true: muestreo nearest-neighbor (pixeles nitidos al escalar).
static LoadedImage buildImage(const u32* rgba, u32 w, u32 h, bool nearest = false) {
    LoadedImage out;
    u32 texW = nextPow2(w), texH = nextPow2(h);

    C3D_Tex* tex = new C3D_Tex();
    if (!C3D_TexInit(tex, texW, texH, GPU_RGBA8)) { delete tex; return out; }
    GPU_TEXTURE_FILTER_PARAM filt = nearest ? GPU_NEAREST : GPU_LINEAR;
    C3D_TexSetFilter(tex, filt, filt);

    // Buffer tiled temporal.
    std::vector<u32> tiled((size_t)texW * texH, 0);
    linearToTiled(rgba, tiled.data(), w, h, texW, texH);
    C3D_TexUpload(tex, tiled.data());
    C3D_TexFlush(tex);

    Tex3DS_SubTexture* sub = new Tex3DS_SubTexture();
    sub->width  = (u16)w;
    sub->height = (u16)h;
    sub->left   = 0.0f;
    sub->top    = 1.0f;
    sub->right  = (float)w / texW;
    sub->bottom = 1.0f - (float)h / texH;

    out.img.tex = tex;
    out.img.subtex = sub;
    out.ok = true;
    return out;
}

// --- Decodificacion PNG con libpng (desde archivo o memoria) ---

struct MemReader { const unsigned char* data; size_t size; size_t off; };

static void pngMemRead(png_structp png, png_bytep out, png_size_t len) {
    MemReader* r = (MemReader*)png_get_io_ptr(png);
    if (r->off + len > r->size) len = r->size - r->off;
    memcpy(out, r->data + r->off, len);
    r->off += len;
}

// Nucleo comun: recibe un png_struct ya con su fuente de lectura asignada.
static LoadedImage decodeCommon(png_structp png, png_infop info) {
    LoadedImage fail;
    if (setjmp(png_jmpbuf(png))) { png_destroy_read_struct(&png,&info,nullptr); return fail; }

    png_read_info(png, info);
    u32 w = png_get_image_width(png, info);
    u32 h = png_get_image_height(png, info);
    int bitDepth = png_get_bit_depth(png, info);
    int colorType = png_get_color_type(png, info);

    // Normalizar todo a RGBA8.
    if (colorType == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (colorType == PNG_COLOR_TYPE_GRAY && bitDepth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (bitDepth == 16) png_set_strip_16(png);
    if (colorType == PNG_COLOR_TYPE_GRAY || colorType == PNG_COLOR_TYPE_GRAY_ALPHA)
        png_set_gray_to_rgb(png);
    if (colorType == PNG_COLOR_TYPE_RGB || colorType == PNG_COLOR_TYPE_GRAY ||
        colorType == PNG_COLOR_TYPE_PALETTE)
        png_set_filler(png, 0xFF, PNG_FILLER_AFTER);  // alpha opaco
    // Soporte de PNG entrelazado (Adam7): sin esto, las imagenes interlaced
    // se decodifican incompletas/corruptas. Muchos editores guardan asi.
    png_set_interlace_handling(png);
    png_read_update_info(png, info);

    std::vector<u32> pixels((size_t)w * h);
    std::vector<png_bytep> rows(h);
    for (u32 y = 0; y < h; ++y) rows[y] = (png_bytep)&pixels[(size_t)y * w];
    png_read_image(png, rows.data());
    png_destroy_read_struct(&png, &info, nullptr);

    return buildImage(pixels.data(), w, h);
}

LoadedImage loadPngImage(const std::string& path) {
    LoadedImage fail;
    FILE* f = fopen(path.c_str(), "rb");  // v3: sin pathFopen (helper de v2)
    if (!f) return fail;

    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png) { fclose(f); return fail; }
    png_infop info = png_create_info_struct(png);
    if (!info) { png_destroy_read_struct(&png,nullptr,nullptr); fclose(f); return fail; }

    png_init_io(png, f);
    LoadedImage r = decodeCommon(png, info);
    fclose(f);
    return r;
}

LoadedImage loadPngFromMemory(const unsigned char* data, size_t size) {
    LoadedImage fail;
    if (!data || size < 8) return fail;

    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png) return fail;
    png_infop info = png_create_info_struct(png);
    if (!info) { png_destroy_read_struct(&png,nullptr,nullptr); return fail; }

    MemReader reader{ data, size, 0 };
    png_set_read_fn(png, &reader, pngMemRead);
    return decodeCommon(png, info);
}

// --- JPEG (libjpeg-turbo) ---

struct JpegErr { struct jpeg_error_mgr pub; jmp_buf jmp; };
static void jpegOnError(j_common_ptr cinfo) {
    JpegErr* e = (JpegErr*)cinfo->err;
    longjmp(e->jmp, 1);
}

LoadedImage loadJpegFromMemory(const unsigned char* data, size_t size) {
    LoadedImage fail;
    if (!data || size < 4) return fail;

    struct jpeg_decompress_struct cinfo;
    JpegErr jerr;
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = jpegOnError;
    if (setjmp(jerr.jmp)) { jpeg_destroy_decompress(&cinfo); return fail; }

    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, (unsigned char*)data, (unsigned long)size);
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo); return fail;
    }
    cinfo.out_color_space = JCS_EXT_RGBA;   // salida directa a RGBA (turbo)
    jpeg_start_decompress(&cinfo);

    u32 w = cinfo.output_width, h = cinfo.output_height;
    std::vector<u32> pixels((size_t)w * h);
    int rowStride = w * 4;
    while (cinfo.output_scanline < h) {
        u8* rowPtr = (u8*)&pixels[(size_t)cinfo.output_scanline * w];
        jpeg_read_scanlines(&cinfo, &rowPtr, 1);
        (void)rowStride;
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);

    return buildImage(pixels.data(), w, h);
}

LoadedImage loadImageFromMemory(const unsigned char* data, size_t size) {
    if (!data || size < 4) return LoadedImage{};
    // PNG: 89 50 4E 47 ; JPEG: FF D8 FF
    if (data[0]==0x89 && data[1]==0x50 && data[2]==0x4E && data[3]==0x47)
        return loadPngFromMemory(data, size);
    if (data[0]==0xFF && data[1]==0xD8 && data[2]==0xFF)
        return loadJpegFromMemory(data, size);
    return LoadedImage{};   // formato no soportado
}

// ==================================================================
// Carga en dos fases (para hilos)
// ==================================================================

// --- Fase 1: decodificar a pixeles (solo CPU, seguro en hilo de fondo) ---

static DecodedPixels decodeJpegPixels(const unsigned char* data, size_t size,
                                      unsigned targetSize) {
    DecodedPixels out;
    struct jpeg_decompress_struct cinfo;
    JpegErr jerr;
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = jpegOnError;
    if (setjmp(jerr.jmp)) { jpeg_destroy_decompress(&cinfo); return out; }

    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, (unsigned char*)data, (unsigned long)size);
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo); return out;
    }

    // --- ESCALADO FRACCIONAL (el truco de velocidad de 3DShell) ---
    // libjpeg-turbo puede decodificar la imagen ya reducida a 1/2, 1/4 o 1/8
    // de su tamano, lo cual es MUCHISIMO mas rapido en el ARM11 lento de la
    // 3DS. Si la portada es 1000x1000 pero solo la dibujamos a ~120px, no
    // tiene sentido decodificar el millon de pixeles original. Elegimos el
    // mayor denominador (8,4,2,1) que deje la imagen aun >= al tamano destino,
    // para que no se vea pixelada. scale_denom solo admite 1,2,4,8.
    if (targetSize > 0) {
        unsigned full = cinfo.image_width < cinfo.image_height
                        ? cinfo.image_width : cinfo.image_height;
        unsigned denom = 1;
        if      (full >= targetSize * 8) denom = 8;
        else if (full >= targetSize * 4) denom = 4;
        else if (full >= targetSize * 2) denom = 2;
        cinfo.scale_num = 1;
        cinfo.scale_denom = denom;
    }

    cinfo.out_color_space = JCS_EXT_RGBA;
    jpeg_start_decompress(&cinfo);

    // output_width/height ya reflejan el tamano reducido tras el escalado.
    out.w = cinfo.output_width; out.h = cinfo.output_height;
    out.rgba.resize((size_t)out.w * out.h);
    while (cinfo.output_scanline < out.h) {
        u8* rowPtr = (u8*)&out.rgba[(size_t)cinfo.output_scanline * out.w];
        jpeg_read_scanlines(&cinfo, &rowPtr, 1);
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    out.ok = true;
    return out;
}

static DecodedPixels decodePngPixels(const unsigned char* data, size_t size) {
    DecodedPixels out;
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png) return out;
    png_infop info = png_create_info_struct(png);
    if (!info) { png_destroy_read_struct(&png,nullptr,nullptr); return out; }
    if (setjmp(png_jmpbuf(png))) { png_destroy_read_struct(&png,&info,nullptr); return out; }

    MemReader reader{ data, size, 0 };
    png_set_read_fn(png, &reader, pngMemRead);
    png_read_info(png, info);
    u32 w = png_get_image_width(png, info);
    u32 h = png_get_image_height(png, info);
    int bitDepth = png_get_bit_depth(png, info);
    int colorType = png_get_color_type(png, info);
    if (colorType == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (colorType == PNG_COLOR_TYPE_GRAY && bitDepth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (bitDepth == 16) png_set_strip_16(png);
    if (colorType == PNG_COLOR_TYPE_GRAY || colorType == PNG_COLOR_TYPE_GRAY_ALPHA)
        png_set_gray_to_rgb(png);
    if (colorType == PNG_COLOR_TYPE_RGB || colorType == PNG_COLOR_TYPE_GRAY ||
        colorType == PNG_COLOR_TYPE_PALETTE)
        png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
    png_read_update_info(png, info);

    // Limite hardware: PICA200 max 1024x1024. Un PNG mayor agotaria la RAM
    // lineal (ARM11 solo tiene ~64 MB) antes de llegar al tiled-upload.
    if (w == 0 || h == 0 || w > 1024 || h > 1024) {
        png_destroy_read_struct(&png, &info, nullptr);
        return out;
    }

    out.w = w; out.h = h;
    out.rgba.resize((size_t)w * h);
    std::vector<png_bytep> rows(h);
    for (u32 y = 0; y < h; ++y) rows[y] = (png_bytep)&out.rgba[(size_t)y * w];
    png_read_image(png, rows.data());
    png_destroy_read_struct(&png, &info, nullptr);
    out.ok = true;
    return out;
}

DecodedPixels decodeImageToPixels(const unsigned char* data, size_t size,
                                  unsigned targetSize) {
    DecodedPixels out;
    if (!data || size < 4) return out;
    if (data[0]==0x89 && data[1]==0x50 && data[2]==0x4E && data[3]==0x47)
        return decodePngPixels(data, size);   // PNG: sin escalado fraccional
    if (data[0]==0xFF && data[1]==0xD8 && data[2]==0xFF)
        return decodeJpegPixels(data, size, targetSize);  // JPEG: con escalado
    return out;
}

// --- Fase 2: subir pixeles a GPU (hilo principal) ---

LoadedImage uploadPixelsToGpu(const DecodedPixels& px, bool nearestFilter) {
    if (!px.ok || px.rgba.empty()) return LoadedImage{};
    return buildImage(px.rgba.data(), px.w, px.h, nearestFilter);
}

// --- Reduccion por promedio de areas (box filter) ---
// Cada pixel destino promedia el bloque de pixeles fuente que cubre, asi la
// miniatura conserva el color "real" de la zona (point-sampling meteria ruido).
void downscalePixels(DecodedPixels& px, unsigned targetSize) {
    if (!px.ok || px.rgba.empty() || targetSize == 0) return;
    unsigned maxSide = px.w > px.h ? px.w : px.h;
    if (maxSide <= targetSize) return;   // ya es igual o mas pequena

    float f = (float)targetSize / (float)maxSide;
    unsigned ow = (unsigned)(px.w * f + 0.5f); if (ow == 0) ow = 1;
    unsigned oh = (unsigned)(px.h * f + 0.5f); if (oh == 0) oh = 1;

    std::vector<u32> out((size_t)ow * oh);
    for (unsigned dy = 0; dy < oh; ++dy) {
        unsigned y0 = dy * px.h / oh;
        unsigned y1 = (dy + 1) * px.h / oh; if (y1 <= y0) y1 = y0 + 1;
        for (unsigned dx = 0; dx < ow; ++dx) {
            unsigned x0 = dx * px.w / ow;
            unsigned x1 = (dx + 1) * px.w / ow; if (x1 <= x0) x1 = x0 + 1;
            u32 rs = 0, gs = 0, bs = 0, as = 0, n = 0;
            for (unsigned sy = y0; sy < y1; ++sy)
                for (unsigned sx = x0; sx < x1; ++sx) {
                    u32 p = px.rgba[(size_t)sy * px.w + sx];
                    rs +=  p        & 0xFF;
                    gs += (p >> 8)  & 0xFF;
                    bs += (p >> 16) & 0xFF;
                    as += (p >> 24) & 0xFF;
                    ++n;
                }
            out[(size_t)dy * ow + dx] =
                (rs/n) | ((gs/n) << 8) | ((bs/n) << 16) | ((as/n) << 24);
        }
    }
    px.rgba.swap(out);
    px.w = ow;
    px.h = oh;
}

static bool insideRoundRect(float x, float y, float w, float h, float rad) {
    if (x < 0.f || y < 0.f || x >= w || y >= h) return false;
    if (rad <= 0.f) return true;
    if (rad > w * 0.5f) rad = w * 0.5f;
    if (rad > h * 0.5f) rad = h * 0.5f;

    if (x >= rad && x < w - rad) return true;
    if (y >= rad && y < h - rad) return true;

    if (x < rad && y < rad) {
        float dx = rad - x, dy = rad - y;
        return dx * dx + dy * dy <= rad * rad;
    }
    if (x >= w - rad && y < rad) {
        float dx = x - (w - rad), dy = rad - y;
        return dx * dx + dy * dy <= rad * rad;
    }
    if (x < rad && y >= h - rad) {
        float dx = rad - x, dy = y - (h - rad);
        return dx * dx + dy * dy <= rad * rad;
    }
    float dx = x - (w - rad), dy = y - (h - rad);
    return dx * dx + dy * dy <= rad * rad;
}

void applyRoundCornerMask(DecodedPixels& px, float cornerRadiusPx) {
    if (!px.ok || px.rgba.empty() || cornerRadiusPx <= 0.f) return;
    const float w = (float)px.w;
    const float h = (float)px.h;
    for (u32 y = 0; y < px.h; ++y) {
        for (u32 x = 0; x < px.w; ++x) {
            if (insideRoundRect((float)x + 0.5f, (float)y + 0.5f, w, h, cornerRadiusPx))
                continue;
            u32& p = px.rgba[(size_t)y * px.w + x];
            p &= 0x00FFFFFFu;
        }
    }
}
