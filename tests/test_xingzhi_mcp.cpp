#include "Mcp.hpp"
#include "client_tools.hpp"
#include <cassert>

int main() {
  std::string wire;
  assert(!mcp::catalog(nullptr, wire));
  auto config = mcp::own(cJSON_Parse(
      R"([{"label":"Kitchen","url":"http://192.168.1.2:8080/mcp","token":"private-value","enabled":true,"tools":[{"name":"light.on","description":"Switch on","inputSchema":{"type":"object","properties":{"room":{"type":"string"}}}}]}])"));
  assert(!mcp::catalog(config.get(), wire));
  assert(wire.find("private-value") == std::string::npos);
  assert(wire.find("192.168.") == std::string::npos);
  auto list = mcp::own(cJSON_Parse(wire.c_str()));
  assert(cJSON_GetArraySize(list.get()) == 4);
  assert(!strcmp(mcp::str(cJSON_GetArrayItem(list.get(), 3), "name"), "call_mcp_tool"));
  assert(wire.find("light.on") == std::string::npos);
  // S3CAM registers the photo tool alongside the shared controls and MCP.
  std::string combined;
  assert(live_tools::configure(wire.c_str(), true, combined));
  auto combined_list = mcp::own(cJSON_Parse(combined.c_str()));
  assert(cJSON_GetArraySize(combined_list.get()) == 5);
  assert(!strcmp(mcp::str(combined_list->child, "name"), "capture_photo"));
  auto server = config->child;
  auto tools = mcp::get(server, "tools");
  auto original = wire;
  for (int i = 0; i < 30; ++i) {
    auto tool = cJSON_CreateObject();
    cJSON_AddStringToObject(tool, "name", ("light_" + std::to_string(i)).c_str());
    cJSON_AddItemToArray(tools, tool);
  }
  auto other = cJSON_Duplicate(server, true);
  cJSON_ReplaceItemInObject(other, "url", cJSON_CreateString("https://other/mcp"));
  cJSON_AddItemToArray(config.get(), other);
  assert(!mcp::catalog(config.get(), wire) && wire == original);
  assert(mcp::authorized(config.get(), 1, "light.on") == server);
  assert(mcp::authorized(config.get(), 2, "light.on") == other);
  assert(!mcp::authorized(config.get(), 2, "light_on"));
  assert(!mcp::authorized(config.get(), 0, "light.on"));
  int offset = 0;
  while (offset < 62) {
    auto page = mcp::directory(config.get(), offset, 1024);
    assert(page.size() < 1024 && page.find("private-value") == std::string::npos);
    auto obj = mcp::own(cJSON_Parse(page.c_str()));
    int count = cJSON_GetArraySize(mcp::get(obj.get(), "tools"));
    assert(count > 0);
    offset += count;
    auto next = mcp::get(obj.get(), "next");
    assert(offset == 62 ? !next : next && next->valueint == offset);
  }
  cJSON_AddItemToArray(tools, cJSON_Duplicate(tools->child, true));
  assert(mcp::catalog(config.get(), wire));
  cJSON_ReplaceItemInObject(server, "enabled", cJSON_CreateFalse());
  assert(!mcp::authorized(config.get(), 1, "light.on"));
  cJSON_ReplaceItemInObject(other, "enabled", cJSON_CreateFalse());
  assert(!mcp::catalog(config.get(), wire));
  assert(wire == board::voice_tools);
  for (auto url :
       {"ftp://server", "http://user@server/mcp", "https://server/\r\n",
        "https://server/mcp?token=secret", "http://host:0/"}) {
    cJSON_ReplaceItemInObject(server, "url", cJSON_CreateString(url));
    assert(!mcp::endpoint(server));
  }
  std::string s = ": keepalive\r\n\r\ndata: {\"jsonrpc\":\"2.0\",\"id\":3}\n\n"
                  "event: message\r\ndata: {\"jsonrpc\":\"2.0\",\r\n";
  assert(!mcp::event(s, 4));
  s += "data: \"id\":4,\"result\":{}}\r\n\r\n";
  assert(mcp::event(s, 4));
  assert(!mcp::response(R"({"jsonrpc":"2.0","id":3,"result":{}})", 2));
  assert(!mcp::shallow(std::string(20, '[') + std::string(20, ']')));
}
