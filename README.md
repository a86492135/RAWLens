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

<p align="center">
  <a href="docs/RawLens-3.2.0-Poster.png"><img src="docs/RawLens-3.2.0-Poster.png" width="470" alt="RawLens 3.2.0 雪峰海报，Sony ARW 往返显影中位 62.01 ms，ISO 3200 样片中间调彩噪降低 6.4%"></a>
</p>

| 组件 | 独立版本 | 这次更新了什么 |
| --- | --- | --- |
| **Banyan·榕** · RAW 解码 | **1.0.0** | 加快 Sony 无损 ARW 分块解包，保留部分 Nikon NEF 和 Canon CR3 的协同解码。 |
| **Alder·赤杨** · RAW 显影 | **1.0.0** | 优化 Metal 线程调度、亮部色彩和暗部彩噪，捕获锐化默认值从 86 调至 50。 |

两套引擎以 3.2.0 的算法为 1.0.0 基线，后续独立更新。已发布的构建 22 仍显示旧名称「RawLens 3」。新版源码在「关于 RawLens」中列出两个组件的版本，在单张照片的右栏显示实际使用的引擎。

## 从存储卡开始选片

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

## 如何读懂显影面板

**解码器**　Banyan·榕读取原始像素。「协同」表示使用 Banyan 和 LibRaw 共同解包。以尼康 Z8 为例，部分 14 位 HE 文件能走协同路径，其他压缩方式可能显示 LibRaw。相同扩展名不保证走同一路径。

**显影与预览**　Alder·赤杨在 GPU 上为兼容的 Bayer RAW 完成去马赛克、降噪、锐化和色调映射。AgX 将场景亮度映射到屏幕可显示的范围，让高光逐渐变亮、减淡饱和度。按 **L** 锁定自动增益，按 **S** 切换捕获锐化。曝光补偿默认 0.00 EV。

**总计**　包括打开、解包、显影、输出转换和其他准备时间。调曝光时显示的是重绘耗时。[查看 3.2.0 构建 22 的面板截图](docs/RawLens-3.2.0-Panel.png)

## 航展实拍 · 与 Adobe Camera Raw 对照

[![战斗机 DSC07926，RawLens 与 Adobe Camera Raw 的座舱盖、垂尾编号与翼面凝结云原像素裁切](docs/RawLens-3.2.0-ACR.png)](docs/RawLens-3.2.0-ACR.png)

**Sony α1 II · 400 mm · f/8 · 1/2000 s · ISO 400**　上方为摄影师精修成片。下方用同一份 `DSC07926.ARW` 独立显影，均为 0.00 EV，未载入精修参数。左侧为 RawLens 3.2.0 的 Metal 输出，右侧为 Adobe Camera Raw 18.7 的「Adobe 颜色」输出，未开启 AI 降噪和输出锐化。

点击图片查看原尺寸。两侧按局部中心对齐，各裁切 944 × 356 像素，未缩放。这张照片中，左侧座舱阴影和垂尾稍亮，右侧座舱反光点更大、白雾更亮。这里没有对两款软件做速度排名。

### 另两张样片的彩噪测试

| Sony α1 II 实拍 | 3.2.0 相对 3.1.1 的中间调彩噪 | 强边缘梯度变化 |
| --- | ---: | ---: |
| ISO 320 | −10.5% | +2.2% |
| ISO 3200 | −6.4% | −0.6% |

每张样片比较相同的 128 个近中性平坦区域。两版的默认锐化强度也有变化，数据不能全部归因于降噪。海报的 6.4% 来自这组 ISO 3200 测试。[查看测量方法](macOS/README.md)

## 完整显影距离 100 ms 还有多远

在 **Apple M1 Max** 上使用本地 SSD 副本，每次从原文件完整解码至全尺寸输出。统计包含解包和显影，不含窗口合成。操作系统文件缓存未清空。

| 3.2.0 测试 | 中位耗时 | P95 | 最慢 | 低于 100 ms |
| --- | ---: | ---: | ---: | ---: |
| Sony、Canon、Nikon 共 6 张，每张预热一次再测 7 次 | 61.07 ms | 79.88 ms | 85.84 ms | 42 / 42 |
| 27 张不同的 Sony 无损 ARW，各一次 | 61.63 ms | 101.07 ms | 110.89 ms | 25 / 27 |
| 27 张 ARW 正反往返 4 轮 | 62.01 ms | 74.81 ms | 116.90 ms | 107 / 108 |

同一组往返测试，3.1.1 的中位耗时为 70.40 ms，P95 为 86.44 ms。新版本仍可能在首次打开或读卡时超过 100 ms。实际从含 919 张照片的外接卡打开两张 ARW，面板分别显示 142 ms 和 122 ms，其中解包占 74 ms 和 73 ms。建议将大批原片拷至本地 SSD 后再逐张检查。

## 佳能与尼康 · 解包实测

同一份 RAW 在 M1 Max 本地 SSD 上分别关闭和开启 Banyan，预热后交替测量各 12 次。下表仅比较解包中位耗时，不含打开、显影和显示。五份文件的传感器像素均与兼容解码逐行一致。

| 实拍样片 | 兼容路径 | 默认路径 | 耗时缩短 |
| --- | ---: | ---: | ---: |
| Nikon Z8 · HE 系列 NEF | 56.31 ms | 20.42 ms | 63.7% |
| Nikon Z9 · HE 系列 NEF | 53.45 ms | 19.72 ms | 63.1% |
| Canon EOS R6 Mark II · CR3 | 54.95 ms | 45.24 ms | 17.7% |
| Canon EOS R5 C · CR3 | 99.03 ms | 81.66 ms | 17.5% |
| Nikon Z8 · 8280 × 5520 NEF | 575.95 ms | 575.47 ms | 两次均为 LibRaw |

每行来自一张照片。最后一张 Z8 使用另一种压缩布局，尚未获得专项加速。[查看解码路径和复测方法](macOS/Tests/CameraCoverage.md)

## 相机支持与硬件

- **本轮实拍**　Sony α1 II 的 14 位无损 ARW、Canon EOS R6 Mark II 的 CR3、Nikon Z8 和 Z9 的 NEF。已核对原始像素和全图显影。
- **其他格式**　部分 RAF、RW2、DNG、NEF 和打包 CFA 数据有专用路径。Sony ARQ 新增扫描入口与四通道合成测试。CR2、ORF、PEF、3FR 等按具体文件使用兼容解码。请查看[21 个品牌的核对范围与限制](macOS/Tests/CameraCoverage.md)。
- **加速**　Banyan 并行解包 Sony 无损分块。Metal 根据设备能力分配线程，在线性空间处理色度与轮廓。预取会考虑可用内存和温度。保留 CPU 和系统 RAW 选项。使用本机兼容的 Adobe Standard DCP 可按 **P**，安装包不附带 Adobe 配置文件。

## 版本资料

[发布海报](docs/RawLens-3.2.0-Poster.png)　·　[画质对照原图](docs/RawLens-3.2.0-ACR.png)　·　[构建与版本记录](macOS/README.md)　·　[回归测试](macOS/Tests/README.md)　·　[历史版本](https://github.com/a86492135/RawLens-MacOS/releases)

macOS 版开发者为 **Jingtian.W**。项目采用 [GPL-3.0-only](LICENSE) 许可，不提供担保。源码来源、第三方版权及修改记录见[开源声明](THIRD_PARTY.md)。
