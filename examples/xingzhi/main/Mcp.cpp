#include "Mcp.hpp"
#include "Proxy.hpp"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include <strings.h>

namespace mcp {
namespace {
constexpr size_t max_body = 32768;
struct Client {
  const cJSON *server;
  bool (*cancelled)(void *);
  void *ctx;
  int64_t deadline;
  std::string session, version;
  bool sse = false;
  const char *error = "MCP 连接失败或超时";
  int seq = 0;

  Client(const cJSON *s, bool (*cancel)(void *) = nullptr, void *arg = nullptr)
      : server(s), cancelled(cancel), ctx(arg),
        deadline(esp_timer_get_time() + (cancel ? 4500000 : 8000000)) {}

  ~Client() {
    if (!session.empty() && !version.empty() && remaining() > 100) {
      deadline = std::min<int64_t>(deadline, esp_timer_get_time() + 600000);
      exchange(nullptr);
    }
  }

  int remaining() const {
    if (cancelled && cancelled(ctx))
      return 0;
    return std::max(0, int((deadline - esp_timer_get_time()) / 1000));
  }

  static esp_err_t header(esp_http_client_event_t *e) {
    if (e->event_id != HTTP_EVENT_ON_HEADER)
      return ESP_OK;
    auto &c = *static_cast<Client *>(e->user_data);
    if (!strcasecmp(e->header_key, "Mcp-Session-Id") && c.seq == 1 &&
        printable(e->header_value, 256))
      c.session = e->header_value;
    if (!strcasecmp(e->header_key, "Content-Type"))
      c.sse = !strncasecmp(e->header_value, "text/event-stream", 17);
    return ESP_OK;
  }

  Json exchange(const char *method, cJSON *params = nullptr,
                bool notify = false) {
    auto fail = [&](const char *why) {
      error = why;
      return own(nullptr);
    };
    error = "MCP 连接失败或超时";
    if (!remaining())
      return own(nullptr);
    auto req = own(cJSON_CreateObject());
    cJSON_AddStringToObject(req.get(), "jsonrpc", "2.0");
    if (method)
      cJSON_AddStringToObject(req.get(), "method", method);
    if (!notify)
      cJSON_AddNumberToObject(req.get(), "id", ++seq);
    if (params)
      cJSON_AddItemReferenceToObject(req.get(), "params", params);
    auto body = encode(req.get());
    if (body.empty())
      return fail("内存不足");
    if (!method)
      body.clear();
    sse = false;
    esp_http_client_config_t cfg{};
    cfg.url = str(server, "url");
    cfg.method = method ? HTTP_METHOD_POST : HTTP_METHOD_DELETE;
    cfg.disable_auto_redirect = true;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.timeout_ms = std::max(1, std::min(remaining(), 2500));
    cfg.event_handler = header;
    cfg.user_data = this;
    cfg.buffer_size_tx = 2048;
    const bool proxied = proxy::route_mcp(cfg.url);
    if (proxied) {
      cfg.transport = proxy::transport(!strncmp(cfg.url, "https://", 8));
      if (!cfg.transport) return fail("代理初始化失败");
    }
    std::unique_ptr<esp_transport_item_t, decltype(&esp_transport_destroy)>
        tunnel(cfg.transport, esp_transport_destroy);
    auto h = esp_http_client_init(&cfg);
    if (!h)
      return own(nullptr);
    std::unique_ptr<esp_http_client, decltype(&esp_http_client_cleanup)> guard(
        h, esp_http_client_cleanup);
    esp_http_client_set_header(h, "Content-Type", "application/json");
    esp_http_client_set_header(h, "Accept",
                               "application/json, text/event-stream");
    if (!version.empty())
      esp_http_client_set_header(h, "MCP-Protocol-Version", version.c_str());
    if (!session.empty())
      esp_http_client_set_header(h, "Mcp-Session-Id", session.c_str());
    if (*str(server, "token")) {
      auto auth = std::string("Bearer ") + str(server, "token");
      if (esp_http_client_set_header(h, "Authorization", auth.c_str()) !=
          ESP_OK)
        return own(nullptr);
    }
    if (esp_http_client_open(h, body.size()) != ESP_OK || !remaining() ||
        (method && esp_http_client_write(h, body.data(), body.size()) !=
                       int(body.size())))
      return own(nullptr);
    esp_http_client_set_timeout_ms(h, std::max(1, remaining()));
    auto size = esp_http_client_fetch_headers(h);
    int code = esp_http_client_get_status_code(h);
    if (code == 401 || code == 403)
      return fail("MCP 认证失败，请检查令牌");
    if (size < 0 || code < 200 || code >= 300)
      return fail("MCP HTTP 请求失败，请核对地址");
    if (!method || notify)
      return req;
    if (size > int64_t(max_body))
      return fail("MCP 响应超过 32 KiB");
    std::string data;
    size_t total = 0;
    while (remaining()) {
      char buf[512];
      esp_http_client_set_timeout_ms(h,
                                     std::max(1, std::min(remaining(), 400)));
      int n = esp_http_client_read(h, buf, sizeof(buf));
      if (n == -ESP_ERR_HTTP_EAGAIN)
        continue;
      if (n <= 0)
        break;
      total += n;
      if (total > max_body)
        return fail("MCP 响应超过 32 KiB");
      data.append(buf, n);
      if (sse) {
        auto msg = event(data, seq);
        if (msg)
          return checked(std::move(msg));
      }
      if (esp_http_client_is_complete_data_received(h) && n < int(sizeof(buf)))
        break;
    }
    return checked(response(data, seq));
  }

