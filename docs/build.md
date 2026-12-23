# 从 Fork 或本地源码生成刷机包

[English](build.en.md) · [本地刷机](flash.md) · [返回](../README.md)

## 选一条最合适的路

| 我想做什么 | 方法 | 本机要求 |
| --- | --- | --- |
| 使用现成包 | 从已成功的 Actions 运行下载 `cleartone-esp32s3.zip` | 登录 GitHub，桌面浏览器 |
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
4. 等待 **host** 和 **esp32s3** 两个任务都成功。打开这次运行的摘要页，在 **Artifacts** 下载 `cleartone-esp32s3.zip`。检查运行的提交是否与配置变更一致。默认保留 14 天，过期可重新运行。
5. 解压后按[本地刷机说明](flash.md)填写 `device.ini`，用同包的 `flash.html` 刷写。拿到的是开箱可用的离线页面，刷机时无需 Node、Python、ESP-IDF 或配网应用。

## 路线 B · 下载源码后在本机打包

在仓库主页选择 **Code → Download ZIP**，解压，进入含 `Dockerfile` 的目录。检查 `config/audio.ini` 后运行。

~~~sh
docker buildx build --target assets --output type=local,dest=dist .
~~~

Docker 以隔离的 Node 和 ESP-IDF 阶段生成离线工具和镜像，结果在 `dist/cleartone-esp32s3.zip`。无须 Git 历史、远端账号或串口。第一次构建会下载工具链和公开组件，需预留数 GB 磁盘。资源有限时请使用 Fork 路线。

如已安装开发环境，可在已激活的 ESP-IDF 6.1.1 终端中使用以下命令，路径同上。

~~~sh
node --version
npm --version
python tools/bundle.py
~~~

两种构建均校验镜像与配置，打包入口都是 `tools/bundle.py`。不同机器的编译时间戳等可能不同，不能假定哈希完全一致。解压后可在目录执行 `sha256sum -c SHA256SUMS`。Windows 可以用 `Get-FileHash .\merged.bin -Algorithm SHA256` 与清单对照。

## 排查

- 找不到 Run workflow 时，确认工作流已位于默认分支，Actions 已启用，自己有写入权限。下载 [Actions 资产](https://docs.github.com/en/actions/how-tos/manage-workflow-runs/download-workflow-artifacts)需登录。
- 出现配置检查失败时，只在 `config/audio.ini` 中保留四个整数。`sdkconfig.defaults` 不能放联网字段。
- 没有识别到串口时，请先检查板型、浏览器、USB 线和串口驱动。运行日志不要公开原文。
- 合并镜像及模型仅面向指定乐鑫产品，二次分发前检查包内第三方授权。
