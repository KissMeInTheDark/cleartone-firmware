# ClearTone Firmware

简体中文 · [English](README.en.md) · [拾音与接线](docs/acoustics.md) · [播放与续传](docs/playback.md) · [研发进度和验收](docs/progress.md)

**为听书与长时间聆听设计的无屏网络音箱固件。** 目标板为微雪 Waveshare ESP32-S3-AUDIO-Board v1.1（N16R8）。本项目配合同一 GitHub 账号下的 `cleartone-server` 工作。第一阶段处于工程验证期，还没有实机声学合格结论。

**v0.3.0** 在同名 Wi-Fi 中优先选择强信号接入点，将双麦采集和语音前端处理分配到两个核心，缓存充足后分批预取。H 候选版在目标板上连续静音播放 8 小时，未出现 DMA 丢块或播放断供。另做的 40 次媒体断流均从完整包边界恢复。详见[实测条件与待验证项目](docs/progress.md)。

## 下载和刷机

1. 打开本仓库主页右侧的 **Releases**，进入标有 **Latest** 的版本，在 **Assets** 下载 **`cleartone-esp32s3.zip`** 和校验清单 `SHA256SUMS`。公开仓库无需登录。跳过 GitHub 自动生成的 `Source code` 源码包。
2. [核对 ZIP 校验值](docs/build.md)并解压。包内不含网络凭据。在服务端部署目录执行 `docker compose exec server cleartone keys`，只把 `CT_DEVICE_KEY` 的值填入本机 `device.ini` 的 `device_key`，再填写 Wi-Fi 和服务地址。
3. 先备份设备，再用桌面 Chrome 或 Edge 打开 `flash.html`，按[图形刷机说明](docs/flash.md)选择同包的 `merged.bin`、填好的 `device.ini` 和正确的 USB 串口。以后只换网络或服务地址，选择“仅更新配置”。

无需安装 ESP-IDF 或配网应用。需要指定提交的构建时，登录 GitHub 后可下载保留 14 天的 Actions 构建包。另见 [Fork、本地打包和发布指南](docs/build.md)。

没有有效网络配置时，设备会离线执行一次 60 秒静音自检，保持功放关闭。只有配置有效且收到播放目标后才允许出声。

公开编译参数位于 [config/audio.ini](config/audio.ini)。只调整增益、麦距和单双麦模式时改这里。网络参数永远不要提交到仓库。

## 为什么开发

听书时，一个杯子放到桌上的声音就让播放停住，或是 Wi-Fi 抖动后重新读上一句，都会破坏持续收听。我们把体验拆成可测的三件事。

1. **能听见用户。** 两支麦克风和扬声器回采共用时钟，同步降采样，给回声消除器一个与麦克风对齐的参考。
2. **只在需要时暂停。** 设备在播放中持续做本地回声消除和唤醒词识别。敲击或一般语音活动没有暂停权限。双麦配置下，只有 WakeNet 确认通道才进入四秒本地收听。实际误唤醒率需要声学测试。
3. **让网络抖动尽量留在缓存中。** 网络和音频输出分任务运行，最多预取 60 秒，断线只从已收齐的包之后继续。输出和采集在暂停、切换与等待数据时仍保持时钟。

## 能力与边界

| 能力 | 当前行为 |
| --- | --- |
| 麦克风 | ES7210 四槽采集，双麦 + 硬件参考，支持单麦对照。24 kHz 同步转换为 16 kHz，送入 ESP-SR AFE |
| 唤醒 | 默认英语 **Jarvis**。确认后保留 600 ms 预卷和四秒处理后音频，易失内存内覆盖，不上传、不写卡。窗口结束后保持原有暂停状态或继续 |
| 播放 | ES8311 单声道，24 kHz PCM16 输出。接收服务端 48 kbit/s Opus 定长流，2 秒起播水位、断供后 5 秒恢复水位，短尾单独处理 |
| 控制 | K1 加、K2 暂停或继续、K3 减。网页管理端可选曲、停止和调音量。开机功放关闭，服务端默认目标音量 5，0 静音，上限 60 |
| 诊断 | 串口每五秒汇总采集与播放计数，网络任务还会输出无线质量、双核负载和堆余量。向服务端报告电平、削顶、唤醒、缓存、重试、断供与错误码。网页显示实际回报和控制目标 |
| 暂未提供 | 语义指令、语音识别、语音合成、对话模型、语音报错、SD 缓存、断电书签、自动连章、蓝牙、LCD、配网应用、OTA、多设备管理 |

