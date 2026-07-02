#pragma once
#include "ctru_compat.h"
#include <cstddef>
#include <cstdint>

// Sink PCM minimo sobre NDSP: 44.1kHz estereo s16, que es exactamente lo
// que entrega cspot. feed() bloquea cuando los wave buffers estan llenos;
// esa contrapresion es la que espera el hilo lector del player.
class NdspSink {
 public:
  bool init();
  void exit();
  void feed(const uint8_t* data, size_t bytes);
  void setVolume(float v);  // 0..1

 private:
  static constexpr int kChannel = 0;
  static constexpr int kBufs = 4;
  static constexpr size_t kBufBytes = 16 * 1024;  // ~93 ms por buffer

  ndspWaveBuf bufs_[kBufs] = {};
  uint8_t* mem_ = nullptr;  // linearAlloc, kBufs * kBufBytes
  int next_ = 0;
  bool inited_ = false;
};
