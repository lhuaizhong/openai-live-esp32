#include "NetworkSettings.hpp"
#include <cassert>
#include <initializer_list>

int main() {
  board::WifiIPv4 settings{};
  assert(board::parse_ipv4("192.168.0.7 255.255.255.0 192.168.0.1 10.0.0.1 1.1.1.1",
                           settings));
  assert(ntohl(settings.ip) == 0xc0a80007);
  assert(ntohl(settings.backup_dns) == 0x01010101);
  assert(board::parse_ipv4("10.0.0.0 255.255.255.254 10.0.0.1 10.0.0.1", settings));
  assert(settings.backup_dns == 0);
  for (const char *invalid : {
           "10.0.0.3 255.255.255.0 10.0.0.1",
           "10.0.0.3 255.255.255.0 10.0.0.1 1.1.1.1 2.2.2.2 3.3.3.3",
           "10.0.0.3 255.0.255.0 10.0.0.1 1.1.1.1",
           "10.0.0.3 255.255.255.0 10.0.1.1 1.1.1.1",
           "10.0.0.3 255.255.255.0 10.0.0.3 1.1.1.1",
           "10.0.0.255 255.255.255.0 10.0.0.1 1.1.1.1",
           "10.0.0.3 255.255.255.0 10.0.0.1 0.0.0.0",
           "10.0.0.3 255.255.255.0 10.0.0.1 1.1.1.1 0.0.0.0",
           "10.0.0.3 255.255.255.0 10.0.0.1 1.1.1.1 1.1.1.256",
           "10.0.0.3 255.255.255.0 10.0.0.1 1.1.1.1 1.1.1.01",
           "10.0.0.3 255.255.255.0 10.0.0.1 1.1.1.1 1.1.1"}) {
    assert(!board::parse_ipv4(invalid, settings));
    assert(ntohl(settings.ip) == 0x0a000000);
  }
}
