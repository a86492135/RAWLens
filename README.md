<p align="center">
  <img src="docs/RawLens.png" width="86" alt="RawLens 蓝绿色光圈图标">
</p>
<h1 align="center">RawLens 3.9.0 for macOS</h1>
<p align="center"><strong>从一整张卡的连拍里，挑出合焦的那一张。</strong></p>
<p align="center">构建 29　·　Apple Silicon　·　macOS 13 及以上　·　Jingtian.W</p>
<p align="center">
  <a href="https://github.com/a86492135/RawLens-MacOS/releases/tag/v3.9.0"><strong>下载 3.9.0 与查看发布说明</strong></a>　·
  <a href="macOS/使用说明.txt">使用说明</a>　·
  <a href="macOS/Tests/CameraCoverage.md">相机与样片</a>　·
  <a href="macOS/README.md">构建与版本记录</a>
</p>

<p align="center">
  <a href="docs/RawLens-Home.jpg"><img src="docs/RawLens-Home.jpg" width="100%" alt="RawLens 3.8.0 的 macOS 首页，日照金山背景、打开照片按钮、存储设备与最近打开的文件夹"></a>
</p>
<p align="center"><sub>RawLens 3.8.0 首页 · 从存储卡打开照片，或将整个文件夹拖入窗口。磁盘和最近打开的目录为演示数据。</sub></p>

## 从连拍里挑出一张

<p align="center">
  <a href="docs/RawLens-Moment.jpg"><img src="docs/RawLens-Moment.jpg" width="49%" alt="连拍选片宣传图，一架战斗机掠过暮色中的凝结云"></a>
  <a href="docs/RawLens-Detail.jpg"><img src="docs/RawLens-Detail.jpg" width="49%" alt="细节检查宣传图，雪地赤狐眼睛与毛发的近景"></a>
</p>

**先看动作。** 在网格中找到连拍的第一张，按 <kbd>⌘</kbd> + <kbd>2</kbd> 切到单张，用方向键逐帧比较姿态。

**再看焦点。** 按 <kbd>Z</kbd> 放大到 100%，检查座舱边缘或眼睛上的细节。按 <kbd>Q</kbd> 保留，回到网格后用「一键拷卡」复制当前目录所有已保留的原片。

<sub>航展与赤狐为 AI 生成的宣传图。实际显影测试使用相机原片，数据和测试条件见下文。</sub>

## 3.9.0 更新

- **Banyan·榕 1.7.0** 分块读取佳能无损 CRX，每个分量读到首个 1 MiB 就能开始解码。索尼 α1 II 无损 ARW 提前读取下一组 Huffman 前缀。两条路径的原始 Bayer 像素均与上版逐字节一致。
- **Alder·赤杨 1.7.0** 在高感降噪时保护连续细线，抑制平坦暗部的彩噪。ISO 12800 合成靶上，弱纹理信号提高 28.6%，残差也增加 7.2%。实拍效果随场景变化。
- **连续选片** 开启相邻照片预取后，同向连翻时最多提前准备两张。遇到慢帧会短暂停止额外的全尺寸预取，保留下一张的轻量预览。

### 完整显影实测

Apple M1 Max，本机磁盘，3.8.0 与 3.9.0 发布前版本轮流显影同一批原片。每版 640 帧，计时包括全尺寸图、适屏图和直方图。下表单位为毫秒。

| 样片 | 中位耗时（3.8 → 3.9） | P95（3.8 → 3.9） | 3.9 超过 100 ms 的帧数 |
| --- | ---: | ---: | ---: |
| 佳能 EOS R5 C 无损 CR3 | 85.83 → 85.06 | 107.84 → 105.85 | 14 / 192 |
| 索尼 α1 II 无损 ARW | 49.21 → 49.07 | 57.29 → 57.33 | 0 / 320 |
| 尼康 Z8、Z9 DX HE* | 22.93 → 23.19 | 31.90 → 32.54 | 1 / 128 |

**完整显影仍未稳定低于 100 ms。** 另一次连续整批测试中，佳能有 135 / 384 帧超过 100 ms，索尼有 8 / 640 帧超过该值。佳能解包的两轮 P99 变化方向不同，索尼持续负载下的完整显影也没有稳定提速。[查看完整测试条件、分轮结果及高感画质对照](macOS/Tests/MacPerformance.md)

<details>
<summary>3.8.0 更新和历史实测</summary>

## 3.8.0 更新

| 环节 | 变化 |
| --- | --- |
| **Banyan·榕 1.6.0** | 调整索尼 α1 II 无损 ARW 分块调度、佳能 EOS R5 C 无损 CR3 残差解码和尼康高效率 NEF 并行读取。新增 EOS RP 双块无损 CR3，区分 Nikon Z 8、Z 9 的 HE 与 `HE*`。 |
| **Alder·赤杨 1.6.0** | 调整高感暗部彩噪抑制、细线保护和局部反差。佳能 C-RAW 由 macOS RAW 解码，Alder 接收全尺寸线性图像并完成色调映射。 |
| **选片与拷卡** | 网格中的「一键拷卡」显示整个目录的保留张数，有照片可复制时高亮。单张右下角保留「保留图片」主按钮。网格中的删除和批量清理以红色显示，批量清理需要两次确认。 |

