#pragma once
#include <atomic>
#include <memory>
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

  // Ultimo TRACK_INFO recibido (para la UI); vacio si aun no hay pista.
  std::string trackName, trackArtist;
  std::atomic<bool> trackChanged{false};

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
};
