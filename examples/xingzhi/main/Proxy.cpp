#include "Proxy.hpp"
#include "../../../components/live_esp32/api_endpoint.hpp"
#include "../../../components/live_esp32/https_transport.hpp"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "mbedtls/base64.h"
#include <algorithm>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <new>
#include <unistd.h>

namespace proxy {
namespace {
const cJSON *settings;
const char *field(const cJSON *o, const char *key) {
  auto v = cJSON_GetObjectItemCaseSensitive(o, key);
  return cJSON_IsString(v) ? v->valuestring : "";
}
bool socks(const cJSON *o) { return !strcmp(field(o, "mode"), "socks5"); }
int port(const cJSON *o) {
  return cJSON_GetObjectItemCaseSensitive(o, "port")->valueint;
}
void timeout(int fd, int ms) {
  timeval t{ms / 1000, (ms % 1000) * 1000};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof(t));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof(t));
}
struct Tunnel {
  int fd = -1;
  int64_t deadline;
  sockaddr_in peer{};
  ~Tunnel() {
    if (fd >= 0)
      close(fd);
  }
  int release() {
    int result = fd;
    fd = -1;
    return result;
  }
  int left() const {
    return std::max(0, int((deadline - esp_timer_get_time()) / 1000));
  }
  bool dial(const cJSON *o, int ms) {
    deadline = esp_timer_get_time() + ms * 1000LL;
    addrinfo hints{}, *ai = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(field(o, "host"), nullptr, &hints, &ai))
      return false;
    peer = *reinterpret_cast<sockaddr_in *>(ai->ai_addr);
    freeaddrinfo(ai);
    peer.sin_port = htons(port(o));
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0 || !left() || fcntl(fd, F_SETFL, O_NONBLOCK) < 0)
      return false;
    if (connect(fd, (sockaddr *)&peer, sizeof(peer)) < 0) {
      if (errno != EINPROGRESS)
        return false;
      fd_set w;
      FD_ZERO(&w);
      FD_SET(fd, &w);
      int n = left();
      timeval tv{n / 1000, (n % 1000) * 1000};
      int e = 0;
      socklen_t len = sizeof(e);
      if (select(fd + 1, nullptr, &w, nullptr, &tv) <= 0 ||
          getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &len) || e)
        return false;
    }
    return fcntl(fd, F_SETFL, 0) == 0;
  }
  bool io(void *buffer, size_t count, bool write = false) {
    auto data = (uint8_t *)buffer;
    while (count) {
      int ms = left();
      if (!ms)
        return false;
      timeout(fd, ms);
      int n = write ? send(fd, data, count, 0) : recv(fd, data, count, 0);
      if (n <= 0)
        return false;
      data += n;
      count -= n;
    }
    return true;
  }
  bool sendstr(std::string &s) { return io(s.data(), s.size(), true); }
  bool negotiate(const cJSON *o, const char *host, int dest,
                 sockaddr_in *relay = nullptr) {
    std::string user = field(o, "user"), pass = field(o, "password");
    if (!socks(o)) {
      std::string authority = std::string(host) + ":" + std::to_string(dest);
      std::string request =
          "CONNECT " + authority + " HTTP/1.1\r\nHost: " + authority + "\r\n";
      if (!user.empty()) {
        std::string raw = user + ":" + pass;
        unsigned char encoded[700];
        size_t size = 0;
        if (mbedtls_base64_encode(encoded, sizeof(encoded), &size,
                                  (const unsigned char *)raw.data(),
                                  raw.size()))
          return false;
        request += "Proxy-Authorization: Basic " +
                   std::string((char *)encoded, size) + "\r\n";
      }
      request += "\r\n";
      if (!sendstr(request))
        return false;
      std::string response;
      while (response.size() < 4096) {
        char c;
        if (!io(&c, 1))
          return false;
        response += c;
        if (response.size() >= 4 &&
            response.compare(response.size() - 4, 4, "\r\n\r\n") == 0)
          return (response.rfind("HTTP/1.1 200", 0) == 0 ||
                  response.rfind("HTTP/1.0 200", 0) == 0) &&
                 (response[12] == ' ' || response[12] == '\r');
      }
      return false;
    }
    uint8_t method = user.empty() ? 0 : 2;
    uint8_t hello[] = {5, 1, method}, r[260]{};
    if (!io(hello, 3, true) || !io(r, 2) || r[0] != 5 || r[1] != method)
      return false;
    if (method) {
      std::string auth(1, 1);
      auth += char(user.size());
      auth += user;
      auth += char(pass.size());
      auth += pass;
      if (!sendstr(auth) || !io(r, 2) || r[0] != 1 || r[1])
        return false;
    }
    std::string req(1, 5);
    req += char(relay ? 3 : 1);
    req += char(0);
    if (relay) {
      req += char(1);
      req.append(4, 0);
    } else {
      size_t n = strlen(host);
      if (!n || n > 255)
        return false;
      req += char(3);
      req += char(n);
      req += host;
    }
    req += char(dest >> 8);
    req += char(dest);
    if (!sendstr(req) || !io(r, 4) || r[0] != 5 || r[1] || r[2])
      return false;
    int type = r[3];
    if (type == 3 && !io(r, 1))
      return false;
    int bytes = type == 1 ? 4 : type == 4 ? 16 : type == 3 ? r[0] : 0;
    if (!bytes || !io(r, bytes + 2))
      return false;
    if (!relay)
      return true;
    if (type != 1)
      return false;
    *relay = peer;
    if (r[0] || r[1] || r[2] || r[3])
      memcpy(&relay->sin_addr, r, 4);
    memcpy(&relay->sin_port, r + 4, 2);
    return relay->sin_port != 0;
  }
};
struct Stream {
  bool secure;
  int fd = -1;
  esp_tls_t *tls = nullptr;
  void reset() {
    if (tls)
      esp_tls_conn_destroy(tls);
    else if (fd >= 0)
      close(fd);
    tls = nullptr;
    fd = -1;
  }
  ~Stream() { reset(); }
  bool start(const cJSON *o, const char *host, int dest, int ms) {
    reset();
    Tunnel t;
    if (!t.dial(o, std::min(ms, 6000)) || !t.negotiate(o, host, dest))
      return false;
    fd = t.release();
    timeout(fd, ms);
    if (!secure)
      return true;
    tls = esp_tls_init();
    if (!tls)
      return false;
    // ESP-IDF 5.5: start the TLS handshake on the negotiated socket,
    // retaining the original hostname for SNI and certificate verification.
    if (esp_tls_set_conn_sockfd(tls, fd) != ESP_OK ||
        esp_tls_set_conn_state(tls, ESP_TLS_CONNECTING) != ESP_OK)
      return false;
    esp_tls_cfg_t cfg{};
    cfg.timeout_ms = ms;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    return esp_tls_conn_new_sync(host, strlen(host), dest, &cfg, tls) == 1;
  }
};
Stream *stream(esp_transport_handle_t h) {
  return static_cast<Stream *>(esp_transport_get_context_data(h));
}
int pollfd_ready(esp_transport_handle_t h, int ms, bool write) {
  auto s = stream(h);
  if (s->fd < 0)
    return -1;
  if (!write && s->tls && esp_tls_get_bytes_avail(s->tls) > 0)
    return 1;
  fd_set f;
  FD_ZERO(&f);
  FD_SET(s->fd, &f);
  timeval t{ms / 1000, ms % 1000 * 1000};
  return select(s->fd + 1, write ? nullptr : &f, write ? &f : nullptr, nullptr,
                ms < 0 ? nullptr : &t);
}
} // namespace
bool valid(const cJSON *o) {
  if (!o)
    return true;
  auto mode = field(o, "mode");
  if (!cJSON_IsObject(o))
    return false;
  if (!strcmp(mode, "off"))
    return true;
  if (!socks(o) && strcmp(mode, "http"))
    return false;
  auto host = field(o, "host"), user = field(o, "user"),
       pass = field(o, "password");
  auto n = cJSON_GetObjectItemCaseSensitive(o, "port");
  return *host && !strpbrk(host, "/:") &&
         live_https::Endpoint{}.parse(
             ("https://" + std::string(host)).c_str()) &&
         cJSON_IsNumber(n) && n->valueint == n->valuedouble && port(o) > 0 &&
         port(o) <= 65535 && strlen(user) <= 255 && strlen(pass) <= 255 &&
         bool(*user) == bool(*pass) && !strchr(user, ':');
}
bool enabled() { return settings && strcmp(field(settings, "mode"), "off"); }
void configure(const cJSON *o) {
  settings = o;
  if (enabled())
    live_https::proxy_factory = []() { return transport(true); };
}
bool route_mcp(const char *url) {
  if (!enabled() ||
      !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(settings, "mcp")))
    return false;
  std::string u = url;
  auto start = u.find("://") + 3;
  auto host = u.substr(start, u.find_first_of(":/", start) - start);
  in_addr ip{};
  if (inet_pton(AF_INET, host.c_str(), &ip) == 1) {
    auto a = ntohl(ip.s_addr);
    return !(a >> 24 == 10 || a >> 24 == 127 || a >> 20 == 0xac1 ||
             a >> 16 == 0xc0a8 || a >> 16 == 0xa9fe);
  }
  return host.find('.') != std::string::npos &&
         strcasecmp(host.c_str() + host.rfind('.'), ".local") &&
         strcasecmp(host.c_str() + host.rfind('.'), ".lan");
}
esp_transport_handle_t transport(bool secure) {
  auto h = esp_transport_init();
  if (!h)
    return nullptr;
  auto s = new (std::nothrow) Stream{secure};
  if (!s) {
    esp_transport_destroy(h);
    return nullptr;
  }
  esp_transport_set_context_data(h, s);
  esp_transport_set_func(
      h,
      [](esp_transport_handle_t t, const char *host, int p, int ms) {
        return stream(t)->start(settings, host, p, ms) ? 0 : -1;
      },
      [](esp_transport_handle_t t, char *b, int n, int ms) {
        auto s = stream(t);
        timeout(s->fd, std::max(1, ms));
        int k = s->tls ? esp_tls_conn_read(s->tls, b, n) : recv(s->fd, b, n, 0);
        return k == 0 ? -1 : k;
      },
      [](esp_transport_handle_t t, const char *b, int n, int ms) {
        auto s = stream(t);
        timeout(s->fd, std::max(1, ms));
        return int(s->tls ? esp_tls_conn_write(s->tls, b, n)
                          : send(s->fd, b, n, 0));
      },
      [](esp_transport_handle_t t) {
        stream(t)->reset();
        return 0;
      },
      [](esp_transport_handle_t t, int ms) {
        return pollfd_ready(t, ms, false);
      },
      [](esp_transport_handle_t t, int ms) {
        return pollfd_ready(t, ms, true);
      },
      [](esp_transport_handle_t t) {
        delete stream(t);
        return 0;
      });
  return h;
}
const char *test(const cJSON *o, const char *base) {
  live_https::Endpoint ep;
  if (!valid(o) || !o || !strcmp(field(o, "mode"), "off") || !ep.parse(base))
    return "请检查代理和 API 地址";
  Stream s{true};
  if (!s.start(o, ep.host.c_str(), ep.port, 5000))
    return "代理连接、认证或目标 TLS 握手失败";
  if (socks(o)) {
    Tunnel udp;
    sockaddr_in relay{};
    if (!udp.dial(o, 3000) || !udp.negotiate(o, nullptr, 0, &relay))
      return "TLS 成功，但 UDP 关联失败";
  }
  return nullptr;
}
extern "C" int live_udp_associate(sockaddr_in *relay) {
  if (!enabled() || !socks(settings))
    return -1;
  Tunnel t;
  if (!t.dial(settings, 5000) || !t.negotiate(settings, nullptr, 0, relay)) {
    ESP_LOGE("Proxy", "SOCKS5 UDP association failed");
    return -2;
  }
  return t.release();
}
} // namespace proxy
