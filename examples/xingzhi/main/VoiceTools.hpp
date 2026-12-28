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
  "type":"function","name":"manage_alarm","strict":false,
  "description":"本机一次性闹钟。list 查询本机时间和闹钟编号。add 设置，使用 time（本机时间 YYYY-MM-DD HH:MM 或下一次 HH:MM）或 seconds（多少秒后），二选一。涉及明天等日期先查询本机时间。cancel 按 id 取消，先查询确认编号。只在用户明确要求时操作。",
  "parameters":{"type":"object","properties":{"action":{"type":"string","enum":["add","list","cancel"]},"time":{"type":"string"},"seconds":{"type":"integer","minimum":1,"maximum":31536000},"id":{"type":"integer","minimum":1}},"required":["action"],"additionalProperties":false}
},{
  "type":"function","name":"control_volume","strict":false,
  "description":"读取或调节本机扬声器。get 查询当前音量，不传 value。increase 增大、decrease 减小，value 是增减的百分点，未指定填 10。set 将音量设为 value%，0 静音，100 最大。返回实际音量 volume_percent。",
  "parameters":{"type":"object","properties":{"action":{"type":"string","enum":["get","increase","decrease","set"]},"value":{"type":["integer","null"],"minimum":0,"maximum":100,"description":"查询时省略或填 null，设置时必须填写。"}},"required":["action"],"additionalProperties":false}
}])json";

struct VolumeChange {
  bool absolute;
  int amount;
  bool read_only = false;

  unsigned apply(std::atomic<unsigned> &volume) const {
    unsigned old = volume.load();
    if (read_only)
      return old;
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
  const auto *n = cJSON_GetObjectItemCaseSensitive(obj, "value");
  if (!strcmp(action->valuestring, "get")) {
    // Some providers populate every property. Never apply a value on reads.
    if (obj->child->next && (!n || obj->child->next->next ||
                            (!cJSON_IsNumber(n) && !cJSON_IsNull(n))))
      return false;
    change = {false, 0, true};
    return true;
  }
  const bool absolute = !strcmp(action->valuestring, "set");
  const bool down = !strcmp(action->valuestring, "decrease");
  if (!absolute && !down && strcmp(action->valuestring, "increase"))
    return false;
  if (!absolute && (!n || cJSON_IsNull(n)) &&
      (!obj->child->next || (n && !obj->child->next->next))) {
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