  Json checked(Json msg) {
    if (!cJSON_IsObject(get(msg.get(), "result")) || get(msg.get(), "error")) {
      error = "MCP 请求失败或返回格式无效";
      return own(nullptr);
    }
    return msg;
  }

  bool init() {
    auto params = own(cJSON_Parse(
        R"({"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"xingzhi","version":"1.0"}})"));
    auto reply = exchange("initialize", params.get());
    if (!reply)
      return false;
    auto result = get(reply.get(), "result");
    std::string negotiated = str(result, "protocolVersion");
    if ((negotiated != "2025-11-25" && negotiated != "2025-06-18" &&
         negotiated != "2025-03-26") ||
        !cJSON_IsObject(get(get(result, "capabilities"), "tools"))) {
      error = "服务器未声明工具或协议版本不兼容";
      return false;
    }
    version = negotiated;
    return bool(exchange("notifications/initialized", nullptr, true));
  }
};
} // namespace

static const char *fetch_tools(Client &client, cJSON *tools,
                               const char *wanted) {
  if (!client.init())
    return client.error;
  auto params = own(cJSON_CreateObject());
  size_t bytes = 0;
  for (int page = 0; page < 8; ++page) {
    auto reply = client.exchange("tools/list", params.get());
    if (!reply)
      return client.error;
    bytes += encode(reply.get()).size();
    if (bytes > max_body)
      return "工具列表过大，请在服务端缩小工具范围";
    auto result = get(reply.get(), "result");
    auto list = get(result, "tools");
    if (!cJSON_IsArray(list))
      return "未收到 MCP 工具列表";
    cJSON *tool;
    cJSON_ArrayForEach(tool, list) {
      if (!valid_tool(tool) || (wanted && strcmp(str(tool, "name"), wanted)))
        continue;
      if (cJSON_GetArraySize(tools) >= 64)
        return "工具过多，请在服务端缩小工具范围";
      auto row = cJSON_CreateObject();
      cJSON_AddItemToArray(tools, row);
      cJSON_AddStringToObject(row, "name", str(tool, "name"));
      cJSON_AddStringToObject(row, "description", str(tool, "description"));
      if (wanted) {
        cJSON_AddItemToObject(row, "inputSchema",
                              cJSON_Duplicate(get(tool, "inputSchema"), true));
        return nullptr;
      }
    }
    if (!*str(result, "nextCursor"))
      return tools->child ? nullptr : "没有可用的 MCP 工具";
    cJSON_DeleteItemFromObjectCaseSensitive(params.get(), "cursor");
    cJSON_AddStringToObject(params.get(), "cursor", str(result, "nextCursor"));
  }
  return "MCP 工具分页过多";
}

