#include "ctru_compat.h"

#include <citro2d.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <thread>

#include <HTTPClient.h>

#include "image_loader.h"
#include "ui.h"

// ---------------------------------------------------------------------------
// Estilo (paleta v2: marco #49494D, acento verde Spotify)
// ---------------------------------------------------------------------------
static const u32 kBg       = C2D_Color32(18, 18, 18, 255);
static const u32 kFrame    = C2D_Color32(0x49, 0x49, 0x4D, 255);
static const u32 kBlack    = C2D_Color32(0, 0, 0, 255);
static const u32 kText     = C2D_Color32(240, 240, 240, 255);
static const u32 kTextDim  = C2D_Color32(160, 160, 160, 255);
static const u32 kBarBg    = C2D_Color32(60, 60, 60, 255);
static const u32 kAccent   = C2D_Color32(0x1D, 0xB9, 0x54, 255);

static C3D_RenderTarget* topTarget;
static C2D_TextBuf textBuf;

// --- caratula ---
static std::string coverShown, coverLoading;
static std::atomic<bool> coverBusy{false}, coverReady{false};
static std::atomic<bool> coverFailed{false};
static DecodedPixels coverPix;
static std::mutex coverMu;   // protege coverPix entre hilo y main
static LoadedImage cover;

bool uiInit() {
  C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
  C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
  C2D_Prepare();
  topTarget = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
  textBuf = C2D_TextBufNew(1024);
  return topTarget && textBuf;
}

void uiExit() {
  cover.free();
  C2D_TextBufDelete(textBuf);
  C2D_Fini();
  C3D_Fini();
}

// Dibuja texto recortado a maxW (le va quitando chars y pone "..." si no cabe)
static void drawText(const std::string& s, float x, float y, float scale,
                     u32 color, float maxW) {
  if (s.empty()) return;
  std::string shown = s;
  C2D_Text t;
  for (;;) {
    C2D_TextBufClear(textBuf);
    C2D_TextParse(&t, textBuf, shown.c_str());
    C2D_TextOptimize(&t);
    float w, h;
    C2D_TextGetDimensions(&t, scale, scale, &w, &h);
    if (w <= maxW || shown.size() <= 4) break;
    shown = shown.substr(0, shown.size() - 4) + "...";
  }
  C2D_DrawText(&t, C2D_WithColor, x, y, 0.5f, scale, scale, color);
}

static std::string fmtTime(uint32_t ms) {
  char b[16];
  snprintf(b, sizeof(b), "%u:%02u", (unsigned)(ms / 60000),
           (unsigned)((ms / 1000) % 60));
  return b;
}

void uiDraw(const UiState& s) {
  C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
  C2D_TargetClear(topTarget, kBg);
  C2D_SceneBegin(topTarget);

  // Caratula 140x140 en (28,44) con marco 3px estilo v2
  const float cx = 28, cy = 44, cs = 140;
  C2D_DrawRectSolid(cx - 3, cy - 3, 0, cs + 6, cs + 6, kFrame);
  C2D_DrawRectSolid(cx, cy, 0, cs, cs, kBlack);
  if (cover.ok) {
    float sc = cs / cover.img.subtex->width;
    C2D_DrawImageAt(cover.img, cx, cy, 0.4f, nullptr, sc, sc);
  }

  // Titulo y artista a la derecha de la caratula
  drawText(s.track.empty() ? "---" : s.track, 190, 70, 0.62f, kText, 194);
  drawText(s.artist, 190, 96, 0.5f, kTextDim, 194);

  // Estado
  drawText(s.status, 190, 128, 0.45f, s.active ? kAccent : kTextDim, 194);

  // Barra de progreso
  const float bx = 190, by = 170, bw = 194, bh = 5;
  C2D_DrawRectSolid(bx, by, 0, bw, bh, kBarBg);
  if (s.durMs > 0) {
    float frac = s.posMs >= s.durMs ? 1.0f : (float)s.posMs / s.durMs;
    C2D_DrawRectSolid(bx, by, 0, bw * frac, bh, kAccent);
  }
  drawText(fmtTime(s.posMs), bx, by + 10, 0.42f, kTextDim, 60);
  if (s.durMs > 0) {
    std::string d = fmtTime(s.durMs);
    drawText(d, bx + bw - 30, by + 10, 0.42f, kTextDim, 60);
  }

  // Cabecera y ayuda de botones
  drawText("MonPlayer 3DS", 28, 12, 0.55f, kAccent, 200);
  drawText(s.paused ? "A: reanudar   L/R: pista   START: salir"
                    : "A: pausa   L/R: pista   START: salir",
           28, 216, 0.42f, kTextDim, 360);

  C3D_FrameEnd(0);
}

// ---------------------------------------------------------------------------
// Caratula: descarga+decodifica en hilo, sube a GPU en el main
// ---------------------------------------------------------------------------
void uiCoverTick(const std::string& url) {
  if (!url.empty() && url != coverShown && url != coverLoading &&
      !coverBusy.load()) {
    coverBusy = true;
    coverLoading = url;
    std::thread([url] {
      try {
        auto resp = bell::HTTPClient::get(url);
        auto body = resp->bytes();
        DecodedPixels px = decodeImageToPixels(body.data(), body.size(), 140);
        applyRoundCornerMask(px, 8.0f);
        {
          std::scoped_lock lk(coverMu);
          coverPix = std::move(px);
        }
        coverReady = true;
      } catch (...) {
        // sin caratula; el hilo principal limpia el estado (tocar los
        // strings desde aqui era una carrera con uiCoverTick)
        coverFailed = true;
      }
    }).detach();
  }

  if (coverFailed.exchange(false)) {
    coverLoading.clear();
    coverBusy = false;
  }

  if (coverReady.exchange(false)) {
    std::scoped_lock lk(coverMu);
    cover.free();
    cover = uploadPixelsToGpu(coverPix);
    coverPix = DecodedPixels{};
    coverShown = coverLoading;
    coverBusy = false;
  }
}
