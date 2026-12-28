#include "AudioFormat.hpp"
#include "Alarm.hpp"
#include "Conversation.hpp"
#include "Farewell.hpp"
#include "VoiceTools.hpp"
#include <cassert>
#include <climits>

int main() {
  using namespace board;
  setenv("TZ", "UTC0", 1);
  tzset();
  constexpr int64_t midnight = 1704038400; // 2024-01-01 00:00 UTC+8
  assert(alarms::target("00:01", midnight - 1, 480) == midnight + 60);
  assert(alarms::target("00:00", midnight, 480) == midnight + 86400);
  assert(alarms::target("2024-01-01 00:00", midnight, 480) == 0);
  assert(alarms::target("2024-02-30 12:00", midnight, 480) == 0);
  assert(alarms::target("2024-02-29 12:00", midnight, 480) > midnight);
  assert(alarms::target("24:00", midnight, 480) == 0);
  assert(alarms::target("2024-01-01 00:00", midnight, -300) == midnight + 46800);
  alarms::Schedule queue;
  auto later = queue.add(midnight + 120);
  auto first = queue.add(midnight + 60);
  assert(!queue.ready(midnight + 59));
  assert(queue.ready(midnight + 120) == first);
  assert(queue.remove(first) && !queue.remove(first));
  assert(queue.ready(midnight + 120) == later);
  assert(queue.remove(later) && !queue.ready(midnight + 120));
  for (int i = 0; i < 8; ++i)
    assert(queue.add(midnight + i));
  assert(!queue.add(midnight + 100) && queue.count() == 8);
  // The two pulses must fit in the DMA buffer with a silent gap and tail.
  assert(cue_envelope(PLAYBACK, true) > 0);
  assert(cue_envelope(4 * PLAYBACK, true) > 0);
  for (size_t i = 0; i < PLAYBACK; ++i) {
    assert(cue_envelope(2 * PLAYBACK + i, true) == 0);
    assert(cue_envelope(5 * PLAYBACK + i, true) == 0);
    assert(cue_envelope(5 * PLAYBACK + i, false) == 0);
  }
  auto *tools = cJSON_Parse(voice_tools);
  assert(cJSON_IsArray(tools) && cJSON_GetArraySize(tools) == 3);
  cJSON_Delete(tools);
  std::atomic<unsigned> level{20};
  auto invoke = [&](const char *name, const char *args) -> int {
    auto *obj = cJSON_Parse(args);
    VolumeChange change{};
    const bool ok = parse_volume(name, obj, change);
    cJSON_Delete(obj);
    return ok ? int(change.apply(level)) : -1;
  };
  auto volume = [&](const char *args) { return invoke("control_volume", args); };
  assert(volume(R"({"action":"get"})") == 20);
  assert(volume(R"({"action":"get","value":60})") == 20);
  assert(volume(R"({"value":null,"action":"get"})") == 20);
  assert(volume(R"({"action":"get","extra":0})") == -1);
  assert(volume(R"({"action":"get","value":0,"value":80})") == -1);
  assert(level == 20);
  assert(volume(R"({"action":"increase"})") == 30);
  assert(volume(R"({"action":"decrease","value":7})") == 23);
  assert(volume(R"({"action":"get"})") == 23);
  assert(level == 23);
  assert(volume(R"({"action":"set","value":95})") == 95);
  assert(volume(R"({"value":10,"action":"increase"})") == 100);
  assert(volume(R"({"action":"set","value":0})") == 0);
  assert(volume(R"({"action":"get"})") == 0);
  assert(volume(R"({"action":"decrease"})") == 0);
  for (auto invalid : {"{}", "null", R"({"action":"set"})",
                       R"({"action":"set","value":101})",
                       R"({"action":"set","value":2.5})",
                       R"({"action":"increase","value":-1})",
                       R"({"action":"set","value":"30"})",
                       R"({"action":"set","value":3,"value":4})",
                       R"({"action":"increase","x":0})",
                       R"({"action":"delete","value":1})"})
    assert(volume(invalid) == -1);
  assert(invoke("increase_volume", "{}") == -1);
  assert(level == 0);

  for (auto command : {"退出", "小智，请结束对话吧。", "再见！", "拜拜", "退出对话模式"})
    assert(exit_phrase(command));
  for (auto text : {"不要退出", "结束对话是什么意思", "退出？", "退出应用",
                    "请翻译再见", "再见面", "如果我说退出", ""})
    assert(!exit_phrase(text));
  Farewell goodbye;
  goodbye.input("退出", 100);
  assert(!goodbye.ready(900, false));
  goodbye.input("退出是什么意思", 910);
  assert(!goodbye.ready(2000, false));
  goodbye.input("结束对话", 2100);
  assert(!goodbye.ready(3000, true));
  assert(!goodbye.ready(3849, false));
  assert(goodbye.ready(3850, false));
  assert(!goodbye.ready(4000, false));
  goodbye.input("再见", UINT32_MAX - 99);
  assert(goodbye.ready(750, false));

  Conversation timer;
  // No timer while connecting. Even a completely silent first turn expires.
  assert(!timer.expired(false, 0, 0, 30, false));
  assert(!timer.expired(true, 0, 40000, 30, false));
  assert(!timer.expired(true, 0, 69999, 30, false));
  assert(timer.expired(true, 0, 70000, 30, false));
  assert(!timer.expired(true, 0, 70100, 30, false));
  assert(!timer.expired(false, 0, 70200, 30, false));
  // New session, transcript and audio at the deadline each reset the timer.
  assert(!timer.expired(true, 0, 80000, 5, false));
  assert(!timer.expired(true, 1, 85000, 5, false));
  assert(!timer.expired(true, 1, 90000, 5, true));
  assert(!timer.expired(true, 1, 94999, 5, false));
  assert(timer.expired(true, 1, 95000, 5, false));
  assert(!timer.expired(true, 1, 96000, 0, false));
  assert(!timer.expired(true, 1, 200000, 0, false));
  assert(!timer.expired(true, 1, UINT32_MAX - 99, 5, false));
  assert(!timer.expired(true, 1, 4899, 5, false));
  assert(timer.expired(true, 1, 4900, 5, false));

  static_assert(CAPTURE * 3 == PLAYBACK * 2);
  assert(microphone(INT32_MIN) == INT16_MIN);
  assert(microphone(INT32_MAX) == INT16_MAX);
  assert(microphone(-4096) == -1);
  assert(speaker(INT16_MIN, 100) == INT32_MIN);
  assert(speaker(INT16_MAX, 110) == 0x7fff0000);
  assert(speaker(-100, 20) == -4 * 65536);
  assert(speaker(100, 0) == 0);

  int32_t words[CAPTURE];
  int16_t pcm[PLAYBACK], previous = 0;
  for (int frame = 0; frame < 2; ++frame) {
    for (size_t i = 0; i < CAPTURE; ++i)
      words[i] = int32_t(frame * CAPTURE + i + 1) * 3 * 4096;
    resample(words, pcm, previous);
    for (size_t i = 0; i < PLAYBACK; ++i)
      assert(pcm[i] == int16_t(2 * (frame * PLAYBACK + i)));
  }
}
