#pragma once
#include "cJSON.h"
#include <algorithm>
#include <atomic>
#include <cstring>

namespace board {
constexpr char voice_tools[] = R"json([{
  "type":"function","name":"end_conversation",
  "description":"仅当用户明确要求结束当前语音会话、挂断或告别时调用。询问用法、翻译、引用、否定、退出其他应用均不要调用。设备会播放提示音。",
  "parameters":{"type":"object","properties":{},"required":[],"additionalProperties":false}
},{
  "type":"function","name":"increase_volume",
  "description":"增大本机扬声器音量。points 是增加的百分点，用户未指定时填 10。",
  "parameters":{"type":"object","properties":{"points":{"type":"integer","minimum":1,"maximum":100}},"required":["points"],"additionalProperties":false}
},{
  "type":"function","name":"decrease_volume",
  "description":"减小本机扬声器音量。points 是减少的百分点，用户未指定时填 10。",
  "parameters":{"type":"object","properties":{"points":{"type":"integer","minimum":1,"maximum":100}},"required":["points"],"additionalProperties":false}
},{
  "type":"function","name":"set_volume",
  "description":"将本机扬声器音量直接设为指定百分比。0 为静音，100 为最大音量。",
  "parameters":{"type":"object","properties":{"percent":{"type":"integer","minimum":0,"maximum":100}},"required":["percent"],"additionalProperties":false}
}])json";

struct VolumeChange {
  bool absolute;
  int amount;

  unsigned apply(std::atomic<unsigned> &volume) const {
    unsigned old = volume.load();
    unsigned next;
    do {
      next = std::clamp((absolute ? 0 : int(old)) + amount, 0, 100);
    } while (!volume.compare_exchange_weak(old, next));
    return next;
  }
};

inline bool parse_volume(const char *name, const cJSON *obj, VolumeChange &change) {
  const bool absolute = !strcmp(name, "set_volume");
  const bool down = !strcmp(name, "decrease_volume");
  if (!absolute && !down && strcmp(name, "increase_volume"))
    return false;
  if (!cJSON_IsObject(obj))
    return false;
  if (!absolute && !obj->child) {
    change = {false, down ? -10 : 10};
    return true;
  }
  const auto *n = cJSON_GetObjectItemCaseSensitive(obj, absolute ? "percent" : "points");
  if (!cJSON_IsNumber(n) || obj->child->next || n->valuedouble != n->valueint ||
      n->valueint < (absolute ? 0 : 1) || n->valueint > 100)
    return false;
  change = {absolute, down ? -n->valueint : n->valueint};
  return true;
}
} // namespace board
