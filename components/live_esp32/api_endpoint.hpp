#pragma once
#include <string>

namespace live_https {
struct Endpoint {
  std::string host;
  int port = 443;
  std::string sessions, connections, responses;

  bool parse(const char *base_url) {
    std::string base = base_url ? base_url : "https://api.openai.com/v1";
    constexpr size_t start = sizeof("https://") - 1;
    if (base.size() > 1024 || base.compare(0, start, "https://") != 0)
      return false;
    while (base.size() > start && base.back() == '/')
      base.pop_back();
    const size_t slash = base.find('/', start);
    const std::string authority = base.substr(start, slash - start);
    const size_t colon = authority.find(':');
    const std::string name = authority.substr(0, colon);
    if (name.empty() || name.size() > 253 ||
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
                               "0123456789.-") != std::string::npos)
      return false;
    size_t label = 0;
    for (size_t i = 0; i <= name.size(); ++i) {
      if (i < name.size() && name[i] != '.')
        continue;
      if (i == label || i - label > 63 || name[label] == '-' || name[i - 1] == '-')
        return false;
      label = i + 1;
    }
    int number = 443;
    if (colon != std::string::npos) {
      number = 0;
      for (size_t i = colon + 1; i < authority.size(); ++i) {
        if (authority[i] < '0' || authority[i] > '9')
          return false;
        number = 10 * number + (authority[i] - '0');
        if (number > 65535)
          return false;
      }
      if (!number)
        return false;
    }
    if (slash == std::string::npos)
      base += "/v1";
    else if (base.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                    "0123456789/-._~", slash) != std::string::npos)
      return false;
    host = name;
    port = number;
    responses = base + "/responses";
    sessions = base + "/live/sessions";
    connections = base + "/live/connections";
    return true;
  }
};
} // namespace live_https
