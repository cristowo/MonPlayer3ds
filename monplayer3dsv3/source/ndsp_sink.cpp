#include "ndsp_sink.h"

#include <cstring>

bool NdspSink::init() {
  if (ndspInit() != 0) return false;
  ndspSetOutputMode(NDSP_OUTPUT_STEREO);
  ndspChnReset(kChannel);
  ndspChnSetInterp(kChannel, NDSP_INTERP_LINEAR);
  ndspChnSetRate(kChannel, 44100.0f);
  ndspChnSetFormat(kChannel, NDSP_FORMAT_STEREO_PCM16);
  setVolume(1.0f);

  mem_ = (uint8_t*)linearAlloc(kBufs * kBufBytes);
  if (!mem_) {
    ndspExit();
    return false;
  }
  for (int i = 0; i < kBufs; i++) {
    bufs_[i].data_vaddr = mem_ + i * kBufBytes;
    bufs_[i].status = NDSP_WBUF_DONE;
  }
  inited_ = true;
  return true;
}

void NdspSink::exit() {
  if (!inited_) return;
  ndspChnWaveBufClear(kChannel);
  ndspExit();
  linearFree(mem_);
  mem_ = nullptr;
  inited_ = false;
}

void NdspSink::feed(const uint8_t* data, size_t bytes) {
  while (bytes > 0) {
    ndspWaveBuf* wb = &bufs_[next_];
    while (wb->status != NDSP_WBUF_DONE && wb->status != NDSP_WBUF_FREE)
      svcSleepThread(3 * 1000 * 1000);  // 3 ms

    size_t n = bytes < kBufBytes ? bytes : kBufBytes;
    uint8_t* dst = mem_ + next_ * kBufBytes;
    memcpy(dst, data, n);
    DSP_FlushDataCache(dst, n);

    wb->nsamples = n / 4;  // estereo s16 = 4 bytes por sample
    ndspChnWaveBufAdd(kChannel, wb);

    data += n;
    bytes -= n;
    next_ = (next_ + 1) % kBufs;
  }
}

void NdspSink::setVolume(float v) {
  float mix[12] = {};
  mix[0] = mix[1] = v;
  ndspChnSetMix(kChannel, mix);
}
