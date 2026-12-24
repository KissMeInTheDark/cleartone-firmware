# 下载、构建和发布刷机包

[English](build.en.md) · [本地刷机](flash.md) · [返回](../README.md)

## 下载并校验最新版本

在仓库主页右侧打开 **Releases**，选择标有 **Latest** 的版本。展开 **Assets**，把 **`cleartone-esp32s3.zip`** 和同一版本的 **`SHA256SUMS`** 保存到同一个空目录。公开仓库无需登录。标为 `Source code` 的两个文件只含源码。

在该目录校验压缩包。Linux 执行 `sha256sum -c SHA256SUMS`。Windows PowerShell 执行 `Get-FileHash .\cleartone-esp32s3.zip -Algorithm SHA256`，将结果与清单中 ZIP 对应的值比较，忽略大小写。校验不符时请停止刷写，重新下载。

校验通过后解压到单独的目录，按[本地刷机说明](flash.md)填写空白的 `device.ini`。ZIP 内的另一份 `SHA256SUMS` 用于校验解压后的文件，不包含需要自行编辑的 `device.ini`。

## 选择构建方式

| 我想做什么 | 方法 | 本机要求 |
| --- | --- | --- |
| 使用最新发布版 | 从 Releases 下载已编译的刷机包 | 桌面 Chrome 或 Edge |
| 试用指定提交 | 从成功的 Actions 运行下载构建包，保留 14 天 | 登录 GitHub，需有仓库读取权限 |
| 自己调整麦克风增益或间距 | Fork 后编辑 `config/audio.ini`，使用自己的 Actions | 无需本地编译工具 |
| 只下载源码在本机打包 | Docker Buildx 一条命令 | Docker + Linux 容器，首次拉取镜像需联网 |
| 本地维护固件 | 在 ESP-IDF 终端运行脚本 | ESP-IDF 6.1.1、ESP32-S3 工具、Node.js 22 和 npm |

## 配置文件

`config/audio.ini` 是提交到仓库的**公开数值配置**。保持 `[audio]` 段和四个字段，修改值即可。公开构建发现未知字段或越界值会失败。

| 字段 | 默认 | 允许范围与用途 |
| --- | --- | --- |
| mic_gain_db | 30 | 0–37，麦克风输入增益，过高可能削顶 |
| reference_gain_db | 27 | 0–37，扬声器回采增益，观察 ref 与 clips |
| mic_distance_mm | 40 | 10–250，两麦克风声孔中心实测间距，默认是起始值 |
| single_mic | 0 | 0 使用双麦，1 使用 MIC1 与回采对照 |

`device.ini` 是下载后才编辑的**本机设备配置**。其中有 Wi-Fi 和设备密钥。公开工作流不读取 GitHub Secrets 中的这些值，不要把私人配置加入源码或工单。只换网络无需重编。打包命令使用隔离的 `build/portable.config`，不会采用项目根目录的本机 `sdkconfig`。

## 路线 A · GitHub Actions

1. 登录 GitHub，打开本仓库，右上角点 **Fork → Create fork**。
2. 打开自己 Fork 的 **Actions**。如果工作流被禁用，核对代码后启用。组织策略和 GitHub Actions 可用额度由仓库所有者控制。
3. 在 **Code → config → audio.ini** 点编辑，保存并提交到分支。推送会自动开始构建。保留默认值时可直接在 **Actions → Firmware & USB kit → Run workflow** 选择分支并运行。
4. 等待 **host** 和 **esp32s3** 两个任务都成功。打开这次运行的摘要页，在 **Artifacts** 下载同一次运行的 `cleartone-esp32s3.zip` 和 `SHA256SUMS`，按上文步骤先核对压缩包。检查运行的提交是否与配置变更一致。默认保留 14 天，过期可重新运行。
5. 解压后按[本地刷机说明](flash.md)填写 `device.ini`，用同包的 `flash.html` 刷写。拿到的是开箱可用的离线页面，刷机时无需 Node、Python、ESP-IDF 或配网应用。

## 路线 B · 下载源码后在本机打包

在仓库主页选择 **Code → Download ZIP**，解压，进入含 `Dockerfile` 的目录。检查 `config/audio.ini` 后运行。

~~~sh
docker buildx build --target assets --output type=local,dest=dist .
~~~

Docker 以隔离的 Node 和 ESP-IDF 阶段生成离线工具和镜像，结果为 `dist/cleartone-esp32s3.zip` 和 `dist/SHA256SUMS`。无须 Git 历史、远端账号或串口。第一次构建会下载工具链和公开组件，需预留数 GB 磁盘。资源有限时请使用 Fork 路线。

如已安装开发环境，可在已激活的 ESP-IDF 6.1.1 终端中使用以下命令，路径同上。

~~~sh
node --version
npm --version
python tools/bundle.py
~~~

从 v0.3.0 开始，`sdkconfig.defaults` 默认开启 FreeRTOS 运行统计，使用 ESP Timer 的微秒时钟和 64 位计数器。打包会检查这些选项和网络配置，并核对合并镜像的项目名、版本和配置分区边界。应用版本应与根目录的 `VERSION` 一致。

直接使用 ESP-IDF 的开发者请注意，已有的 `sdkconfig` 可能保留旧值。统计未启用时串口 `cpu0` 和 `cpu1` 显示 −1。先在本机备份私有参数，再在干净的源码目录按默认值构建，重新写入并启动后生效。使用 Release 包无需单独设置。

两种构建均校验镜像与配置，打包入口都是 `tools/bundle.py`。不同机器的编译时间戳等可能不同，不能假定哈希完全一致。解压后可在目录执行 `sha256sum -c SHA256SUMS`。Windows 可以用 `Get-FileHash .\merged.bin -Algorithm SHA256` 与清单对照。

## 维护者发布新版本

在自己的仓库启用 Actions，并确认有权推送标签。例如，发布 `0.3.0` 时，将仓库根目录的 `VERSION` 写成单行 `0.3.0`，不加 `v`。提交并推送该版本的改动，核对当前提交和 `origin` 指向的仓库，再为这个提交创建并推送同版本的 `vX.Y.Z` 标签。

~~~sh
git tag v0.3.0
git push origin refs/tags/v0.3.0
~~~

推送匹配的版本标签会触发自动发布。测试、构建和校验通过后，在 **Releases → Assets** 确认 `cleartone-esp32s3.zip` 和 `SHA256SUMS` 都已就绪。普通分支推送只生成 Actions 构建包。已用过的标签不得移动或复用，修复后请递增版本号并创建新标签。

## 排查

- 找不到 Run workflow 时，确认工作流已位于默认分支，Actions 已启用，自己有写入权限。下载 [Actions 资产](https://docs.github.com/en/actions/how-tos/manage-workflow-runs/download-workflow-artifacts)需登录。
- 出现配置检查失败时，只在 `config/audio.ini` 中保留四个整数。`sdkconfig.defaults` 不能放联网字段。
- 没有识别到串口时，请先检查板型、浏览器、USB 线和串口驱动。运行日志不要公开原文。
- 合并镜像及模型仅面向指定乐鑫产品，二次分发前检查包内第三方授权。
