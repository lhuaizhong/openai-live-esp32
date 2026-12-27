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
  "type":"function","name":"control_volume",
  "description":"调节本机扬声器。increase 增大、decrease 减小，value 是增减的百分点，未指定填 10。set 将音量设为 value%，0 静音，100 最大。",
  "parameters":{"type":"object","properties":{"action":{"type":"string","enum":["increase","decrease","set"]},"value":{"type":"integer","minimum":0,"maximum":100}},"required":["action","value"],"additionalProperties":false}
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

inline bool parse_volume(const char *name, const cJSON *obj,
                         VolumeChange &change) {
  if (strcmp(name, "control_volume") || !cJSON_IsObject(obj))
    return false;
  auto action = cJSON_GetObjectItemCaseSensitive(obj, "action");
  if (!cJSON_IsString(action))
    return false;
  const bool absolute = !strcmp(action->valuestring, "set");
  const bool down = !strcmp(action->valuestring, "decrease");
  if (!absolute && !down && strcmp(action->valuestring, "increase"))
    return false;
  const auto *n = cJSON_GetObjectItemCaseSensitive(obj, "value");
  if (!absolute && !n && !obj->child->next) {
    change = {false, down ? -10 : 10};
    return true;
  }
  if (!cJSON_IsNumber(n) || obj->child->next->next ||
      n->valuedouble != n->valueint || n->valueint < (absolute ? 0 : 1) ||
      n->valueint > 100)
    return false;
  change = {absolute, down ? -n->valueint : n->valueint};
  return true;
}
} // namespace board
