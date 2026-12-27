#include "api_endpoint.hpp"
#include <cassert>

int main() {
  live_https::Endpoint endpoint;
  assert(endpoint.parse(nullptr));
  assert(endpoint.host == "api.openai.com" && endpoint.port == 443);
  assert(endpoint.sessions == "https://api.openai.com/v1/live/sessions");
  assert(endpoint.connections == "https://api.openai.com/v1/live/connections");
  assert(endpoint.parse("https://gateway.example/"));
  assert(endpoint.sessions == "https://gateway.example/v1/live/sessions");
  assert(endpoint.parse("https://gateway.example:8443/proxy/v1/"));
  assert(endpoint.host == "gateway.example" && endpoint.port == 8443);
  assert(endpoint.sessions == "https://gateway.example:8443/proxy/v1/live/sessions");
  assert(endpoint.connections == "https://gateway.example:8443/proxy/v1/live/connections");
  for (const char *bad : {"", "http://gateway.example", "https://",
                          "https://a@b", "https://a:0", "https://a:65536",
                          "https://a:", "https://a?b", "https://a/#b",
                          "https://a\r\n", "https://a..b", "https://a/b c"})
    assert(!endpoint.parse(bad));
}
