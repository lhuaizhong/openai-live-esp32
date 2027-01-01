# 星智魔方 0.96 OLED Wi-Fi 版

仅适用于 Nologo `xingzhi-cube-0.96oled-wifi`（ESP32-S3）。本示例直接运行本项目的 Live 语音客户端，不需要小智服务端。

## 本地唤醒与自动断开

联网后，屏幕显示 READY 和唤醒提示时说“你好小智”，或短按 BOOT。听到两声短促的就绪提示音后再说问题。静音时请等屏幕显示 LIVE。设备参考[小智的 WakeNet 实现](https://github.com/78/xiaozhi-esp32/blob/main/main/audio/wake_words/esp_wake_word.cc)，在本机用 ESP-SR 的 `wn9_nihaoxiaozhi_tts` 识别 16 kHz 单声道音频。待机音频和唤醒词不会上传。连接中、通话中及音频自检期间暂停识别。

唤醒或短按 BOOT 启动时会响一声高音（1000 Hz），表示设备已收到启动指令。WebRTC 已连接且服务端确认会话启动后，设备播放两声更高的短音（1500 Hz，每声 40 毫秒），再开启麦克风并显示 LIVE。对话中说“退出”“结束对话”“不聊了”或“再见”，或短按 BOOT 结束对话。会话结束回到待机时会响一声低音（500 Hz），超时退出也一样。唤醒和待机提示音均为 100 毫秒，所有提示音跟随设备音量。

设备向服务商注册 `end_conversation` 工具，用于识别其他明确的告别表达。若模型没有调用工具，设备还会检查用户转写，等待约 0.85 秒确认短口令已说完。引用、否定或询问用法不会被本地规则当作口令。语音退出需要服务商至少返回用户转写或调用工具。空闲时可通过 USB 发送 `live tone-test` 离线试听唤醒、就绪和待机提示音。

对话时可问“现在音量是多少？”来读取本机扬声器的实时音量（control_volume 的 get 操作），也可说“大声一点”“小声一点”“音量增加 5 个百分点”或“把音量调到 35%”。设备通过 `control_volume` 的 increase、decrease、set 三种操作调节扬声器，需要服务商支持工具调用。默认每次增减 10 个百分点，音量范围 0–100%。设为 0 时，回复和提示音都会静音，麦克风仍可接收指令。可说“把音量调到 20%”或按音量加键恢复。语音和按键调节立即生效，重启后恢复控制台设置的启动音量。

在控制台“语音 → 连接与待机”可关闭本地唤醒，或独立设置待机秒数（默认 30 秒，范围 5–60 秒，0 关闭自动断开）。计时从 LIVE 开始，检测到未静音的人声、助手播放有效音频或双方转写更新时重新计时。环境人声也可能延迟断开。超时和再次短按 BOOT 均结束 Live 会话。Wi-Fi 和控制台继续可用，TLS 预连接和即时连接按原设置运行。如需待机时完全避免向服务商发起预连接，请关闭这两项。

串口发送 `live status` 可查看 `local_wake`（开关）、`listening`（当前是否本地监听）及 `idle_s`（超时秒数）。若未加载模型，仍可使用 BOOT。

## 跨会话记忆

**默认开启，容量 1024 字节。** 在控制台「语音 → 连接与待机 → 持久记忆」设置 128–2048 字节，保存并重启。容量按 UTF-8 字节计算，1024 字节约能存 340 个常用汉字。记忆容量和语音助手提示词合计最多 2944 字节。旧配置升级时若空间不足会自动调低容量，提示词已超过 2816 字节时保留原提示词并关闭记忆。调小非零容量会在重启时截短已有摘要，设为 0 则停止读写和注入，保留原文件。

登录控制台并打开「语音 → 持久记忆」，可查看和编辑当前摘要。右上角显示已用字节和生效中的容量。点击「保存记忆」会直接写入设备，下次唤醒生效，无需重启。删除全部文字后保存并确认即可清空。关闭记忆时编辑区隐藏。

对话和总结期间可查看已保存的内容，结束后才能修改。如果设备已生成新摘要或其他页面已保存修改，当前草稿会保留。请先复制草稿，再点「重新读取」，核对新内容后合并保存。

可以说「请记住我喜欢喝无糖茶」，然后说「再见」。等屏幕从 SAVING 回到 READY，再次唤醒后问「我喜欢喝什么？」。也可以要求更正或忘记某条信息。语音退出、按键结束、空闲超时都走同一保存流程。请等到保存结束再断电。控制台「概览」可查看最近一次记忆处理结果。空闲时通过 USB 发送 `live memory-clear` 可直接清除本机摘要。

- 唤醒后，设备将已有摘要加入 Live 语音助手提示词。记忆开启期间暂停即时连接，仍可使用 TLS 预连接。
- 有用户转写时，退出后向相同 API 前缀的 `/responses` 额外发送一次请求，使用已配置的后端模型、密钥和代理。请求包含旧摘要和双方转写，设置 `store: false`，可能产生费用。需要服务商提供用户转写并支持独立的 Responses 文本请求。没有用户转写时跳过总结。网络失败或返回格式异常时保留旧摘要，本次转写不落盘、不重试。
- 模型优先保留明确要求记住的内容，再合并长期偏好、重要事实和待办。设备按优先级选取能完整放入容量的条目。超长对话只保留开头约 8 KiB 和最近约 20–24 KiB 的转写，中间内容可能遗漏。语音识别和总结都可能出错。
- 所有使用者共享一份明文摘要 `/memo/memory.txt`。切换模型服务商后，旧摘要也会发给新的服务商。更换设备使用人或服务商前可先清除记忆。请勿口述密码、密钥等敏感内容。

首次升级需按下方「备份与烧录」写入新分区表。独立的 `memory` 分区位于 `0xB10000`，大小 128 KiB，供 SPIFFS 和更新时的临时副本使用。固件仅自动初始化空白分区。如果旧固件在此位置留下无法挂载的数据，确认已有备份且无需保留这部分数据后，可发送 `live memory-clear` 初始化该分区，再重启。

## 一次性闹钟

对话中可说“十分钟后响铃”“明早七点设个闹钟”“查询我的闹钟”或“取消 2 号闹钟”。设备通过 `manage_alarm` 工具执行，最多保存 8 个闹钟。每个闹钟有独立编号。设备在待机和对话时都能响铃，持续 10 秒，短按 BOOT 可提前停止。响铃期间暂停收发语音，响铃结束后自动删除该闹钟。响铃音量跟随扬声器，最低为 30%，包括扬声器静音时。

控制台“语音 → 一次性闹钟”支持添加、查询和按编号取消，操作立即生效。时间按固定 UTC 偏移显示，默认东八区（480 分钟），可使用浏览器当前偏移，保存并重启生效。修改时区只改变显示，已有闹钟的实际触发时刻保持不变。设备使用 NTP 校时，未校时可登录控制台使用浏览器时间。未到期的闹钟保存在 NVS。重启后需先校时，错过不超过 5 分钟的闹钟会补响，更早的自动清除。

USB 串口可发送以下命令，时间使用本机时区。未校时时可用 `live clock <Unix 秒数>` 设置当前时间。

```text
live alarm {"action":"add","seconds":600}
live alarm {"action":"add","time":"07:00"}
live alarm {"action":"list"}
live alarm {"action":"cancel","id":1}
```

## 手机和电脑访问控制台

1. 同时按住音量加和音量减，屏幕显示 30 秒连接信息。`WIFI` 为热点名称，`PASSWORD` 为 WPA2 密码，`ADMIN` 为控制台管理口令。通过 USB 发送 `live web` 也可查看这三项信息。
2. 手机连接屏幕上的热点，若提示无法上网，选择保持连接。打开 [xiaozhi.local](http://xiaozhi.local/) 或 [热点地址](http://192.168.4.1/)。若设备已接入家中 Wi-Fi，同一局域网内可直接使用 [xiaozhi.local](http://xiaozhi.local/) 或设备的局域网 IP。串口命令 `live ip` 可查询当前地址。
3. 输入 ADMIN 口令登录。概览每 5 秒刷新网络地址、信号强度、热点连接数、固件版本、运行时间、内存、音量及会话状态。页面由设备直接提供，可离线使用。
4. 在“网络”管理最多 8 个 Wi-Fi、DHCP 和静态 IPv4 参数。在“模型”配置 API 地址、密钥、模型、服务层级与搜索。在“语音”设置音色名称、音量、提示词、开场白、播放缓冲、待机和预连接。“管理”可以更换热点名称、密码和管理口令。
5. 结束通话后点“保存并重启”。保存会提交各页的全部修改。设备将配置写入 NVS，重启后自动生效。若更改了热点名或密码，请重新连接。如果连接路由器失败，可通过热点修正配置。热点在局域网连接成功后继续开放。

热点名允许 1 至 20 位大写字母或数字，热点密码为 8 位数字，管理口令为 6 位数字。升级旧版长口令固件后，设备会自动生成新密码和口令。同时按住两个音量键即可查看。连续输错 5 次后需等待 30 秒。网页中的密码与密钥留空时沿用原值。更换 API 地址时须同时输入新密钥。配置总大小受 NVS 限制，保存失败会提示缩短内容。热点使用 192.168.4.0/24，局域网应使用其他网段。控制台使用 HTTP，请仅在可信网络输入凭据，避免将端口映射到公网。

首次使用控制台固件时，设备会读取原有的静态 IP 设置和固件内的 Wi-Fi、API 配置。此后应用分区升级会保留 NVS 设置。如需重新导入编译时写入的 Wi-Fi、API 地址、密钥和模型，在空闲时通过 USB 发送 `live web-import`。这会覆盖对应配置并重启，保留 IP、热点、管理口令和其他语音参数。

## 代理服务器

在“网络 → 代理服务器”选择模式。输入 ESP32 能访问的代理主机名或 IPv4 和端口，地址不带协议前缀。例如电脑的代理监听局域网地址时，使用电脑的局域网 IP 和实际监听端口。没有认证时用户名和密码均留空。

| 模式 | Live API | 实时语音 |
| --- | --- | --- |
| 关闭（默认） | 直连 | 直连 |
| HTTP CONNECT | 经 HTTP 隧道建立 TLS 连接 | UDP 直连 |
| SOCKS5 | 通过代理建立 TLS 连接 | 通过 SOCKS5 UDP ASSOCIATE 转发 IPv4 数据报 |

点击“测试代理”检查当前填写的代理和 Live API 目标的 TLS 握手，不提交 API Key。SOCKS5 还会检查服务器能否分配 IPv4 UDP 中继地址，实际转发仍需通话验证。测试通过后保存并重启，出现 LIVE 后检查双方是否能听到声音。使用代理时暂停 TLS 预连接和即时连接，代理失败不会自动改为直连。保存关闭模式会清除代理配置。

“同时代理外网 MCP 服务”默认关闭。开启后，私有 IPv4、回环及链路本地地址、单标签名称和 .local、.lan 后缀的 MCP 地址直连，其他地址通过代理。按地址文本判断，内部域名请使用上述格式或私有 IP。HTTP 代理需允许 CONNECT 到相应服务端口。MCP 连接测试使用已保存并重启生效的代理设置。热点、管理页面、DNS 和校时仍走原网络。

支持 HTTP Basic 和 SOCKS5 用户名密码认证。代理连接本身不加密，请仅在可信网络使用。Live API 的 TLS 主机名和证书仍由设备验证。同一模式、地址、端口及用户名下，密码留空会沿用已保存密码。清空用户名和密码可取消认证。

## 外部工具（MCP）

1. 在 [设备控制台](http://xiaozhi.local/) 登录，进入“外部工具”，点击“添加服务器”。填写名称和设备能直接访问的完整 Streamable HTTP 地址，例如 `http://192.168.1.8:8080/mcp`。如果服务运行在电脑上，使用电脑的局域网地址，服务需监听局域网接口。
2. 如需认证，填写 Bearer 令牌本身。令牌保存在设备 NVS 中，控制台不回显。地址相同时留空可保留，勾选“清除已保存的令牌”可删除。只有在可信网络中配置，优先使用 HTTPS。地址支持域名或 IPv4、端口和普通路径，不支持 URL 内的账号、查询参数或重定向。
3. 点击“测试连接并发现工具”，仅勾选可信且允许语音操作的工具，保存并重启。举例来说，如果勾选的是查询室温的工具，可在对话时说“帮我查一下客厅温度”。模型服务商需支持 Responses 函数调用。模型可直接调用已授权工具，工具描述、参数定义和调用结果会发送给服务商。
4. 服务端工具变化后重新发现并保存。停用可保留配置，删除后需保存才能生效。设备仅在发现或调用时建立 MCP 会话，不需要在开机时连接所有服务器。

支持 [Streamable HTTP](https://modelcontextprotocol.io/specification/2025-11-25/basic/transports) 的 JSON 和 SSE 响应（协议版本 2025-03-26、2025-06-18、2025-11-25），暂不支持本机 stdio 启动、旧版独立 SSE 端点或 OAuth 登录。最多 8 个服务器。工具名称使用字母、数字、点、短横线和下划线，最长 128 字符。不同服务器可以提供同名工具。

本机只注册 `end_conversation` 和 `control_volume`。启用外部工具后，额外注册一个 `call_mcp_tool`。其 list 操作在设备上分页列出已授权工具名称和服务器编号，describe 按需从对应服务器获取最新说明和参数，call 将参数转发至指定工具。禁用的服务器或未勾选的工具不可调用。需要模型服务商支持连续工具调用。按需查询减少初始工具定义大小，但可能增加调用往返次数。

控制台保存时仅保留选中工具的名称。外部工具不再受 4 个名额限制，实际容量取决于完整配置大小（小于 8192 字节）。发现时最多 8 页、64 个工具，列表合计不超过 32 KiB。建议服务器只暴露少量必要工具。单次调用的参数上限 512 字节（含操作、服务器编号、工具名和参数），响应上限 32 KiB，返回模型的文本或结构化结果最多 1023 字节。调用预留约 4.5 秒处理连接与响应。超时后请先核实应用中的执行结果，避免重复操作。

## 硬件依据

引脚来自小智的[板级定义](https://github.com/78/xiaozhi-esp32/blob/main/main/boards/nologo/xingzhi-cube-0.96oled-wifi/config.h)和[初始化代码](https://github.com/78/xiaozhi-esp32/blob/main/main/boards/nologo/xingzhi-cube-0.96oled-wifi/xingzhi-cube-0.96oled-wifi.cc)。该目录未提供原理图，麦克风和功放的具体料号未确认。

| 外设 | GPIO | 本示例的配置 |
| --- | --- | --- |
| 数字麦克风 | WS 4、BCLK 5、DIN 6 | I²S1，16 kHz，32 位左声道 |
| 扬声器 | WS 16、BCLK 15、DOUT 7 | I²S0，24 kHz，32 位左声道 |
| SSD1306 | SDA 41、SCL 42 | I²C 地址 0x3C，400 kHz，128 × 64，双轴镜像 |
| BOOT、音量加、音量减 | 0、40、39 | 内部上拉，低电平按下，消抖后松开触发 |
| WS2812 | 48 | RMT 驱动，GRB 顺序 |
| 电源保持、充电检测 | 21、38 | 21 输出高电平，38 高电平显示 CHARGING |

[上游音频驱动](https://github.com/78/xiaozhi-esp32/blob/main/main/audio/codecs/no_audio_codec.cc)使用独立收发时钟。每 20 ms 采集 320 个样本，右移 12 位并限幅，跨帧线性插值为 SDK 所需的 480 个 24 kHz 单声道样本。播放采用平方音量曲线。灯和充电信号分别参考[指示灯驱动](https://github.com/78/xiaozhi-esp32/blob/main/main/led/single_led.cc)及[电源管理代码](https://github.com/78/xiaozhi-esp32/blob/main/main/boards/nologo/xingzhi-cube-1.54tft-wifi/power_manager.h)。

## 准备及编译

使用 ESP-IDF 5.5.x（仓库 CI 使用 5.5.6）。按上游[通用配置](https://github.com/78/xiaozhi-esp32/blob/main/sdkconfig.defaults)及[S3 配置](https://github.com/78/xiaozhi-esp32/blob/main/sdkconfig.defaults.esp32s3)默认使用 16 MB Flash 和 80 MHz 八线 PSRAM。先核对模块标识，其他容量、屏幕或蜂窝网络版本需另行核对。

在仓库根目录运行 `python3 tools/configure_xingzhi.py`，依次输入 API 地址、2.4 GHz Wi-Fi 名称、密码和服务商提供的 API Key。密码和密钥输入时不会回显。脚本在 `~/.config/openai-live-esp32/` 下保存 `api-key` 和 `wifi.json`，权限为 600。也可以手动建立这两个文件，Wi-Fi 文件示例为 `{"ssid":"你的 2.4 GHz 网络","password":"你的密码","base_url":"https://gateway.example/v1"}`。这组参数作为首次启动的默认值。日常更改在控制台中完成。

地址留空时默认使用 `https://api.openai.com/v1`。只填 HTTPS 域名时自动补上 `/v1`。如果服务商给出完整前缀，例如 `https://gateway.example:8443/proxy/v1/`，设备会向 `https://gateway.example:8443/proxy/v1/live/sessions` 发送请求。请填写前缀，省略末尾的 `/live/sessions`。服务商须支持 OpenAI Live WebRTC JSON 信令及事件协议。仅支持 Chat Completions 的接口无法完成语音建连。

已有凭据时，可以给下方的准备脚本加上 `--base-url https://gateway.example/v1`。地址优先级依次为命令行参数、环境变量 `LIVE_BASE_URL`、`wifi.json` 中的 `base_url`、默认地址。命令行和环境变量只影响本次准备生成的配置。

```sh
source "$HOME/esp/esp-idf/export.sh"
python -m pip install 'idf-component-manager==2.5.2'
python tools/prepare_xingzhi.py \
  --key-file "$HOME/.config/openai-live-esp32/api-key" \
  --wifi-file "$HOME/.config/openai-live-esp32/wifi.json"
export LIVE_VOICE_PRIVATE_DIR="$HOME/.cache/openai-live-xingzhi/private"
export LIVE_PEER_DEPS_DIR="$HOME/.cache/openai-live-xingzhi/vendor/peer"
idf.py -C examples/xingzhi build
```

可以在运行准备脚本前设置 `LIVE_MODEL` 和 `LIVE_RESPONSES_MODEL`。联网会话会使用 API，可能产生费用。固件内含密钥和 Wi-Fi 凭据，请勿分享编译目录、固件或备份。详见[凭据说明](../../SECURITY.md)。

## 备份与烧录

接入原生 USB 数据口，将 YOUR_PORT 替换为设备串口。先用 `flash_id` 核实 Flash 为 16 MB，再进行完整备份。首次升级本地唤醒或持久记忆版本须完整执行下方 flash 命令，写入分区表、应用及 0x810000 处的 model 分区，保留原有 NVS。若曾在 menuconfig 禁用模型，需启用 `CONFIG_SR_WN_WN9_NIHAOXIAOZHI_TTS` 并重新编译。

```sh
PORT=YOUR_PORT
python -m esptool --port "$PORT" flash_id
umask 077
python -m esptool --port "$PORT" read_flash 0 0x1000000 \
  "$LIVE_VOICE_PRIVATE_DIR/factory-$(date +%Y%m%d-%H%M%S).bin"
idf.py -C examples/xingzhi -p "$PORT" flash monitor
```

若无法自动进入下载模式，按住 BOOT，短按 RESET 后松开 BOOT。正常启动时不要按住 BOOT。

## 通过 USB 设置静态 IPv4

设备默认通过 DHCP 获取地址。静态设置保存在设备的 NVS，适用于所有已保存的 Wi-Fi 网络。设置时请先结束会话。打开 USB 串口终端，使用 115200 波特率，每条命令以换行结束。macOS 上可以用 ESP-IDF 的 Python 环境运行以下命令，将串口替换为当前设备的端口。

```sh
source "$HOME/esp/esp-idf/export.sh"
python -m serial.tools.miniterm /dev/cu.usbmodem14201 115200 --eol LF
```

- `live ip` 查看当前模式、联网状态、地址、掩码、网关和 DNS。
- `live ip 192.168.1.50 255.255.255.0 192.168.1.1 192.168.1.1 1.1.1.1` 依次设置设备 IP、掩码、网关、主 DNS 和可选的备用 DNS。请替换为实际网络参数。使用十进制点分地址，设备和网关须位于同一子网。
- `live dhcp` 清除静态地址并恢复自动获取。

修改成功后设备自动重启。重新打开串口发送 `live ip`，看到 `mode=static ready=1` 即表示已连接 Wi-Fi 并应用静态设置。输入无效时会保留原配置。若静态地址无法联网，仍可通过 USB 修改或恢复 DHCP。退出 miniterm 使用 Ctrl+]。

## 实机验收

1. 检查启动日志中的 PSRAM、屏幕方向和 Wi-Fi 状态。等待联网时灯为橙色，联网空闲时为绿色，屏幕应显示 READY。屏幕故障时仍可用串口和按键。
2. 空闲时通过 USB 串口发送一行 `live audio-test`，确认本地测试音和说话时的麦克风峰值。此测试无需 API 会话。默认音量为 20%，按音量键每次调节 10 个百分点，可用 `live volume` 查询当前值，或用 `live volume 15` 精调。
3. 说“你好小智”或短按 BOOT 启动，连接中亮紫灯，会话开启后亮蓝灯。用 `live status` 检查收发计数和播放样本。用 `live mute` 静音麦克风时亮红灯，`live unmute` 恢复。调低扬声器音量不会关闭麦克风。
4. 再次短按 BOOT 或发送 `live stop` 结束。重复一次通话，检查没有残留音频。可用 `live transcripts` 查看文字，`live diagnostics` 查看统计。

会话失败时，屏幕保留错误状态，按 BOOT 可重试。若显示 `HTTP 405`，请向服务商核实是否支持 `POST /v1/live/sessions` 和 Live WebRTC。能查询模型列表只说明模型列表接口可用。若服务商提供独立的 Live 地址，更新 `base_url` 后重新编译和烧录。串口命令 `live status` 显示最近一次失败原因，`live timing` 显示建连进度。

OLED 仅显示英文状态和音量条。未实现电量百分比、自动断电或声学回声消除。若扬声器声音触发了麦克风，请降低音量。
