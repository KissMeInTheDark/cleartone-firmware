# 第三方组件 / Third-party software

原创代码使用 [0BSD](LICENSE)。ESP-IDF 与组件管理器按 [清单](main/idf_component.yml)和[锁文件](dependencies.lock)获取第三方代码、二进制库及模型。其授权分别适用，不会因为编入固件而改为 0BSD。

- [ESP-IDF v6.1.1](https://github.com/espressif/esp-idf/tree/v6.1.1) 与其组件使用各自附带的许可。
- [ESP-SR 3.0.0](https://components.espressif.com/components/espressif/esp-sr/versions/3.0.0/license) 与 [ESP Audio Codec 2.5.0](https://components.espressif.com/components/espressif/esp_audio_codec/versions/2.5.0/license) 附带面向乐鑫产品的专用许可条款。请核对 WakeNet 模型、组件子目录和其他间接依赖的许可及保留通知要求。
- 源码仓库不存放设备镜像和用户媒体。工作流生成的刷机包包含编译后的代码、WakeNet 模型、esptool-js、离线页面及 licenses/ 授权声明。二次分发成品前请随成品提供适用的许可、归属与必要材料。

Original code uses [0BSD](LICENSE). The [manifest](main/idf_component.yml) and [lockfile](dependencies.lock) resolve third-party source, binary libraries and models. Their licenses remain independent. ESP-SR and ESP Audio Codec include Espressif-specific terms. Check upstream notices and model conditions before distributing products. The downloadable kit includes compiled firmware, the WakeNet model, esptool-js and bundled notices in licenses/. No private media or credentials are included.
