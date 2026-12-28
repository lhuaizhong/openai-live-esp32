#pragma once
#include "cJSON.h"
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <cstring>

namespace alarms {
struct Entry {
  int64_t due;
  uint32_t id;
};
struct Schedule {
  Entry entries[8]{};
  uint32_t serial = 0;

  unsigned count() const {
    unsigned n = 0;
    for (auto &e : entries)
      n += e.id != 0;
    return n;
  }

  uint32_t add(int64_t due) {
    for (auto &e : entries) {
      if (!e.id) {
        e = {due, ++serial};
        return e.id;
      }
    }
    return 0;
  }

  bool remove(uint32_t id) {
    for (auto &e : entries) {
      if (e.id && e.id == id) {
        e = {};
        return true;
      }
    }
    return false;
  }

  uint32_t ready(int64_t now) const {
    const Entry *first = nullptr;
    for (auto &e : entries)
      if (e.id && e.due <= now && (!first || e.due < first->due))
        first = &e;
    return first ? first->id : 0;
  }
};

inline void format(int64_t utc, int offset, char (&text)[20]) {
  time_t local = utc + offset * 60;
  tm date{};
  gmtime_r(&local, &date);
  strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S", &date);
}

// Interpret HH:MM as the next occurrence. An explicit date must be future.
inline int64_t target(const char *text, int64_t now, int offset) {
  const bool daily = strlen(text) == 5;
  if (!daily && strlen(text) != 16)
    return 0;
  time_t local = now + offset * 60;
  tm date{};
  gmtime_r(&local, &date);
  date.tm_sec = 0;
  const char *end = strptime(text, daily ? "%H:%M" : "%Y-%m-%d %H:%M", &date);
  if (!end || *end || date.tm_year < 100 || date.tm_year > 199)
    return 0;
  // The device's process timezone is UTC. Round trip to reject invalid dates.
  int64_t due = mktime(&date) - offset * 60;
  char check[20]{};
  format(due, offset, check);
  if (strncmp(daily ? check + 11 : check, text, strlen(text)))
    return 0;
  if (daily && due <= now)
    due += 86400;
  return due > now ? due : 0;
}

void init(int offset);
void poll();
bool ringing();
void dismiss();
void status(cJSON *out);
bool execute(const cJSON *args, char *out, size_t capacity);
bool submit(const cJSON *args, char *out, size_t capacity,
            bool (*cancelled)(void *), void *context);
} // namespace alarms
