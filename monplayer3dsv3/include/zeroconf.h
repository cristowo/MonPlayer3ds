#pragma once
#include <atomic>
#include <functional>
#include <thread>

namespace cspot { class LoginBlob; }

// Zeroconf de Spotify Connect para 3DS: responder mDNS + mini servidor HTTP.
// Sustituye a avahi/mdnssvc/civetweb de bell, que no compilan en libctru.
//
// El telefono (misma WiFi) descubre "_spotify-connect._tcp.local" por mDNS,
// hace GET /spotify_info (devuelve blob->buildZeroconfInfo()) y al elegir el
// dispositivo hace POST /spotify_info con las credenciales; se cargan en el
// blob con loadZeroconfQuery() y se dispara onAuth.
class ZeroconfServer {
 public:
  bool start(cspot::LoginBlob* blob, std::function<void()> onAuth);
  void stop();

  // Diagnostico: si el join multicast (IP_ADD_MEMBERSHIP) funciono en SOC.
  // Si no, quedan los anuncios periodicos no solicitados como plan B.
  bool multicastOk = false;

  static constexpr int kHttpPort = 7864;

 private:
  void mdnsLoop();
  void httpLoop();
  void sendAnnounce();

  cspot::LoginBlob* blob_ = nullptr;
  std::function<void()> onAuth_;
  std::atomic<bool> running_{false};
  int mdnsSock_ = -1;
  int httpSock_ = -1;
  std::thread mdnsThread_, httpThread_;
};
