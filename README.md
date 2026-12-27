<p align="center">
  <img src="docs/RawLens.png" width="86" alt="RawLens 蓝绿色光圈图标">
</p>
<h1 align="center">RawLens 3.8.0 for macOS</h1>
<p align="center"><strong>从一整张卡的连拍里，挑出合焦的那一张。</strong></p>
<p align="center">构建 28　·　Apple Silicon　·　macOS 13 及以上　·　Jingtian.W</p>
<p align="center">
  <a href="https://github.com/a86492135/RawLens-MacOS/releases/tag/v3.8.0"><strong>下载 3.8.0 与查看发布说明</strong></a>　·
  <a href="macOS/使用说明.txt">使用说明</a>　·
  <a href="macOS/Tests/CameraCoverage.md">相机与样片</a>　·
  <a href="macOS/README.md">构建与版本记录</a>
</p>

## 3.8.0 更新

| 环节 | 变化 |
| --- | --- |
| **Banyan·榕 1.6.0** | 调整索尼 α1 II 无损 ARW 分块调度、佳能 EOS R5 C 无损 CR3 残差解码和尼康高效率 NEF 并行读取。新增 EOS RP 双块无损 CR3，区分 Nikon Z 8、Z 9 的 HE 与 `HE*`。 |
| **Alder·赤杨 1.6.0** | 调整高感暗部彩噪抑制、细线保护和局部反差。佳能 C-RAW 由 macOS RAW 解码，Alder 接收全尺寸线性图像并完成色调映射。 |
| **选片与拷卡** | 网格中的「一键拷卡」显示整个目录的保留张数，有照片可复制时高亮。单张右下角保留「保留图片」主按钮。网格中的删除和批量清理以红色显示，批量清理需要两次确认。 |

右栏「拍摄参数 → 解码器」显示当前照片实际使用的路径。机型相同，压缩方式和画幅也可能不同。系统 RAW 支持范围随 macOS 版本变化。若显示「仅显示相机内嵌预览」，请勿用这张预览判断 RAW 显影效果。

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