右栏「拍摄参数 → 解码器」显示当前照片实际使用的路径。机型相同，压缩方式和画幅也可能不同。系统 RAW 支持范围随 macOS 版本变化。若显示「仅显示相机内嵌预览」，请勿用这张预览判断 RAW 显影效果。

## 实测与已知限制

Apple M1 Max，同一批 11 张原片，三种模式，每轮每版 896 帧，预热另计。耗时从读取到全尺寸图、适屏图和直方图返回。下表是暂停同步操作后的第二轮，单位为毫秒。3.5 和 3.6 使用同机历史记录。

| 中位耗时 | 3.5.0 | 3.6.0 | 3.7.0 | 3.8.0 |
| --- | ---: | ---: | ---: | ---: |
| Canon EOS R5 C 无损 | 84.46 | 91.22 | 96.80 | 93.84 |
| Sony α1 II 连拍 | 46.85 | 49.03 | 62.52 | 59.21 |
| Sony α1 II 保留首帧与最近三帧 | 47.15 | 49.69 | 59.10 | 57.19 |
| Nikon Z8 DX HE* | 29.61 | 25.75 | 27.25 | 24.85 |
| Nikon Z9 DX HE* | 30.01 | 25.39 | 27.09 | 24.77 |

R5 C 和索尼连拍的中位耗时仍高于 3.5.0 存档。两轮中，3.7.0 超过 100 ms 的帧数为 8、31，3.8.0 为 12、18。第二轮新版最慢一帧 386.57 ms，其中解包约 355 ms。测试负载不完全相同，仍会出现慢帧。[复测方法](macOS/Tests/Series.md)

Nikon Z8 ISO 12800 样片的暗部色差残差从 3.7.0 的 3.56 降至 3.24，边缘梯度从 29.75 升至 30.18，Adobe Camera Raw 18.7 参考值为 30.72。暗部亮度残差略升，个别纹理仍有差异。单张样片的结果不代表全部相机与场景。

</details>

## 从存储卡到选片文件夹

1. 用 **⌘O** 打开照片或文件夹，按 **⌘2** 切换网格与单张。鼠标放在底部胶片条时，上下滚动可切换照片。
2. 等待全尺寸显影完成，按 **Z** 检查实际像素，按 **⌘J** 查看可用的对焦点。在右栏调节捕获锐化，按 **S** 开关锐化，比较同一处细节。
3. 按 **1–5** 评分，用 **Q** 或空格标记保留。同名 RAW 和 JPG 分开标记。星级和保留记录在本机，日常选片不会改写原片。
4. 回到网格，点 **一键拷卡** 或按 **⌘E**。选择来源卡以外的位置并为新文件夹命名。程序复制当前目录所有已保留原片，包括被筛选隐藏的照片。要把星级交给其他软件，请用「文件 → 导出评分副本…」。

**清理前先核对副本。** 星级与保留相互独立。只打星的照片不会自动拷卡，也可能被批量移到废纸篓。网格中删除单张需要确认一次。批量清理时，请在两次确认中核对目录、类别和张数。

## 开发与许可

两个引擎自 3.2.0 起独立编号，在「关于 RawLens」查看版本。当前 macOS 应用使用 Metal，不再使用 LibRaw 或 AgX。编译请使用 [macOS 构建脚本](macOS/build.sh)，详见[构建说明](macOS/README.md#本地构建)与[回归测试](macOS/Tests/README.md)。

macOS 版由 **Jingtian.W** 开发，采用 [GPL-3.0-only](LICENSE) 许可，不提供担保。源码来源、第三方版权和历史依赖见[开源声明](THIRD_PARTY.md)。

## 历史资料 · 3.2.0

[3.2.0 发布页](https://github.com/a86492135/RawLens-MacOS/releases/tag/v3.2.0)　·　[海报](docs/RawLens-3.2.0-Poster.png)　·　[首页](docs/RawLens-3.2.0-Home.png)　·　[网格](docs/RawLens-3.2.0-Grid.png)　·　[单张](docs/RawLens-3.2.0-Inspector.png)　·　[参数面板](docs/RawLens-3.2.0-Panel.png)　·　[所有版本](https://github.com/a86492135/RawLens-MacOS/releases)

<details>
<summary>航展实拍 · RawLens 3.2.0 与 Adobe Camera Raw 18.7</summary>

[![战斗机 DSC07926 的座舱盖、垂尾编号与翼面凝结云原像素裁切](docs/RawLens-3.2.0-ACR.png)](docs/RawLens-3.2.0-ACR.png)

**Sony α1 II · 400 mm · f/8 · 1/2000 s · ISO 400**　上方为摄影师精修成片。下方用同一份 `DSC07926.ARW` 独立显影，均为 0.00 EV，未载入精修参数。左侧为 RawLens 3.2.0 的 Metal 输出，右侧为 Adobe Camera Raw 18.7 的「Adobe 颜色」输出，未开启 AI 降噪和输出锐化。图中对照仅适用于当时的版本。

</details>
