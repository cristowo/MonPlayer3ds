#include "zeroconf.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include <LoginBlob.h>

// ---------------------------------------------------------------------------
// Constantes mDNS / nombres
// ---------------------------------------------------------------------------
static const char* kServiceName = "_spotify-connect._tcp.local";
static const char* kHostName    = "monplayer3ds.local";
static const char* kMdnsAddr    = "224.0.0.251";
static constexpr uint16_t kMdnsPort = 5353;

// ---------------------------------------------------------------------------
// Escritura de paquetes DNS (sin compresion de nombres: es legal y simple)
// ---------------------------------------------------------------------------
static void wU16(std::vector<uint8_t>& p, uint16_t v) {
  p.push_back(v >> 8);
  p.push_back(v & 0xff);
}
static void wU32(std::vector<uint8_t>& p, uint32_t v) {
  wU16(p, v >> 16);
  wU16(p, v & 0xffff);
}
static void wName(std::vector<uint8_t>& p, const std::string& name) {
  size_t i = 0;
  while (i < name.size()) {
    size_t dot = name.find('.', i);
    if (dot == std::string::npos) dot = name.size();
    p.push_back((uint8_t)(dot - i));
    p.insert(p.end(), name.begin() + i, name.begin() + dot);
    i = dot + 1;
  }
  p.push_back(0);
}
// Cabecera de registro; devuelve la posicion donde parchear RDLENGTH.
static size_t wRecordHead(std::vector<uint8_t>& p, const std::string& name,
                          uint16_t type, uint16_t clazz, uint32_t ttl) {
  wName(p, name);
  wU16(p, type);
  wU16(p, clazz);
  wU32(p, ttl);
  wU16(p, 0);
  return p.size() - 2;
}
static void patchLen(std::vector<uint8_t>& p, size_t lenPos) {
  uint16_t len = (uint16_t)(p.size() - lenPos - 2);
  p[lenPos] = len >> 8;
  p[lenPos + 1] = len & 0xff;
}

// Lectura de un nombre DNS (soporta punteros de compresion en las queries).
static bool rName(const uint8_t* b, size_t len, size_t& off, std::string& out) {
  size_t pos = off;
  bool jumped = false;
  int hops = 0;
  out.clear();
  while (true) {
    if (pos >= len) return false;
    uint8_t l = b[pos];
    if ((l & 0xC0) == 0xC0) {
      if (pos + 1 >= len || ++hops > 8) return false;
      size_t ptr = ((size_t)(l & 0x3F) << 8) | b[pos + 1];
      if (!jumped) off = pos + 2;
      pos = ptr;
      jumped = true;
      continue;
    }
    pos++;
    if (l == 0) break;
    if (pos + l > len) return false;
    if (!out.empty()) out += '.';
    out.append((const char*)b + pos, l);
    pos += l;
  }
  if (!jumped) off = pos;
  return true;
}

static bool iequals(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); i++)
    if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return false;
  return true;
}

// ---------------------------------------------------------------------------
// URL-decode + parseo de form-urlencoded (para el POST de credenciales)
// ---------------------------------------------------------------------------
static std::string urlDecode(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '+') {
      out += ' ';
    } else if (s[i] == '%' && i + 2 < s.size()) {
      char hex[3] = {s[i + 1], s[i + 2], 0};
      out += (char)strtol(hex, nullptr, 16);
      i += 2;
    } else {
      out += s[i];
    }
  }
  return out;
}

static std::map<std::string, std::string> parseForm(const std::string& body) {
  std::map<std::string, std::string> out;
  size_t i = 0;
  while (i < body.size()) {
    size_t amp = body.find('&', i);
    if (amp == std::string::npos) amp = body.size();
    size_t eq = body.find('=', i);
    if (eq != std::string::npos && eq < amp)
      out[urlDecode(body.substr(i, eq - i))] =
          urlDecode(body.substr(eq + 1, amp - eq - 1));
    i = amp + 1;
  }
  return out;
}

