<p align="center"><img src="docs/RawLens.png" width="100" alt="RawLens 白底光圈与星标"></p>
<h1 align="center">RAWLens</h1>
<p align="center">在 Mac 和 Windows 上浏览 RAW、核对焦点、标记星级并拷贝选中的照片。</p>
<p align="center"><a href="https://github.com/a86492135/RAWLens/actions/workflows/desktop.yml"><img alt="构建与测试" src="https://github.com/a86492135/RAWLens/actions/workflows/desktop.yml/badge.svg"></a></p>

## 下载 3.9.0

| 平台 | 下载 | 使用说明 |
| --- | --- | --- |
| macOS 13 及以上，Apple Silicon | [正式版 DMG](https://github.com/a86492135/RAWLens/releases/tag/v3.9.0) | [Mac 操作与机型支持](macOS/README.md) |
| Windows x64 | [Preview 1，CPU 或 NVIDIA CUDA](https://github.com/a86492135/RAWLens/releases/tag/v3.9.0-preview.1) | [Windows 安装与快捷键](Windows/README.md) |

桌面版统一在 [RAWLens 发布页](https://github.com/a86492135/RAWLens/releases) 提供下载。Mac 正式版使用 DMG，Windows 预览版提供 CPU 和 CUDA 两种 ZIP。

**从旧版迁移**　旧客户端内置了原仓库地址，首次换版请从上表手动下载。已发布的 Mac 3.9.0 安装包保留原图标。当前源码已采用白底光圈图标。

## 从源码构建

请检出完整仓库。两个客户端都从 [VERSION](VERSION) 读取应用版本，从 [Shared](Shared) 引用无损 DNG 解码、缓存、对焦区域解析和引擎版本，并用同一张 [1024 像素图标](docs/RawLens.png) 生成 ICNS 和 ICO。Banyan 和 Alder 独立编号。Metal、CUDA、相机文件适配与窗口交互按平台维护。

### macOS

在 Apple Silicon Mac 上安装 Xcode 命令行工具和 Python 3，在仓库根目录运行以下命令。默认采用本机临时签名。

~~~sh
out="$(mktemp -d)"
bash macOS/Tests/run.sh --native-only
FAST=1 bash macOS/build.sh "$out/RawLens.app"
~~~

[测试说明](macOS/Tests/README.md)包含使用 Metal 真机验证显影的步骤。

### Windows

按 [Windows 构建说明](Windows/README.md) 准备 Visual Studio 2022、Qt 6.8.3、CMake、Ninja 和 vcpkg。在 PowerShell 7.2 或更高版本中设置 QT_ROOT_DIR 和 VCPKG_ROOT 后运行以下命令。

~~~powershell
cd Windows
./scripts/build.ps1 -Backend CPU
~~~

安装 CUDA Toolkit 12.8.1 后可把参数改为 CUDA 或 Both。打包结果位于 Windows/dist。无独立显卡的构建机只能验证 CUDA 编译和 CPU 回退。可在兼容的 NVIDIA 设备上运行 `./build/CUDA/test_alder.exe --require-cuda` 核对 GPU 结果。

## 源码与许可

合并起点为 [macOS 706cfb8](https://github.com/a86492135/RAWLens/commit/706cfb8e6370eb1aa4dd4802442a3c036ebe921d) 和 [Windows 81fa6e1](https://github.com/a86492135/RAWLens/commit/81fa6e1ae130b38a4cf27e053fb9b8d32ef18143)。保留两端原有的发布记录和版权声明。

[GPL-3.0-only](LICENSE) · [macOS 第三方声明](THIRD_PARTY.md) · [Windows 第三方声明](Windows/THIRD_PARTY.md)