const char *discover(const cJSON *server, cJSON *tools) {
  Client client(server);
  return fetch_tools(client, tools, nullptr);
}

bool call(const cJSON *servers, const char *args, char *out, size_t cap,
          bool (*cancelled)(void *), void *ctx) {
  auto fail = [&](const char *message) {
    snprintf(out, cap, "%s", message);
    return false;
  };
  if (cap < 512 || !shallow(args) || cancelled(ctx))
    return fail("Invalid or cancelled MCP request");
  auto input = own(cJSON_ParseWithOpts(args, nullptr, true));
  auto obj = input.get();
  if (!cJSON_IsObject(obj))
    return fail("Invalid arguments");
  std::string action = str(obj, "action");
  auto cursor = get(obj, "offset");
  if (cursor && (!cJSON_IsNumber(cursor) || cursor->valueint < 0 ||
                 cursor->valueint != cursor->valuedouble))
    return fail("Invalid offset");
  int offset = cursor ? cursor->valueint : 0;
  if (action == "list") {
    auto page = directory(servers, offset, cap);
    snprintf(out, cap, "%s", page.c_str());
    return !page.empty();
  }
  auto id = get(obj, "server");
  auto name = str(obj, "tool");
  if (!cJSON_IsNumber(id) || id->valuedouble != id->valueint)
    return fail("Missing server number");
  auto server = authorized(servers, id->valueint, name);
  if (!server)
    return fail("MCP tool unavailable");
  Client client(server, cancelled, ctx);
  if (action == "describe") {
    auto tools = own(cJSON_CreateArray());
    if (auto error = fetch_tools(client, tools.get(), name))
      return fail(error);
    auto text = encode(tools->child);
    if (size_t(offset) >= text.size() || (text[offset] & 0xc0) == 0x80)
      return fail("Invalid offset");
    size_t end = std::min(text.size(), offset + cap - 32);
    while (end < text.size() && (text[end] & 0xc0) == 0x80)
      --end;
    auto part = text.substr(offset, end - offset);
    if (end < text.size())
      part += "\nnext=" + std::to_string(end);
    snprintf(out, cap, "%s", part.c_str());
    return true;
  }
  auto arguments = get(obj, "arguments");
  if (action != "call" || cursor || !cJSON_IsObject(arguments))
    return fail("Expected call with arguments object");
  if (!client.init())
    return fail(client.error);
  auto params = own(cJSON_CreateObject());
  cJSON_AddStringToObject(params.get(), "name", name);
  cJSON_AddItemReferenceToObject(params.get(), "arguments", arguments);
  auto reply = client.exchange("tools/call", params.get());
  if (!reply)
    return fail(client.error);
  auto result = get(reply.get(), "result");
  std::string value;
  cJSON *part;
  cJSON_ArrayForEach(part, get(result, "content")) {
    if (!strcmp(str(part, "type"), "text")) {
      if (!value.empty())
        value += "\n";
      value += str(part, "text");
    }
  }
  if (value.empty() && get(result, "structuredContent"))
    value = encode(get(result, "structuredContent"));
  if (value.empty())
    return fail("MCP 未返回文本或结构化结果");
  if (value.size() >= cap) {
    size_t n = cap - 4;
    while ((value[n] & 0xc0) == 0x80)
      --n;
    value.resize(n);
    value += "...";
  }
  snprintf(out, cap, "%s", value.c_str());
  return !cJSON_IsTrue(get(result, "isError"));
}
} // namespace mcp
