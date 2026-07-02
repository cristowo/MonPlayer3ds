#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <CentralAudioBuffer.h>
#include <SpircHandler.h>

#include "ndsp_sink.h"

// Puente cspot -> NDSP (equivalente 3DS del CliPlayer del target cli):
// TrackPlayer escribe PCM en un CentralAudioBuffer y un hilo lector lo
// vuelca al sink, notificando a Spirc los cambios de pista.
class SpotifyPlayer {
 public:
  SpotifyPlayer(std::shared_ptr<cspot::SpircHandler> handler);
  ~SpotifyPlayer();

  // Ultimo TRACK_INFO recibido. El hilo de eventos escribe y el principal
  // lee: snapshot bajo mutex (los strings sin proteger corrompian heap).
  struct TrackMeta {
    std::string name, artist, imageUrl;
  };
  TrackMeta meta() {
    std::scoped_lock lk(metaMu_);
    return meta_;
  }
  std::atomic<bool> trackChanged{false};
  std::atomic<uint32_t> durationMs{0};

  // Posicion aproximada de reproduccion (PCM contabilizado + seeks).
  uint32_t positionMs() const {
    return (uint32_t)(baseMs_ + samplesFed_ * 1000ULL / 44100);
  }

  bool paused() const { return userPaused_.load(); }
  void pauseToggle() { handler_->setPause(!userPaused_); }
  void next() { handler_->nextSong(); }
  void prev() { handler_->previousSong(); }
  void toggleShuffle() { handler_->setShuffle(!handler_->getShuffle()); }
  void toggleRepeat() { handler_->setRepeat(!handler_->getRepeat()); }
  bool shuffleOn() { return handler_->getShuffle(); }
  bool repeatOn() { return handler_->getRepeat(); }

  // Roba la reproduccion del dispositivo activo (movil). false si aun no
  // se ha visto musica sonando en otro dispositivo.
  bool takeover() { return handler_->takeoverPlayback(); }
  // true una vez que esta consola es el dispositivo activo.
  std::atomic<bool> active{false};

 private:
  void runTask();

  std::shared_ptr<cspot::SpircHandler> handler_;
  std::shared_ptr<bell::CentralAudioBuffer> buffer_;
  NdspSink sink_;
  std::thread thread_;
  std::atomic<bool> running_{true};
  std::atomic<bool> userPaused_{false};  // pausa pedida desde la app
  std::atomic<bool> warming_{false};     // esperando primeros chunks de pista
  std::atomic<bool> playlistEnd_{false};
  std::atomic<uint64_t> baseMs_{0};       // posicion base (seek)
  std::atomic<uint64_t> samplesFed_{0};   // samples desde baseMs_
  std::mutex metaMu_;
  TrackMeta meta_;
};
