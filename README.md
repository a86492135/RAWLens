<!-- RAWLens showcase: keep this section and its artwork across releases. -->
<p align="center"><img src="docs/RawLens.png" width="88" alt="RAWLens 白底光圈星标图标"></p>
<h1 align="center">RAWLens</h1>
<p align="center"><strong>从一整张卡的连拍里，挑出合焦的那一张。</strong></p>
<p align="center">
  <a href="https://github.com/a86492135/RAWLens/releases/latest"><strong>下载 macOS 与 Windows 版</strong></a>　·
  <a href="macOS/README.md">Mac 使用指南</a>　·
  <a href="Windows/README.md">Windows 使用指南</a>　·
  <a href="macOS/Tests/CameraCoverage.md">机型与样片</a>
</p>

<p align="center">
  <a href="docs/RawLens-Home.jpg"><img src="docs/RawLens-Home.jpg" width="100%" alt="RAWLens 首页，日照金山背景与存储设备、最近打开的文件夹入口"></a>
</p>
<p align="center"><sub>macOS 3.8.0 首页 · 从存储卡打开照片，或把文件夹拖入窗口。磁盘与最近打开的目录为演示数据。</sub></p>

## 选瞬间，看细节

<p align="center">
  <a href="docs/RawLens-Moment.jpg"><img src="docs/RawLens-Moment.jpg" width="49%" alt="选瞬间，战斗机掠过暮色中的凝结云"></a>
  <a href="docs/RawLens-Detail.jpg"><img src="docs/RawLens-Detail.jpg" width="49%" alt="看细节，雪地赤狐的眼睛与毛发"></a>
</p>
<p align="center"><sub>这两张为 AI 生成的宣传图。下方显影对比使用相机实拍原片。</sub></p>

用胶片条快速翻过一组连拍，放大检查焦点。打星或标记保留后，按筛选结果把选中的照片拷到指定目录。同名的 JPG 和 RAW 可以成对浏览。

## 同一张 RAW，放大看差别

<p align="center">
  <a href="docs/RawLens-3.2.0-ACR.png"><img src="docs/RawLens-3.2.0-ACR.png" width="100%" alt="战斗机实拍，左侧 RAWLens 3.2.0 Metal，右侧 Adobe Camera Raw 18.7，点击查看原图"></a>
</p>
<p align="center"><sub>Sony α1 II　·　400 mm　·　f/8　·　1/2000 s　·　ISO 400　·　<a href="docs/RawLens-3.2.0-ACR.png">查看原图</a></sub></p>

上方精修全图仅供构图参考。下方两组细节来自同一张 `DSC07926.ARW`。左侧为 **RAWLens 3.2.0 Metal**，右侧为 **Adobe Camera Raw 18.7（Adobe 颜色）**。两侧曝光补偿均为 0 EV，未套用精修参数，未使用 AI 降噪或输出锐化。

## Windows 单张视图

<p align="center">
  <a href="Windows/resources/Windows-preview.png"><img src="Windows/resources/Windows-preview.png" width="100%" alt="Windows 客户端单张视图，显示直方图、星级与底部胶片条"></a>
</p>
<p align="center"><sub>Qt 离屏测试截图，示例 JPEG 取自内置背景。实际字体与窗口外观可能略有不同。</sub></p>
<!-- /RAWLens showcase -->

## 下载与安装

[打开最新版本的 Assets](https://github.com/a86492135/RAWLens/releases/latest)　·　[历史版本](https://github.com/a86492135/RAWLens/releases)

| 平台 | 选择哪个文件 | 安装方式 |
| --- | --- | --- |
| macOS 13 及以上，Apple Silicon | `arm64.dmg` | 打开磁盘映像，把 RawLens 拖入「应用程序」。 |
| Windows 10 / 11 x64 | `Windows-x64-CPU.zip` | 完整解压后运行 `RawLens.exe`。不确定显卡型号时选这个包。 |
| Windows x64，配备兼容的 NVIDIA 显卡 | `Windows-x64-CUDA.zip` | 完整解压后运行 `RawLens.exe`。无法使用 CUDA 时会回退到 CPU。 |

**[3.9.0](https://github.com/a86492135/RAWLens/releases/tag/v3.9.0)**　Mac 为正式版，保留原图标。Windows 两个 ZIP 均为未签名的 Preview 1，建议先使用原片副本试用。旧客户端内置原仓库地址，请从上方发布页手动下载。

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

合并起点为 [macOS 706cfb8](https://github.com/a86492135/RAWLens/commit/706cfb8e6370eb1aa4dd4802442a3c036ebe921d) 和 [Windows 81fa6e1](https://github.com/a86492135/RAWLens/commit/81fa6e1ae130b38a4cf27e053fb9b8d32ef18143)。保留两端的 Git 历史和版权声明。参见[桌面版发布流程](docs/RELEASING.md)。

[GPL-3.0-only](LICENSE) · [macOS 第三方声明](THIRD_PARTY.md) · [Windows 第三方声明](Windows/THIRD_PARTY.md)