**硬件范围**　仅针对上述板型与接线开发。16 MB Flash、8 MB 八线 PSRAM、ES7210、ES8311、TCA9555、板载双麦与硬件回采都是当前配置的前提。LCD 不用接。其他批次、开发板、外接麦克风组合和不同回采电路没有验证。核对[厂商资料](https://docs.waveshare.net/ESP32-S3-AUDIO-Board/)和[板级测量说明](docs/acoustics.md)。

## 开发者使用 ESP-IDF

刷机包通过独立配置分区 `ctconfig` 提供网络设置。只有该分区全为空白时才回退到以下 SDK 设置。分区有内容但校验失败时保持离线，不混用两处凭据。

安装 [Espressif ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/get-started/index.html) **v6.1.1** 和 esp32s3 工具，进入已导出 IDF 环境的终端。在本仓库根目录执行，首次需要访问公开组件仓库。`dependencies.lock` 固定组件版本。

~~~sh
idf.py set-target esp32s3
idf.py menuconfig
idf.py build
~~~

首次设置目标可能重建配置。升级已有 SDK 工程时先私下备份原配置，在干净目录按新默认值构建，详见[构建说明](docs/build.md)。之后修改参数只需重新运行 `menuconfig` 和 `build`。进入 **ClearTone** 菜单，按下表填写。按 S 保存到本机 `sdkconfig`。不填写网络项也可编译和运行离线声学检查。

| 配置名（省略 CONFIG_CT_） | 默认值与说明 |
| --- | --- |
| WIFI_SSID / WIFI_PASSWORD | 留空。2.4 GHz 网络，名称 1–32 字节，密码最多 63 字节 |
| SERVER_URL | 留空。填设备可达的 HTTPS 源地址，例如 `https://speaker.example.org`，可带端口，不带路径、尾部斜线、查询串或账号。需要受信任证书和网络时间，HTTPS 模式使用 `pool.ntp.org` 校时 |
| DEVICE_KEY | 留空。在服务端部署目录执行 `docker compose exec server cleartone keys`，只填 `CT_DEVICE_KEY` 的值。直接运行 Go 服务程序时取同名环境变量。限 32–96 个字母、数字、短横线或下划线。管理员密钥不能写入固件 |
| ALLOW_HTTP | 默认关闭。只在隔离的测试局域网启用，HTTP 会明文传输密钥和媒体。不要把回环地址填入板子 |
| MIC_GAIN / REF_GAIN | 30 / 27 dB，允许 0–37，按实际电平和削顶调整 |
| MIC_DISTANCE_MM | 40 为调试初值，允许 10–250。请根据两支麦克风声孔中心距离实测校准 |
| SINGLE_MIC | 默认关闭。开启后仅使用 MIC1 和回采，便于定位第二麦克风或阵列问题 |

### 写入和首次检查

先备份设备及可恢复镜像，确认是目标开发板和正确串口。此项目的 16 MB 分区表会写入工厂应用与模型，可能覆盖板上数据。以下指令使用实际串口替换 `PORT`，不要只刷应用。

~~~sh
idf.py -p PORT flash monitor
~~~

- 串口确认四槽输入、模型名、AFE 管线和电平。出现 `Offline acoustic mode` 时检查四个网络项与明文开关。运行时无配网热点，无需手机应用。
- 先把输出调到最低合适音量。通过服务端 Web 页点播准备好的曲目，观察回采随播放变化、缓冲增长、断供计数和错误码。确认设备播放后说 Jarvis，观察临时暂停和恢复。K2 主动暂停必须保持。
- 使用 SDK 内建参数时配置改变后重新构建并烧写。`sdkconfig`、构建目录、固件、串口日志和调试转储都可能包含敏感信息。凭据编入镜像，不具备物理防提取保障。使用独立测试网络及可轮换的专用密钥。不要共享个人构建。

## 工程与贡献

- [进度、测试矩阵、验收门槛](docs/progress.md) · [回声与唤醒实验](docs/acoustics.md) · [错误码与断网复测](docs/playback.md) · [参与开发](CONTRIBUTING.md) · [安全说明](SECURITY.md)
- 代码路径为 `main/board.cpp`（硬件）、`acoustic.cpp`（采集和唤醒）、`player.cpp`（预取和解码）、`main.cpp`（设备控制与诊断）。`tests/` 为可在 PC 上运行的边界测试。GitHub Actions 在推送和拉取请求上执行测试和空配置构建。
- **开发声明**　使用 OpenAI Codex（GPT-6）协调开发、集成、测试和文档，GPT-6.3 Astra（high）协作实现音频与 Web 模块。运行时无需大语言模型或模型服务密钥。WakeNet 属于本地唤醒模型。
- 项目原创代码采用 [0BSD](LICENSE)。[第三方组件与模型](NOTICE.md) 各自保留原授权，Git 源码不附带个人音频，构建出的刷机包包含目标板所需的唤醒模型和第三方声明。
