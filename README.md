<p align="center">
  <img src="docs/RawLens.png" width="86" alt="RawLens 蓝绿色光圈图标">
</p>
<h1 align="center">RawLens 3.2.0 for macOS</h1>
<p align="center"><strong>从一整张卡的连拍里，挑出合焦的那一张。</strong></p>
<p align="center">Apple Silicon　·　macOS 13 及以上　·　Jingtian.W</p>
<p align="center">
  <a href="https://github.com/a86492135/RawLens-MacOS/releases/download/v3.2.0/RawLens-3.2.0-arm64.dmg"><strong>下载 3.2.0 安装镜像</strong></a>　·　
  <a href="https://github.com/a86492135/RawLens-MacOS/releases/tag/v3.2.0">发布说明与校验值</a>　·　
  <a href="macOS/使用说明.txt">完整使用说明</a>　·　
  <a href="macOS/Tests/CameraCoverage.md">相机兼容性</a>
</p>

![RawLens 首页，左侧可选择照片或文件夹，右侧可直接进入存储设备和最近打开的目录](docs/RawLens-3.2.0-Home.png)

**第一次使用**　打开 DMG，将 RawLens 拖到「应用程序」。升级前请退出旧版，选择「替换」。应用已使用 Developer ID Application 签名并通过 Apple 公证。也可以在旧版首页右上角点「检查更新」，下载并校验安装包。

把照片文件夹拖进窗口，或按 **⌘O** 选择一张照片，RawLens 会载入同目录照片。支持 RAW、JPEG、HEIC 等格式。3.2.0 沿用已有的选片标记，并换上与 iOS 版相同的光圈图标。

## 先看整组，再选原片

![网格视图展示连拍、选中边框、保留勾选、星级和右上角的一键拷卡](docs/RawLens-3.2.0-Grid.png)

1. 按 **⌘2** 进入网格。快速滚动先看小预览，停下后补充高清缩略图。
2. 点星星或按 **1–5** 评分，按 **0** 清除。点左上角圆圈、按 **Q** 或空格标记保留。星级与保留独立，五星照片也需要打勾才会拷卡。
3. 在网格点 **一键拷卡** 或按 **⌘E**，选择卡外的目标目录，再输入新文件夹名。RawLens 会复制当前目录里所有已保留的原片，包括被筛选隐藏的照片。遇到同名目录请换名。

评分默认保存在本机。原片和已有 XMP 不会因打星而改写。「导出评分副本」可用于把评分交给其他软件。清理未保留照片前务必核对勾选并备份。

## 在单张视图判断焦点

![单张视图，中央照片、底部胶片条和右侧直方图、参数、评分及保留操作](docs/RawLens-3.2.0-Inspector.png)

| 想做什么 | 操作 |
| --- | --- |
| 比较前后两张 | 按 **← / →**，或点底部胶片条 |
| 检查细节 | 等全图显影完成，单击主体或按 **Z** 看 100%，按 **F** 适应窗口 |
| 检查合焦位置 | **⌘J** 显示或隐藏，**⇧⌘J** 放大到记录的对焦点。没有可用记录时不会猜测焦点 |
| 比较相同曝光 | **L** 锁定或释放自动增益，右栏可直接输入曝光补偿 |
| 接着精修 | **⇧⌘P** 用 Photoshop 打开当前原片 |

首页和图库采用 3.2.0 的界面代码与演示数据渲染，首页使用降低透明度样式。飞机图是海报素材，座舱红框来自素材本身。图中的 PNG 计时仅代表常规图片读取。

## 新版显影面板怎么看

<img src="docs/RawLens-3.2.0-Panel.png" align="right" width="268" alt="RawLens 3 显影面板，捕获锐化 50、预览曝光 0.00 EV，分项显示完整解码耗时">

**Banyan·榕** 负责读取传感器数据。右栏的「解码器」会列出实际路径，带「协同」的格式由 Banyan 与 LibRaw 共同完成。

**Metal · RawLens 3** 表示这张照片正在用 GPU 显影。兼容的 Bayer RAW 默认使用 RawLens 3，已移除 2.0.19 选择器。特殊传感器或不支持的模式仍可走兼容路径。

**捕获锐化 50** 默认开启，按 **S** 可关闭或恢复。手动关闭过的设置会保留。亮度降噪和彩噪抑制可以分别切换。**0.00 EV** 是曝光补偿的默认值，AgX 仍会测光。

