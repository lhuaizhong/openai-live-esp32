# Bread Compact Wi-Fi S3CAM

按小智 [bread-compact-wifi-s3cam](https://github.com/78/xiaozhi-esp32/tree/main/main/boards/bread-compact-wifi-s3cam)
的默认独立 I2S 接线和 ST7789 竖屏配置接入本项目。使用本项目的 Live 会话、Wi-Fi 和凭据流程。
默认按 **ESP32-S3 N16R8（16 MB Flash、8 MB 八线 PSRAM）** 构建，请先核对模组丝印。
其他容量或四线 PSRAM 需要调整 sdkconfig.defaults 和分区表。

## 接线

下表数字为 GPIO。所有模块共地，麦克风使用左声道，功放选择左声道或混合输入。

| 外设 | 信号与 GPIO |
| --- | --- |
| I2S 麦克风，例如 INMP441 | WS 1，SCK 2，SD 42，L/R 接地 |
| I2S 功放，例如 MAX98357A | DIN 39，BCLK 40，LRC 41 |
| OV3660 / OV2640 | D0 至 D7 依次为 11、9、8、10、12、18、17、16 |
| OV3660 / OV2640 控制 | XCLK 15（20 MHz），PCLK 13，VSYNC 6，HREF 7，SDA 4，SCL 5，PWDN 和 RESET 无 GPIO 控制 |
| ST7789 240×320 IPS | SCLK 19，MOSI 20，DC 47，RST 21，CS 45，背光 38 高电平点亮 |
| 控制 | BOOT 0 低有效，WS2812 状态灯 48 |
| UART0 | TX 43，RX 44，115200 波特 |

**GPIO19、20 已接 LCD，运行时请使用板载 USB 转串口或外置 3.3 V UART 转接器。**
避免在这两根线上同时连接原生 USB 和屏幕。参考配置中的共用时钟 I2S 接法会与摄像头的 GPIO4–7 冲突。
参考板的摄像头为 OV2640，实测板为 OV3660，驱动会自动识别。
其他尺寸的屏幕和 GPIO14 示例灯控未启用。

## 构建和烧录

先激活 ESP-IDF 5.5.6 的 ESP32-S3 工具环境。在仓库外准备纯文本 api-key 和
wifi.json，后者内容例如 `{"networks":[{"ssid":"YOUR_SSID","password":"YOUR_PASSWORD"}]}`。
也可以直接运行 `python3 tools/configure_xingzhi.py` 交互填写这两个共用文件。
从仓库根目录运行以下命令。

```sh
python -m pip install 'idf-component-manager==2.5.2'
python tools/prepare_s3cam.py \
  --key-file "$HOME/.config/openai-live-esp32/api-key" \
  --wifi-file "$HOME/.config/openai-live-esp32/wifi.json"
export LIVE_VOICE_PRIVATE_DIR="$HOME/.cache/openai-live-s3cam/private"
export LIVE_PEER_DEPS_DIR="$HOME/.cache/openai-live-s3cam/vendor/peer"
idf.py -C examples/s3cam build
```

可用准备脚本的 `--base-url` 指定兼容的 HTTPS API 地址。默认包含中文字体。
固件含有 API 密钥和 Wi-Fi 密码，请勿公开固件、备份或构建目录。

确认串口和 Flash 容量后，将 YOUR_PORT 换成实际 UART 端口。以下备份命令针对 16 MB Flash。
烧录会更换应用和分区表，请先保存原固件。

```sh
umask 077
python -m esptool --port YOUR_PORT read_flash 0 0x1000000 "$LIVE_VOICE_PRIVATE_DIR/factory-backup.bin"
idf.py -C examples/s3cam -p YOUR_PORT flash monitor
```

## 唤醒、语音和闹钟

联网版与 Xingzhi 共用会话和管理逻辑。升级旧固件时请执行完整的 `flash`，同时更新分区表、应用和位于 `0x810000` 的 WakeNet 模型。使用旧构建目录时请重新生成 sdkconfig，确保启用 `CONFIG_SR_WN_WN9_NIHAOXIAOZHI_TTS`。

- 待机时说“你好小智”或短按 BOOT，听到就绪提示音后开始说话。说“再见”“结束对话”或短按 BOOT 可断开。默认静默 30 秒后退出，可在控制台调整。
- 首次启动音量为 80%。说“现在音量是多少”“音量调到 50%”“大声一点”可查询、设置或增减当前音量。重启使用网页保存的启动音量。
- 可说“十分钟后提醒我”“明早七点设闹钟”“查询闹钟”“取消 2 号闹钟”。设备校时后最多保存 8 个一次性闹钟，断电后保留。响铃十秒或短按 BOOT 停止，铃声音量最低为 30%。
- 视觉问答与语音工具可同时使用。语音工具需要服务端支持 Responses 工具调用。

## 管理热点与网页

运行中长按 BOOT 两秒，屏幕显示热点名、八位密码和六位 ADMIN 口令约 30 秒。松开不会启动会话。串口 `live web` 也能查看口令。

连接设备常开的 S3CAM 热点后打开 [热点管理页](http://192.168.4.1/)。同一局域网可打开 [s3cam.local](http://s3cam.local/) 或通过 `live ip` 查询 IP。请在可信网络中使用 HTTP 管理页。

控制台可管理 Wi-Fi、静态 IP、热点、管理口令、模型、启动音量、唤醒和闹钟。配置保存在 NVS，保存后重启。更新固件后如需重新导入编译时的网络和 API 配置，可使用 `live web-import`。

- 代理支持 HTTP CONNECT 和 SOCKS5。HTTP 代理用于信令，语音直连。SOCKS5 需要 UDP 中继。可测试连接并选择是否代理外网 MCP。
- 在“外部工具”添加 Streamable HTTP 地址和可选的 Bearer 令牌，测试连接并发现工具，勾选允许的工具后保存。最多配置 8 个服务器，可停用、删除或重新发现工具。仅授权可信工具，模型可按语音请求调用它们。

## 验收

1. 上电后确认背光、状态文字和网络连接。连上 Wi-Fi 后屏幕显示“就绪”，状态灯变绿。用 `live timing` 检查 TLS 预连接，`ready=1` 表示握手成功。API 鉴权在启动会话时进行。
2. 在 UART0 逐行发送 `live status`、`live audio-test`，检查声音。默认音量 80%，可用 `live volume 30` 调节。无麦克风输入时检查 L/R 和 WS、SCK。
3. 按下并松开 BOOT 开始会话，再按一次结束。观察字幕和串口 `live status` 中的 mic、tx、rx、played。还可使用 `live start`、`live stop`、`live mute` 和 `live unmute`。
4. 用 `live photo-test` 检查拍照日志，再在会话中问“我手里拿着什么？”。视觉请求会按需拍摄并向后端提交一张 QVGA JPEG，单张上限 10 KB。拍照完成后释放驱动。没有连续视频或本地预览。

## 离线硬件自检版

此模式不读取 API 密钥，不启动 Wi-Fi，也不初始化 NVS。需先激活 ESP-IDF 5.5.6，
按上面的说明安装组件管理器。从仓库根目录运行以下命令。

```sh
export LIVE_PEER_DEPS_DIR="$HOME/.cache/openai-live-s3cam/vendor/peer"
python tools/prepare_peer.py "$LIVE_PEER_DEPS_DIR"
idf.py -C examples/s3cam -B build-offline -DS3CAM_OFFLINE=ON build
idf.py -C examples/s3cam -B build-offline -DS3CAM_OFFLINE=ON -p YOUR_PORT flash monitor
```

上电检查中文和从左至右红、绿、蓝、白四色条。按下并松开 BOOT，或从 UART0
发送一行 `test`。设备会播放约 1 秒的 500 Hz 测试音，屏幕显示安静时和播放时
麦克风测得的 500 Hz RMS 值。后者明显较大说明麦克风检测到了测试音。
然后拍摄一张照片并在屏幕上显示 160×120 的预览。可重复按键测试。
串口命令 `photo` 单独拍照，`status` 查看运行状态。照片只保存在 RAM 中，复位即清除。
