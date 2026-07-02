#pragma once
#include <cstdint>
#include <string>

// UI de "sonando ahora" en la pantalla superior (citro2d).
// La pantalla inferior queda como consola de logs.

struct UiState {
  std::string track, artist, status;
  uint32_t posMs = 0, durMs = 0;
  bool active = false;   // esta consola es el dispositivo activo
  bool paused = false;
};

bool uiInit();   // C3D/C2D + target superior. Llamar tras consoleInit(BOTTOM).
void uiExit();

// Un frame completo (begin/clear/draw/end). Llamar cada vuelta del loop.
void uiDraw(const UiState& s);

// Gestion de caratula: pedir una URL (no bloquea; descarga y decodifica en
// un hilo) y subir a GPU cuando este lista (en el hilo principal).
void uiCoverTick(const std::string& url);
