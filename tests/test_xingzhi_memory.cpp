#include "MemoryText.hpp"
#include "api_endpoint.hpp"
#include <cassert>

using namespace memory;

int main() {
  live_https::Endpoint endpoint;
  assert(endpoint.parse("https://voice.example:8888/custom/v1/"));
  assert(endpoint.responses == "https://voice.example:8888/custom/v1/responses");
  History history;
  history.append(false, "你好");
  history.append(true, "");
  assert(!history.user);
  history.append(true, "请记");
  history.append(true, "住我叫小明");
  history.append(false, "好的");
  assert(history.user);
  auto req = own(cJSON_Parse(request("model", "喜欢茶", history, 1024).c_str()));
  assert(cJSON_IsFalse(get(req.get(), "store")));
  auto messages = get(req.get(), "input");
  assert(!strcmp(str(cJSON_GetArrayItem(messages, 0), "role"), "developer"));
  auto data = own(cJSON_Parse(str(cJSON_GetArrayItem(messages, 1), "content")));
  assert(!strcmp(str(data.get(), "previous"), "喜欢茶"));
  assert(!strcmp(str(data.get(), "transcript"),
                 "\n助手：你好\n用户：请记住我叫小明\n助手：好的"));
  for (int i = 0; i < 20000; ++i)
    history.append(false, "好");
  history.append(true, "改叫小红");
  assert(history.gap && history.text().size() < 34000);
  assert(history.text().find("请记住我叫小明") != std::string::npos);
  assert(history.text().find("改叫小红") != std::string::npos);

  std::string out = "旧内容";
  for (const char *bad : {"", "{}", R"({"status":"incomplete"})",
                         R"({"status":"completed","output":[]})",
                         R"({"status":"completed","output":[{"type":"message","content":[{"type":"output_text","text":"{\"memory\":[1]}"}]}]})"}) {
    assert(!extract(bad, 128, out));
    assert(out == "旧内容");
  }
  auto reply = R"({"status":"completed","output":[{"type":"reasoning"},{"type":"message","content":[{"type":"output_text","text":"{\"memory\":[\"小红\",\"喜欢咖啡\",\"茶\"]}"}]}]})";
  assert(extract(reply, 10, out) && out == "小红\n茶");
  assert(!extract(reply, 2, out) && out == "小红\n茶");
  fit(out, 5);
  assert(out == "小");
  assert(extract(R"({"status":"completed","output":[{"type":"message","content":[{"type":"output_text","text":"{\"memory\":[]}"}]}]})", 128, out));
  assert(out.empty());
}