// ---------------------------------------------------------------------------
// ZeroconfServer
// ---------------------------------------------------------------------------
bool ZeroconfServer::start(cspot::LoginBlob* blob, std::function<void()> onAuth) {
  blob_ = blob;
  onAuth_ = std::move(onAuth);

  // --- socket mDNS ---
  mdnsSock_ = socket(AF_INET, SOCK_DGRAM, 0);
  if (mdnsSock_ < 0) return false;

  int yes = 1;
  setsockopt(mdnsSock_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(kMdnsPort);
  addr.sin_addr.s_addr = INADDR_ANY;
  if (bind(mdnsSock_, (sockaddr*)&addr, sizeof(addr)) < 0) {
    close(mdnsSock_);
    mdnsSock_ = -1;
    return false;
  }

  ip_mreq mreq{};
  mreq.imr_multiaddr.s_addr = inet_addr(kMdnsAddr);
  mreq.imr_interface.s_addr = gethostid();
  multicastOk = setsockopt(mdnsSock_, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq,
                           sizeof(mreq)) == 0;

  // --- socket HTTP ---
  httpSock_ = socket(AF_INET, SOCK_STREAM, 0);
  if (httpSock_ < 0) return false;
  setsockopt(httpSock_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
  sockaddr_in haddr{};
  haddr.sin_family = AF_INET;
  haddr.sin_port = htons(kHttpPort);
  haddr.sin_addr.s_addr = INADDR_ANY;
  if (bind(httpSock_, (sockaddr*)&haddr, sizeof(haddr)) < 0 ||
      listen(httpSock_, 2) < 0)
    return false;

  running_ = true;
  mdnsThread_ = std::thread(&ZeroconfServer::mdnsLoop, this);
  httpThread_ = std::thread(&ZeroconfServer::httpLoop, this);
  return true;
}

void ZeroconfServer::stop() {
  running_ = false;
  if (mdnsThread_.joinable()) mdnsThread_.join();
  if (httpThread_.joinable()) httpThread_.join();
  if (mdnsSock_ >= 0) close(mdnsSock_);
  if (httpSock_ >= 0) close(httpSock_);
  mdnsSock_ = httpSock_ = -1;
}

// Anuncio mDNS completo: PTR + SRV + TXT + A. Se manda como respuesta a
// queries y tambien periodicamente sin solicitar (plan B si el join
// multicast de SOC no funciona: los stacks mDNS cachean anuncios).
void ZeroconfServer::sendAnnounce() {
  std::string instance = blob_->getDeviceName() + "." + kServiceName;

  std::vector<uint8_t> p;
  wU16(p, 0);       // ID
  wU16(p, 0x8400);  // respuesta, autoritativa
  wU16(p, 0);       // QD
  wU16(p, 4);       // AN: PTR+SRV+TXT+A
  wU16(p, 0);       // NS
  wU16(p, 0);       // AR

  // PTR: servicio -> instancia
  size_t lp = wRecordHead(p, kServiceName, 12, 0x0001, 120);
  wName(p, instance);
  patchLen(p, lp);

  // SRV: instancia -> host:puerto  (0x8001 = clase IN + cache flush)
  lp = wRecordHead(p, instance, 33, 0x8001, 120);
  wU16(p, 0);  // prioridad
  wU16(p, 0);  // peso
  wU16(p, kHttpPort);
  wName(p, kHostName);
  patchLen(p, lp);

  // TXT de Spotify Connect
  lp = wRecordHead(p, instance, 16, 0x8001, 4500);
  for (const char* txt : {"VERSION=1.0", "CPath=/spotify_info", "Stack=SP"}) {
    p.push_back((uint8_t)strlen(txt));
    p.insert(p.end(), txt, txt + strlen(txt));
  }
  patchLen(p, lp);

  // A: host -> IP de la consola
  lp = wRecordHead(p, kHostName, 1, 0x8001, 120);
  uint32_t ip = gethostid();  // ya en orden de red
  p.insert(p.end(), (uint8_t*)&ip, (uint8_t*)&ip + 4);
  patchLen(p, lp);

  sockaddr_in dst{};
  dst.sin_family = AF_INET;
  dst.sin_port = htons(kMdnsPort);
  dst.sin_addr.s_addr = inet_addr(kMdnsAddr);
  sendto(mdnsSock_, p.data(), p.size(), 0, (sockaddr*)&dst, sizeof(dst));
}

void ZeroconfServer::mdnsLoop() {
  sendAnnounce();  // anuncio inicial

  uint8_t buf[1500];
  int idleTicks = 0;
  while (running_) {
    fd_set rd;
    FD_ZERO(&rd);
    FD_SET(mdnsSock_, &rd);
    timeval tv{1, 0};
    int n = select(mdnsSock_ + 1, &rd, nullptr, nullptr, &tv);
    if (n <= 0) {
      // ponytail: anuncio cada 15s sin que pregunten; suficiente para que
      // el movil nos vea aunque SOC no entregue las queries multicast.
      if (++idleTicks >= 15) {
        sendAnnounce();
        idleTicks = 0;
      }
      continue;
    }

    sockaddr_in src{};
    socklen_t slen = sizeof(src);
    ssize_t len = recvfrom(mdnsSock_, buf, sizeof(buf), 0, (sockaddr*)&src, &slen);
    if (len < 12) continue;

    uint16_t flags = (buf[2] << 8) | buf[3];
    if (flags & 0x8000) continue;  // es una respuesta (p.ej. la nuestra)

    uint16_t qd = (buf[4] << 8) | buf[5];
    size_t off = 12;
    std::string qname;
    std::string instance = blob_->getDeviceName() + "." + kServiceName;
    for (uint16_t q = 0; q < qd; q++) {
      if (!rName(buf, len, off, qname)) break;
      off += 4;  // qtype + qclass
      if (iequals(qname, kServiceName) || iequals(qname, instance) ||
          iequals(qname, kHostName)) {
        sendAnnounce();
        break;
      }
    }
  }
}

// ---------------------------------------------------------------------------
// HTTP: solo lo que usa la app de Spotify (getInfo / addUser)
// ---------------------------------------------------------------------------
static void sendHttp(int fd, const std::string& body,
                     const char* status = "200 OK") {
  char head[160];
  int hn = snprintf(head, sizeof(head),
                    "HTTP/1.1 %s\r\nContent-Type: application/json\r\n"
                    "Content-Length: %u\r\nConnection: close\r\n\r\n",
                    status, (unsigned)body.size());
  send(fd, head, hn, 0);
  send(fd, body.data(), body.size(), 0);
}

void ZeroconfServer::httpLoop() {
  while (running_) {
    fd_set rd;
    FD_ZERO(&rd);
    FD_SET(httpSock_, &rd);
    timeval tv{1, 0};
    if (select(httpSock_ + 1, &rd, nullptr, nullptr, &tv) <= 0) continue;

    int fd = accept(httpSock_, nullptr, nullptr);
    if (fd < 0) continue;

    // Lee cabeceras (+ lo que llegue del body en el mismo read)
    std::string req;
    char buf[2048];
    size_t headEnd = std::string::npos;
    while (req.size() < 32768) {
      ssize_t n = recv(fd, buf, sizeof(buf), 0);
      if (n <= 0) break;
      req.append(buf, n);
      headEnd = req.find("\r\n\r\n");
      if (headEnd != std::string::npos) break;
    }
    if (headEnd == std::string::npos) {
      close(fd);
      continue;
    }

    // Content-Length y resto del body
    size_t contentLen = 0;
    {
      std::string lower = req.substr(0, headEnd);
      for (auto& c : lower) c = tolower((unsigned char)c);
      size_t cl = lower.find("content-length:");
      if (cl != std::string::npos) contentLen = strtoul(req.c_str() + cl + 15, nullptr, 10);
    }
    std::string body = req.substr(headEnd + 4);
    while (body.size() < contentLen) {
      ssize_t n = recv(fd, buf, sizeof(buf), 0);
      if (n <= 0) break;
      body.append(buf, n);
    }

    bool isPost = req.rfind("POST", 0) == 0;
    bool isInfo = req.find(" /spotify_info") != std::string::npos ||
                  req.find(" /spotify_info?") != std::string::npos;

    if (!isInfo) {
      sendHttp(fd, "{}", "404 Not Found");
    } else if (!isPost) {
      sendHttp(fd, blob_->buildZeroconfInfo());
    } else {
      auto params = parseForm(body);
      blob_->loadZeroconfQuery(params);
      sendHttp(fd, "{\"status\":101,\"spotifyError\":0,\"statusString\":\"ERROR-OK\"}");
      if (onAuth_) onAuth_();
    }
    close(fd);
  }
}
