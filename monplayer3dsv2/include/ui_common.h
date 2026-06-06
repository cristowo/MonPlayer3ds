#pragma once
#include <citro2d.h>
#include <string>
#include "theme.h"
#include "image_loader.h"

// Utilidades de dibujo compartidas por el tema por defecto (sin alloc en frame).

float uiClampf(float v, float lo, float hi);

// Interpolacion suave 0..1 (smoothstep).
float uiSmoothstep(float t);

// Formato m:ss (buffer minimo 12 bytes).
void uiFormatTime(char* buf, size_t bufsz, double seconds);

// Coordenada alineada a pixel (evita recorte de glifos en citro2d).
float uiSnapCoord(float v);

// Parseo de texto para citro2d (evita ultimo glifo cortado / buffer lleno).
bool uiParseText(C2D_Text* text, C2D_TextBuf buf, const std::string& str);

// Dibuja una linea con coordenadas en pixel entero + 0.5.
void uiDrawTextLine(C2D_TextBuf buf, const std::string& text,
                    float x, float y, float z, float scale, u32 color);

// Texto estatico truncado con "..." si no cabe en maxWidth (sin scroll).
// z por defecto 0.5f; usar un valor mayor para dibujar encima de overlays.
void uiDrawTextEllipsis(C2D_TextBuf buf, const std::string& text,
                        float x, float y, float maxWidth, float scale, u32 color,
                        float z = 0.5f);

// Animacion panel playlists: primero iconos, luego ancho de columna.
void uiPlaylistPanelLayout(float anim, float& widthT, float& iconT);

// Rectangulo con esquinas redondeadas (aproximacion por rectas + esquinas).
void uiDrawRoundRect(float x, float y, float z, float w, float h,
                    float r, u32 fill, u32 border);

// Texto con marquesina horizontal continua si excede maxWidth.
void uiDrawMarquee(C2D_TextBuf buf, const std::string& text,
                   float x, float y, float maxWidth, float scale,
                   u32 color, float clockSec, float speedPxSec = 36.0f);

// Scissor para pantalla superior (400x240) o inferior (320x240).
// Llama C2D_Flush internamente antes de cambiar el estado GPU.
void uiTopScissor(float x, float y, float w, float h);
void uiBotScissor(float x, float y, float w, float h);
void uiClearScissor();

// Dibuja imagen manteniendo aspecto dentro de un cuadrado (letterbox).
void uiDrawImageAspect(const LoadedImage& img, float x, float y, float z,
                       float boxSize);

// Placeholder de caratula / icono (cuadrado redondeado + simbolo nota).
void uiDrawCoverPlaceholder(float x, float y, float z, float size,
                            u32 bg, u32 accent);

// Rectangulo redondeado con relleno y borde grueso (estilo selector de playlists).
void uiDrawRoundRectBorder(float x, float y, float z, float w, float h, float r,
                           u32 fillCol, u32 borderCol, float borderW);

// Icono estilo rejilla: marco (relleno) + contorno (linea). totalPad = distancia
// contorno->imagen; borderLineW = grosor del contorno. frameFill/frameBord
// permiten personalizar los colores (por defecto negro + #49494D).
void uiDrawGridTile(const LoadedImage& img, float x, float y, float z,
                    float size, float radius, u32 placeholderBg,
                    float totalPad, float borderLineW,
                    u32 frameFill = 0xFF000000, u32 frameBord = 0xFF4D4949);
