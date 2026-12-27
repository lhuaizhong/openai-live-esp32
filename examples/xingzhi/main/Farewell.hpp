#pragma once
#include <cstdint>
#include <string_view>

namespace board {
inline bool exit_phrase(std::string_view text) {
  using namespace std::literals;
  // Keep question marks, negations and surrounding words significant.
  auto trim = [&]() {
    while (!text.empty()) {
      const auto before = text.size();
      for (auto mark : {" "sv, "\n"sv, "\t"sv, "\r"sv, "，"sv, ","sv,
                        "。"sv, "."sv, "！"sv, "!"sv}) {
        if (text.substr(0, mark.size()) == mark)
          text.remove_prefix(mark.size());
        if (text.size() >= mark.size() &&
            text.substr(text.size() - mark.size()) == mark)
          text.remove_suffix(mark.size());
      }
      if (before == text.size())
        break;
    }
  };
  trim();
  for (auto prefix : {"小智"sv, "请"sv}) {
    if (text.substr(0, prefix.size()) == prefix) {
      text.remove_prefix(prefix.size());
      trim();
    }
  }
  if (text.size() >= 3 && text.substr(text.size() - 3) == "吧")
    text.remove_suffix(3);
  for (auto phrase : {"退出", "退出对话", "退出聊天", "退出对话模式",
                      "结束对话", "结束本次对话", "结束聊天", "结束通话",
                      "停止对话", "停止聊天", "回到待机", "进入待机",
                      "挂断", "不聊了", "就聊到这里", "今天就到这里",
                      "再见", "拜拜"})
    if (text == phrase)
      return true;
  return false;
}

class Farewell {
  bool pending = false;
  uint32_t since = 0;

public:
  void input(std::string_view text, uint32_t now) {
    pending = exit_phrase(text);
    since = now;
  }

  // A partial transcript such as “退出” may still become “退出是什么意思”.
  bool ready(uint32_t now, bool speaking) {
    if (speaking)
      since = now;
    if (!pending || now - since < 850)
      return false;
    pending = false;
    return true;
  }
};
} // namespace board
