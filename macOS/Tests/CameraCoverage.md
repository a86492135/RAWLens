# macOS 相机兼容性核对

选片时，文件扩展名决定照片能否进入 RAW 列表。解码器会读取文件头和相机元数据，再根据压缩方式、位深和数据布局选择解包路径。同一机身的不同拍摄模式可能走不同路径。

## 已核对的实拍样片

下表记录本轮本地测试的四种机身和样片布局。测试逐行比较默认路径与兼容路径的传感器数据，另用应用的 CPU 显影流程检查输出尺寸和直方图。这里的样片均产生完整图像。

| 元数据识别的机型 | 扩展名 | LibRaw 入口 | 解包尺寸 | 显影尺寸 |
| --- | --- | --- | ---: | ---: |
| Sony ILCE-1M2 | ARW | `sony_ljpeg_load_raw()` | 8704 × 6144 | 8660 × 5784 |
| Canon EOS R6 Mark II | CR3 | `crxLoadRaw()` | 6188 × 4120 | 6000 × 4000 |
| Nikon Z 8 | NEF | `nikon_he_load_raw()` | 5408 × 3608 | 5392 × 3592 |
| Nikon Z 9 | NEF | `nikon_he_load_raw()` | 5408 × 3608 | 5392 × 3592 |

解包与显影尺寸可能因有效像区裁切而不同。以上结果不覆盖同一机型的其他分辨率、压缩方式、连拍模式或固件组合，也不评估 GPU 显影质量、色彩准确度和对焦点数据。

## Banyan·榕 1.0.0 · 佳能与尼康补测

2026-12-27，在 Apple M1 Max 上用本地 SSD 副本逐行核对传感器采样值。另用同一份构建的 ParallelRaw，分别设置 `RAWLENS_BANYAN_COMPAT=1` 和恢复默认环境，每种模式先预热一次，再交替先后顺序各测 12 次，每次创建新实例，仅计 `unpack()`。未清空系统文件缓存。下表记录中位数，单位为毫秒。

| 样片 | 原始采样尺寸 | 默认解包路径 | 关闭 Banyan | 默认 | 逐行一致 |
| --- | --- | --- | ---: | ---: | --- |
| Canon EOS R5 C | 8352 × 5586 | CR3 协同 | 99.03 | 81.66 | 是 |
| Canon EOS R6 Mark II | 6188 × 4120 | CR3 协同 | 54.95 | 45.24 | 是 |
| Nikon Z8 | 5408 × 3608 | NEF HE 协同 | 56.31 | 20.42 | 是 |
| Nikon Z9 | 5408 × 3608 | NEF HE 协同 | 53.45 | 19.72 | 是 |
| Nikon Z8 | 8280 × 5520 | LibRaw · `nikon_load_raw()` | 575.95 | 575.47 | 是 |

最后一行两次走相同路径，微小差异视为计时波动。NEF HE 路径用 NEON 重建系数，部分 CR3 路径加速预测与残差读取。每行只代表这一份文件。原始采样尺寸不等于最终图像尺寸。这组对照衡量解包耗时，不衡量显影画质，也不能用于比较 Adobe 软件的速度。

## 目录、编译选项与文件入口

当前构建链接 LibRaw 0.23.0-Snapshot202611。其[相机表](../../third_party/LibRaw-202611/src/tables/cameralist.cpp)经本项目编译选项筛选后有 1,304 个条目，含机型别名、传感器和仅支持部分格式的条目。运行 [Decoders.cpp](Decoders.cpp) 可核对实际链接版本、ABI、功能位、以下 21 个品牌的条目数和代表机型。

| 相机表中的品牌 | 文件扫描入口示例 |
| --- | --- |
| Sony | ARW、ARQ、SRF、SR2 |
| Canon | CR3、CR2、CRW |
| Nikon | NEF、NRW |
| FujiFilm | RAF |
| Panasonic、Leica | RW2、RAW、RWL、DNG |
| Olympus、OM Digital Solutions | ORF |
| Pentax、Ricoh | PEF、DNG |
| Hasselblad、PhaseOne、Leaf、Mamiya | 3FR、FFF、IIQ、MOS、MEF |
| Sigma、Samsung | X3F、SRW、DNG |
| DJI、Apple | DNG |
| Minolta、Kodak、Epson | MRW、KDC、DCR、ERF |

[Workflow.swift](Workflow.swift) 在临时文件夹验证 30 种扩展名的大小写处理、扫描及 RAW 筛选。普通图片和非照片文件不应混入 RAW 筛选结果。原有 GPR、RWZ、ARI 文件入口也保留，但未验证这些格式的实拍解码。当前编译启用 X3F、JPEG 和 zlib，未启用 GPR SDK 和 Adobe DNG SDK。LibRaw 自带 DNG 解码器，无法据此推断支持全部 DNG 压缩方式或所有 ProRAW 文件。

Sony ARQ 的合成四通道 TIFF 样片不含内嵌预览，已验证进入完整显影流程。可在 [TIFF 识别逻辑](../../third_party/LibRaw-202611/src/metadata/tiff.cpp) 和 [ARQ 解包实现](../../third_party/LibRaw-202611/src/decoders/decoders_libraw.cpp) 查到对应入口。该测试不覆盖实拍合成文件的所有厂商标签。其他无实拍记录的品牌仅有机型表、文件名入口或部分合成数据验证。相机预览可见不代表已解出原始像素。

## 在仓库根目录复核

```sh
bash macOS/Tests/run.sh
```

附加本机的实拍文件路径可复核相应样片。测试读取原片，生成的样片和标记只写到本地测试目录。

```sh
bash macOS/Tests/run.sh "/path/to/sample.ARW" "/path/to/sample.CR3" "/path/to/sample.NEF"
```

仅运行不带实拍文件的命令时，输出的 `CATALOG` 行只代表本机链接库的相机表核对。附加原片后，请同时看实际机型、解包器、像素比较和显影输出。`embedded preview` 仅代表读取到内嵌图。
