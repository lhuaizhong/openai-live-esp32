#pragma once
#include "StandaloneWifi.hpp"
#include <arpa/inet.h>
#include <cstring>

namespace board {
inline bool valid_ipv4(const WifiIPv4 &settings) {
  const auto unicast = [](uint32_t address) {
    const unsigned first = ntohl(address) >> 24;
    return first > 0 && first != 127 && first < 224;
  };
  const uint32_t ip = ntohl(settings.ip);
  const uint32_t gateway = ntohl(settings.gateway);
  const uint32_t hosts = ~ntohl(settings.mask);
  if (!settings.mask || !hosts || (hosts & (hosts + 1)) ||
      !unicast(settings.ip) || !unicast(settings.gateway) ||
      !unicast(settings.dns) ||
      (settings.backup_dns && !unicast(settings.backup_dns)))
    return false;
  if (ip == gateway || ((ip ^ gateway) & ~hosts))
    return false;
  // Both endpoints of a /31 are usable. Wider subnets reserve two addresses.
  return hosts == 1 || ((ip & hosts) && (ip & hosts) != hosts &&
                        (gateway & hosts) && (gateway & hosts) != hosts);
}

// lwIP's inet_pton also accepts abbreviated and octal forms.
inline bool parse_address(const char *&text, uint32_t &address) {
  uint32_t value = 0;
  for (int part = 0; part < 4; ++part) {
    if (*text < '0' || *text > '9' ||
        (*text == '0' && text[1] >= '0' && text[1] <= '9'))
      return false;
    unsigned octet = 0;
    while (*text >= '0' && *text <= '9') {
      octet = octet * 10 + (*text++ - '0');
      if (octet > 255)
        return false;
    }
    value = (value << 8) | octet;
    if (part < 3 && *text++ != '.')
      return false;
  }
  if (*text && *text != ' ' && *text != '\t')
    return false;
  address = htonl(value);
  return true;
}

inline bool parse_ipv4(const char *text, WifiIPv4 &settings) {
  WifiIPv4 parsed{};
  uint32_t *fields[] = {&parsed.ip, &parsed.mask, &parsed.gateway,
                        &parsed.dns, &parsed.backup_dns};
  for (unsigned i = 0; i < 5; ++i) {
    text += strspn(text, " \t");
    if (!*text) {
      if (i != 4)
        return false;
      break;
    }
    if (!parse_address(text, *fields[i]) || !*fields[i])
      return false;
  }
  if (text[strspn(text, " \t")] || !valid_ipv4(parsed))
    return false;
  settings = parsed;
  return true;
}
} // namespace board
