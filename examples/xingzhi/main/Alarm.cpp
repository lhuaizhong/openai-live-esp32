#include "Alarm.hpp"
#include "Board.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include <atomic>
#include <mutex>

namespace alarms {
namespace {
constexpr char tag[] = "Alarm";
constexpr int64_t ring_us = 10000000;
std::mutex lock;
Schedule schedule;
int zone;
std::atomic<uint32_t> sounding{0};
int64_t started;
bool dismissed;
int64_t retry_at;

// The voice tool task has a PSRAM stack. Only the internal-stack main task
// may commit to flash. Keep the caller's buffers alive until it receives
// the result, and never wait for the main task while holding the alarm lock.
struct Request {
  const cJSON *args;
  char *out;
  size_t capacity;
  bool (*cancelled)(void *);
  void *context;
  SemaphoreHandle_t done;
  bool success = false;
};
QueueHandle_t requests;
TaskHandle_t owner;

bool save(const Schedule &next) {
  nvs_handle_t h;
  if (nvs_open("cube_alarm", NVS_READWRITE, &h) != ESP_OK)
    return false;
  auto err = nvs_set_blob(h, "once", &next, sizeof(next));
  if (err == ESP_OK)
    err = nvs_commit(h);
  nvs_close(h);
  if (err == ESP_OK)
    schedule = next;
  return err == ESP_OK;
}

int integer(const cJSON *obj, const char *key, int max) {
  auto n = cJSON_GetObjectItemCaseSensitive(obj, key);
  return cJSON_IsNumber(n) && n->valuedouble == n->valueint &&
                 n->valueint > 0 && n->valueint <= max
             ? n->valueint : 0;
}
} // namespace

void init(int offset) {
  owner = xTaskGetCurrentTaskHandle();
  requests = xQueueCreate(1, sizeof(Request *));
  zone = offset;
  nvs_handle_t h;
  if (nvs_open("cube_alarm", NVS_READONLY, &h) == ESP_OK) {
    Schedule stored{};
    size_t bytes = sizeof(stored);
    if (nvs_get_blob(h, "once", &stored, &bytes) == ESP_OK && bytes == sizeof(stored))
      schedule = stored;
    nvs_close(h);
  }
}

bool ringing() { return sounding.load() != 0; }

void dismiss() {
  std::lock_guard<std::mutex> guard(lock);
  dismissed = true;
}

bool submit(const cJSON *args, char *out, size_t capacity,
            bool (*cancelled)(void *), void *context) {
  if (xTaskGetCurrentTaskHandle() == owner)
    return execute(args, out, capacity);
  Request req{args, out, capacity, cancelled, context, xSemaphoreCreateBinary()};
  Request *pending = &req;
  if (!req.done || !requests ||
      xQueueSend(requests, &pending, 0) != pdTRUE) {
    if (req.done)
      vSemaphoreDelete(req.done);
    snprintf(out, capacity, "闹钟服务暂时不可用，请稍后重试");
    return false;
  }
  xSemaphoreTake(req.done, portMAX_DELAY);
  vSemaphoreDelete(req.done);
  return req.success;
}

void poll() {
  Request *pending;
  if (requests && xQueueReceive(requests, &pending, 0) == pdTRUE) {
    if (!pending->cancelled(pending->context))
      pending->success = execute(pending->args, pending->out, pending->capacity);
    xSemaphoreGive(pending->done);
  }
  const auto us = esp_timer_get_time();
  if (us < retry_at || !board::clock_synced())
    return;
  std::lock_guard<std::mutex> guard(lock);
  if (sounding && !dismissed && us - started < ring_us) {
    board::alarm_frame(us - started);
    return;
  }
  const auto now = time(nullptr);
  auto id = sounding.load();
  if (!id)
    id = schedule.ready(now);
  if (!id)
    return;
  // After a power outage, only ring alarms missed by up to five minutes.
  if (!sounding) {
    for (const auto &e : schedule.entries) {
      if (e.id == id && now - e.due <= 300) {
        sounding = id;
        started = us;
        dismissed = false;
        ESP_LOGI(tag, "Ringing #%lu", (unsigned long)id);
        board::wake_pause();
        board::alarm_frame(0);
        return;
      }
    }
  }
  if (sounding) {
    board::alarm_stop();
    sounding = 0;
  }
  auto next = schedule;
  next.remove(id);
  if (save(next))
    ESP_LOGI(tag, "Removed #%lu", (unsigned long)id);
  else {
    ESP_LOGE(tag, "Failed to clear alarm");
    retry_at = us + 5000000;
    // Retry deletion without playing the same alarm again.
    sounding = id;
    dismissed = true;
  }
}

void status(cJSON *out) {
  std::lock_guard<std::mutex> guard(lock);
  char now[20]{};
  if (board::clock_synced())
    format(time(nullptr), zone, now);
  cJSON_AddStringToObject(out, "localTime", now);
  cJSON_AddNumberToObject(out, "alarmCount", schedule.count());
  cJSON_AddBoolToObject(out, "ringing", ringing());
}

bool execute(const cJSON *args, char *out, size_t capacity) {
  std::lock_guard<std::mutex> guard(lock);
  auto fail = [&](const char *reason) {
    snprintf(out, capacity, "%s", reason);
    return false;
  };
  auto action = cJSON_GetObjectItemCaseSensitive(args, "action");
  if (!cJSON_IsObject(args) || !cJSON_IsString(action))
    return fail("请指定 add、list 或 cancel");
  const auto op = action->valuestring;
  if (!strcmp(op, "sync")) {
    auto utc = cJSON_GetObjectItemCaseSensitive(args, "utc");
    if (!cJSON_IsNumber(utc) || utc->valuedouble < 1704067200 ||
        utc->valuedouble >= 4102444800 ||
        !board::seed_clock(int64_t(utc->valuedouble)))
      return fail("校时失败，请检查当前时间");
    snprintf(out, capacity, "本机时间已就绪");
    return true;
  }
  const auto now = time(nullptr);
  char date[20]{};
  if (board::clock_synced())
    format(now, zone, date);
  if (!strcmp(op, "list")) {
    size_t pos = snprintf(out, capacity, "本机时间 %s，UTC%+.2f，%u 个闹钟",
                          *date ? date : "待校时", zone / 60.0, schedule.count());
    for (auto &e : schedule.entries) {
      if (!e.id || pos >= capacity)
        continue;
      format(e.due, zone, date);
      pos += snprintf(out + pos, capacity - pos, "\n#%lu %s%s",
                      (unsigned long)e.id, date, sounding == e.id ? " 响铃中" : "");
    }
    return true;
  }
  auto next = schedule;
  if (!strcmp(op, "cancel")) {
    auto id = integer(args, "id", INT32_MAX);
    if (!id || !next.remove(id))
      return fail("没有对应编号的闹钟，请先查询");
    if (!save(next))
      return fail("取消失败，存储错误");
    if (sounding == id) {
      board::alarm_stop();
      sounding = 0;
    }
    snprintf(out, capacity, "已取消闹钟 #%d", id);
    return true;
  }
  if (strcmp(op, "add"))
    return fail("未知操作");
  if (!board::clock_synced())
    return fail("设备尚未完成网络校时，请稍后再试");
  auto when = cJSON_GetObjectItemCaseSensitive(args, "time");
  auto delay = integer(args, "seconds", 31536000);
  if (!!when == !!delay || (when && (!cJSON_IsString(when) ||
                                     cJSON_GetObjectItemCaseSensitive(args, "seconds"))))
    return fail("请提供一个未来时间或延迟秒数");
  int64_t due = delay ? now + delay : target(when->valuestring, now, zone);
  if (!due)
    return fail("请使用未来的 YYYY-MM-DD HH:MM 或 HH:MM");
  for (auto &e : schedule.entries)
    if (e.id && e.due == due)
      return fail("这个时间已有闹钟");
  auto id = next.add(due);
  if (!id)
    return fail("已达 8 个闹钟上限");
  if (!save(next))
    return fail("设置失败，存储错误");
  format(due, zone, date);
  snprintf(out, capacity, "已设置一次性闹钟 #%lu，%s", (unsigned long)id, date);
  return true;
}
} // namespace alarms
