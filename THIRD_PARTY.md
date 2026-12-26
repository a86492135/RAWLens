# 第三方代码与致谢

RawLens 自有代码采用 [GPL-3.0-only](LICENSE)。下列项目保留各自版权及许可。

## 源码来源

macOS 版由 Jingtian.W 在 [RawLens 2.0.5 的源代码快照](https://github.com/9v7dvs8mp4-a11y/RawLens/tree/808e80aebc550dc6f727a3f98fef6fedc9129f22) 基础上开发，沿用原项目的显影、GPU 和测试代码。原项目作者 [9v7dvs8mp4-a11y](https://github.com/9v7dvs8mp4-a11y/RawLens) 与各贡献者保留各自版权。受 GPL-3.0-only 约束的源码可按随附许可证再分发，不提供担保。

## macOS 解码依赖

- 2026-12-27，3.2.0 优化 SonyLossless.h 的双符号查表、Develop.metal 的色彩与轮廓重建、Metal.mm 的任务调度。项目自有代码仍遵循 GPL-3.0-only。macOS 与 iOS 使用同一份 RawLens 图标。

- 2026-12-27，3.1.1 修改 macOS/SonyARW.h 与 SonyLossless.h，通过单一读取线程和有界缓存并行解包 Sony 14 位无损分块。macOS/Develop.metal 与 Metal.mm 新增分层色度降噪、细线保护和曝光重绘支持。均为 GPL-3.0-only。保留 3.1.0 的 LibRaw 接口与兼容解码路径。

- 2026-12-27，3.1.0 引入 Banyan·榕。macOS/Banyan.h、BanyanRows.h、BanyanDNG.h、ParallelRaw.h 和 Sony 解码模块采用 GPL-3.0-only。随附 LibRaw-202611 的 libraw/libraw.h、src/decoders/unpack.cpp 与 dng.cpp 增加可选的像素读取接口，crx.cpp 增加特定佳能 CRX 分量的读取与预测重建，nikonhe.cpp 增加 NEON 系数重建和预测表边界检查。这些 LibRaw 文件内的修改按原文件许可提供。请配套编译应用和随附库，不要混用不同版本的 C++ 对象。

- RawLens 3.0.2 的 SonyARW.h 和 SonyLossless.h 在 macOS 目录下，随本项目按 GPL-3.0-only 提供。2026-12-27 在随附 LibRaw 的 libraw/libraw.h 增加可选的 decode_sony_tiles 接口，并在 src/decoders/decoders_libraw_dcrdefs.cpp 中接入。对完整的 Sony 512 × 512 分块，兼容解码中途出错时返回失败，避免显示不完整的图像。该接口改变了本地副本的 C++ 虚表，使用随附构建脚本一起编译库和应用。

- [LibRaw 0.23.0 Snapshot202611](https://github.com/LibRaw/LibRaw/tree/2dba47617082c23ac149d4840457c468f0f5e632) 取自 2026-12-21 的上游提交，收录在 third_party/LibRaw-202611。本构建选用 LGPL 2.1，保留版权声明及两个上游许可文件。X3F 代码的 BSD 条款见 LICENSE.X3F。
- 2026-12-23 对 src/decoders 下 crx.cpp、decoders_dcraw.cpp 和 decoders_libraw_dcrdefs.cpp 移植分量并行、独立位读取和 Sony 无损分块读取。对 fuji_compressed.cpp 与 pana8.cpp 保护共享读指针，对 nikonhe.cpp 加入内存、尺寸和并行错误检查。分块调度见 macOS/ParallelRaw.h。
- 2026-12-26 在 src/demosaic/dht_demosaic.cpp 中通过 Grand Central Dispatch 并行计算 DHT 相互独立的行，并在每个阶段之间响应取消。依赖相邻像素写入顺序的处理仍逐行执行。
- [libjpeg-turbo 3.2.2](https://github.com/libjpeg-turbo/libjpeg-turbo/tree/3.2.2) 为部分压缩 RAW 提供 JPEG 解码，使用 Apple Silicon NEON。third_party/libjpeg-turbo-3.2.2 保留 jpeg-static 所用上游源文件。sources.txt 与 arm64 配置取自部署目标 macOS 13 的静态构建。授权说明见 README.ijg 和 LICENSE.libjpeg-turbo.md。
- This software is based in part on the work of the Independent JPEG Group.
- macOS 使用系统 zlib、ImageIO、Metal 与 Core Image。随附完整构建脚本，可修改并重新链接这些源码依赖。

## Windows 构建与早期版本

- [LibRaw 0.22.3](https://www.libraw.org/) 提供 RAW 容器解析、元数据、解包及图像处理基础。感谢 LibRaw LLC 和所有贡献者。这里按 [LGPL 2.1](third_party/LibRaw-0.22.3/LICENSE.LGPL) 使用，保留上游 [CDDL 1.0](third_party/LibRaw-0.22.3/LICENSE.CDDL) 选项与 [版权说明](third_party/LibRaw-0.22.3/COPYRIGHT)。感谢 Dave Coffin 的 [dcraw](https://www.dechifro.org/dcraw/)、Jacek Gozdz 的 DCB 和 FBDD、Roland Karlsson 的 X3F 代码以及 Adobe DNG SDK 贡献的代码。各文件中的许可声明随源码保留。
- [zlib 1.3.1](https://zlib.net/) 提供压缩数据处理支持。感谢 Jean-loup Gailly 和 Mark Adler。见 [zlib 许可](third_party/zlib-1.3.1/LICENSE)。

本仓库仅收录构建所用的上游源码及相关文档。与 [LibRaw 官方源码包](https://www.libraw.org/data/LibRaw-0.22.3.tar.gz) 对照，RawLens 在 2026-12-22 整理发布时标记了以下改动。

| 文件 | 改动 |
| --- | --- |
| [crx.cpp](third_party/LibRaw-0.22.3/src/decoders/crx.cpp) | 优化 CRX 位读取、并行处理和 GPU 重建接口 |
| [decoders_dcraw.cpp](third_party/LibRaw-0.22.3/src/decoders/decoders_dcraw.cpp) | 让各解码实例单独持有位读取状态 |
| [decoders_libraw_dcrdefs.cpp](third_party/LibRaw-0.22.3/src/decoders/decoders_libraw_dcrdefs.cpp) | 2026-12-22，macOS 版为部分索尼无损 ARW 增加 512 × 512 分块并行解包，保留串行路径。2026-12-23，优化符合条件的 14 位分块的字节去填充和熵解码，保留原有并行读法作为回退 |
| [dng.cpp](third_party/LibRaw-0.22.3/src/decoders/dng.cpp) | 为符合条件的无损 JPEG RGB DNG 分块引入并行解包 |

## macOS 2.0.13 的解码模块

2026-12-23，macOS 版移植了 [LibRaw 上游的 Nikon HE 和 HE* 解码器](https://github.com/LibRaw/LibRaw/blob/2dba47617082c23ac149d4840457c468f0f5e632/src/decoders/nikonhe.cpp)，感谢 Alexey Danilchenko、Alex Tutubalin 与 LibRaw LLC。采用 GNU LGPL 2.1，保留原文件许可声明。构建时使用仓库中附带的源码。

- src/decoders/nikonhe.cpp 保留解码算法，适配 0.22.3 的类接口，在三个处理阶段分别使用 Grand Central Dispatch 并行处理独立分块，增加尺寸、内存和错误检查。
- src/decoders/decoders_libraw_dcrdefs.cpp 和 src/utils/decoder_info.cpp 在启用 RAWLENS_MAC_DECODERS 时使用内置 HE 实现。
- src/decoders/crx.cpp 在 macOS 上并行处理佳能 CRX 的独立分量，保护共享读指针并在异常时释放临时数据。

## 技术参考与工具

- 感谢 Troy Sobotka、EaryChow 和 [Blender](https://www.blender.org/) 社区公开的 AgX 工作。RawLens 在 [色调映射代码](src/raw_engine.cpp) 中独立实现相关数学变换。
- 感谢 [w64devkit](https://github.com/skeeto/w64devkit)、[MinGW-w64](https://www.mingw-w64.org/)、[GCC](https://gcc.gnu.org/) 与 [libgomp](https://gcc.gnu.org/onlinedocs/libgomp/) 提供 Windows 编译环境和 OpenMP 运行支持。
- 平台接口包括 Microsoft Direct3D 11、DirectCompute、Direct2D、DirectWrite、WIC 和 NVIDIA CUDA。仓库提供 RawLens 的着色器、CUDA 内核源码和生成的头文件，不附带显卡驱动、CUDA 工具链或 Adobe 相机配置文件。