**总计** 包括打开、解包、显影、输出转换和其他准备时间。图中这张 ARW 在预热 Metal 后用时 101 ms。调曝光时显示的是重绘耗时。

<br clear="all">

## 同一张 RAW 与 Adobe Camera Raw 对照

[![RawLens 3.1.1、3.2.0 与 Adobe Camera Raw 18.7 的两组同位置裁切](docs/RawLens-3.2.0-ACR.png)](docs/RawLens-3.2.0-ACR.png)

点图查看原尺寸。上组观察深色布纹和金色边缘，下组观察浅色织物和蓝色轮廓。每张原片在三列使用同一位置，第一行保留原像素，第二行用最近邻放大两倍。Adobe 列采用此前保存的 ACR 18.7「Adobe 颜色」输出，未开启 AI 降噪。

| Sony α1 II 实拍 | 3.2.0 相对 3.1.1 的中间调彩噪 | 强边缘梯度变化 |
| --- | ---: | ---: |
| ISO 320 | −10.5% | +2.2% |
| ISO 3200 | −6.4% | −0.6% |

两版分别使用默认锐化 86 和 50。彩噪取同位置 128 个近中性平坦区域，边缘梯度也会受锐化和噪声影响。两张新版裁切比 Adobe 平均暗约 10 个 8 位亮度码值。与 Adobe 的色度差在 ISO 3200 略小、ISO 320 略大。没有用这两张照片推断所有机型的色准，也没有对 ACR 做速度排名。[测量方法和原始数值](macOS/README.md)

## 完整显影距离 100 ms 还有多远

在 **Apple M1 Max** 上使用本地 SSD 副本，每次从原文件完整解码至全尺寸输出。统计包含解包和显影，不含窗口合成。操作系统文件缓存未清空。

| 3.2.0 测试 | 中位耗时 | P95 | 最慢 | 低于 100 ms |
| --- | ---: | ---: | ---: | ---: |
| Sony、Canon、Nikon 共 6 张，每张预热一次再测 7 次 | 61.07 ms | 79.88 ms | 85.84 ms | 42 / 42 |
| 27 张不同的 Sony 无损 ARW，各一次 | 61.63 ms | 101.07 ms | 110.89 ms | 25 / 27 |
| 27 张 ARW 正反往返 4 轮 | 62.01 ms | 74.81 ms | 116.90 ms | 107 / 108 |

同一组往返测试，3.1.1 的中位耗时为 70.40 ms，P95 为 86.44 ms。新版本仍可能在首次打开或读卡时超过 100 ms。实际从含 919 张照片的外接卡打开两张 ARW，面板分别显示 142 ms 和 122 ms，其中解包占 74 ms 和 73 ms。建议将大批原片拷至本地 SSD 后再逐张检查。

## 相机支持与硬件

- **本轮实拍**　Sony α1 II 的 14 位无损 ARW、Canon EOS R6 Mark II 的 CR3、Nikon Z8 和 Z9 的 NEF。已核对原始像素和全图显影。
- **其他格式**　部分 RAF、RW2、DNG、NEF 和打包 CFA 数据有专用路径。Sony ARQ 新增扫描入口与四通道合成测试。CR2、ORF、PEF、3FR 等按具体文件使用兼容解码。请查看[21 个品牌的核对范围与限制](macOS/Tests/CameraCoverage.md)。
- **加速**　Banyan 并行解包 Sony 无损分块。Metal 根据设备能力分配线程，在线性空间处理色度与轮廓。预取会考虑可用内存和温度。保留 CPU 和系统 RAW 选项。使用本机兼容的 Adobe Standard DCP 可按 **P**，安装包不附带 Adobe 配置文件。

## 版本资料

<p align="center">
  <a href="docs/RawLens-3.2.0-Poster.png"><img src="docs/RawLens-3.2.0-Poster.png" alt="RawLens 3.2.0 日照金山发布海报" width="340"></a>
</p>

[发布海报](docs/RawLens-3.2.0-Poster.png)　·　[画质对照原图](docs/RawLens-3.2.0-ACR.png)　·　[构建与版本记录](macOS/README.md)　·　[回归测试](macOS/Tests/README.md)　·　[历史版本](https://github.com/a86492135/RawLens-MacOS/releases)

macOS 版开发者为 **Jingtian.W**。项目采用 [GPL-3.0-only](LICENSE) 许可，不提供担保。源码来源、第三方版权及修改记录见[开源声明](THIRD_PARTY.md)。
