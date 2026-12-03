# IOS2Android

**简体中文** | [English](README.en.md)

IOS2Android 将 ARM64 iOS 应用转换为 Android APK。原应用的 ARM64 代码嵌入 ELF，由兼容运行库执行。运行库实现部分 Darwin、Objective-C 和 iOS 系统框架接口，通过 Android 宿主提供窗口、输入、网络和音频等能力。Metal 使用 Vulkan 后端，着色器转换与应用打包在构建时完成。

项目仍在开发中，**尚未完整实现全部 iOS 接口及其到 Android 的转换**。应用能否运行取决于使用的接口、镜像格式和着色器，需要针对具体版本进行适配和验证。构建成功不代表所有功能均可用。

## 目录结构

```text
IOS2Android/
├── porter/                    离线构建工具
│   ├── __main__.py            命令行入口
│   ├── build.py               配置、适配加载与构建流程
│   ├── files.py               文件操作与缓存
│   ├── bundle/                IPA 元数据、字体、NIB 和 CoreUI 资源
│   ├── image/                 Mach-O 处理、镜像补丁、接口索引与展开信息
│   ├── shaders/               Metal/AIR/GLSL 解析、转换与打包
│   └── android/               编译、APK 打包与签名
├── runtime/                   兼容运行库
│   ├── core/                  Darwin ABI、Objective-C、调度与对象生命周期
│   ├── frameworks/            iOS 系统框架接口
│   ├── backends/vulkan/       GPU 命令、资源、管线与呈现
│   ├── contracts/             Metal descriptor 定义
│   ├── include/i2a/           运行库扩展接口
│   ├── diagnostics/           运行诊断
│   └── support/               纹理解码等辅助代码
├── host/android/              Android 宿主
│   ├── java/                  Activity 与平台接口
│   ├── res/                   样式与资源
│   └── templates/             AndroidManifest 模板
├── pyproject.toml             Python 项目与依赖配置
├── LICENSE                    非商业使用许可
├── NOTICE                     署名与来源通知
├── README.md                  中文说明
└── README.en.md               英文说明
```

## 参考项目

| 项目 | 简介与参考内容 |
|---|---|
| [nx2android](https://github.com/shirai91/nx2android) | 将 Nintendo Switch 程序移植到 Android 的项目。本仓库参考其离线构建流程与宿主分层。 |
| [Maclator](https://github.com/linuxkid473/maclator) | macOS 程序兼容运行项目。本仓库参考其 ABI 与 descriptor 元数据预计算、资源生命周期管理。 |
| [CARParser](https://github.com/Timac/CARParser) | Apple CoreUI `.car` 资源解析工具，用于参考资源格式与字段定义。 |

## 构建

当前构建环境为 Windows，使用 Python 3.11+、JDK、Android NDK r27d、SDK Build Tools 35 和 API 35。Python 依赖列于 `pyproject.toml`；原生依赖、着色器工具、Android 包信息和签名身份通过外部 JSON 配置指定，工具链与依赖需自行准备。

输入应包含受支持的未加密 ARM64 Mach-O。在仓库根目录运行：

```bash
python -B -m porter inspect ../local/app.ipa
python -B -m porter build ../local/app.ipa   --workspace ../local   --config ../local/config.json   --variant dev
```

命令包括 `inspect`、`build`、`check-core` 和 `shader`，完整参数见 `python -B -m porter --help`。`check-core` 仅编译核心运行库。`--variant dev|release|all` 选择构建变体，dev 启用 Android 调试，release 关闭调试。

通用层实现平台行为；应用补丁、第三方 SDK 桥接、资源替换和专用着色器规则由外部适配器提供，通过 `--adapter ../local/adapters/app` 加载。IPA、工具链、配置、签名密钥、适配器和构建产物均放在仓库外。

未提供专用着色器规则时，构建器尝试从包内 `.metallib` 提取 AIR，转换已支持的入口并校验 SPIR-V。未知编码或不支持的指令会停止构建。用于启动诊断的 dev 配置可显式启用 `android.host.allow_incomplete_shaders`；未转换的库在调用时返回错误，release 要求完成转换。

资源通常直接从 APK 读取，真实文件路径按需提供。可选的 `textures` 配置支持 PVR3 PVRTC1 到 ETC2 的构建期转换，需安装对应 Python extra，并确认应用支持目标格式。

APK 输出到外部工作区的 `out/<application-id>/<CFBundleVersion>/dev|release/`，构建缓存位于 `build/`，按版本和变体隔离。外部适配器可指定 APK 文件名。应用每次进程启动重写 `Android/data/<包名>/files/crash.log`，随后追加异常和崩溃；定位问题时需使用同版符号文件。

## 兼容范围

运行目标为 ARM64 Android 9 及以上版本。平台服务和图形能力受系统版本、设备服务及 Vulkan 驱动影响；构建通过后仍需在目标设备验证启动、交互与绘制。

- **镜像与语言**：支持 ARM64 Mach-O、多镜像依赖、Objective-C 消息分派、反射和消息转发。加密镜像、chained fixups、运行时新镜像加载和完整 Swift 桥接尚不支持。
- **Foundation**：覆盖容器、字符串、KVC/KVO、键控归档、日历、进度与操作队列。部分原生子类、旧式归档及并发生命周期语义仍有缺口。
- **UIKit**：覆盖 Scene、NIB、约束布局、Traits、导航、手势、TextKit 和表格批量更新。完整跨显示坐标、Core Animation、自定义呈现及部分编辑交互仍不完整。
- **图形**：Metal 转 Vulkan 支持图形与计算命令、资源同步、批量提交、逐场景呈现和部分 MSAA resolve。AIR 转换、非整组派发及部分深度/模板组合仍有限制。
- **媒体与设备**：支持音频解码、像素缓冲、H.264 写入、相册及部分设备服务。实时 AudioQueue、完整混音、后台录制和部分定位能力尚未实现。
- **网络与安全**：支持 HTTP 任务与缓存、TLS、RSA/EC、撤销策略、共享容器和钥匙串。后台恢复、完整认证与存储语义仍受宿主平台限制。

iOS 专属账号、支付、推送和平台标识需要对应的宿主服务。兼容范围随实现演进，具体应用版本仍需独立验证。

## 许可与署名

本项目采用 [PolyForm Noncommercial 1.0.0](LICENSE) 许可。

**本仓库供学习、研究和非商业开发使用，不允许用于商业用途或盈利活动。** 许可允许非商业使用、修改、分发和代码引用，完整条款见 `LICENSE`。

原始仓库：[ThatSkyOldServer/IOS2Android](https://github.com/ThatSkyOldServer/IOS2Android)。引用本项目代码时，须注明原作者或原始仓库。

## 分发规则

- 允许出于非商业目的复制、修改和分发本项目，包括源码、编译产物及修改版本。
- 每次分发必须提供 `LICENSE` 许可文本或其官方链接，并保留 [NOTICE](NOTICE) 中所有以 `Required Notice:` 开头的署名行，包括作者和原始仓库地址。
- 分发和后续使用均须遵守非商业限制，不得将本项目或修改版本用于商业用途或盈利活动，也不得以允许商用的许可重新发布本项目代码。
- 第三方工具、库与 SDK 保留各自的许可及署名要求。本许可不授予原 iOS 应用、应用资源或第三方依赖的分发权利；如需一同分发，须另行取得授权或满足其适用许可。

运行时 LZFSE 解码器来自 Apple，使用 [BSD-3-Clause 许可](third_party/lzfse/LICENSE)；其许可文本也随 APK 打包。

完整授权条件以 `LICENSE` 为准。
