# 源码来源与第三方声明

RawLens for Windows 以 [RawLens macOS 3.9.0](https://github.com/a86492135/RawLens-MacOS) 的 Banyan、Alder 和选片工作流为基础。macOS 版由 Jingtian.W 基于 [RawLens 2.0.5](https://github.com/9v7dvs8mp4-a11y/RawLens/tree/808e80aebc550dc6f727a3f98fef6fedc9129f22) 开发。原作者 9v7dvs8mp4-a11y 及各贡献者保留相应版权。Windows 版包含移植的 C++ 解码器、CPU 与 CUDA 显影、Qt 桌面界面、WIC 与 Windows 文件操作，源代码按 GPL-3.0-only 提供，不附带担保。

- [Windows 版完整源码](https://github.com/a86492135/RawLens-Windows) 与 [GNU GPL v3](LICENSE)。
- 动态链接 [Qt Base 6.8.3](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/qtbase-everywhere-src-6.8.3.zip)。Qt 与包含的第三方代码保留各自许可，发行包附带许可及归属说明。用户可以替换兼容的动态库。
- [zlib](https://zlib.net/) 用于解压 Deflate 数据。MinGW 构建包含相应的 GCC 运行库和线程库，适用各自许可及运行库例外。
- CUDA 由 NVIDIA 提供，仅 CUDA 构建使用。工具包和驱动按 NVIDIA 的条款另行提供。Windows 图像组件由系统或已安装的解码扩展提供。
- Photoshop、Lightroom、Camera Raw 及相机品牌的商标归各权利人所有。程序未捆绑 Adobe 应用或相机配置文件。样片及用户原片不随源码发布。
