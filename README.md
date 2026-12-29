<p align="center"><img src="resources/RawLens.png" width="84" alt="RawLens 蓝绿色光圈图标"></p>
<h1 align="center">RawLens for Windows</h1>
<p align="center">3.9.0 Preview 1　·　Windows x64　·　Banyan·榕 1.7.0　·　Alder·赤杨 1.7.0</p>
<p align="center"><a href="https://github.com/a86492135/RawLens-Windows/releases">预览版下载</a>　·　<a href="https://github.com/a86492135/RawLens-Windows/actions">构建与测试</a>　·　<a href="https://github.com/a86492135/RawLens-MacOS">macOS 版</a></p>

从连拍中找到合焦的照片，标记保留，再把选中的原片复制到指定目录。程序按文件夹工作，无需把整张存储卡导入图库。

![单张视图，含直方图、星级和胶片条](resources/Windows-preview.png)

*跨平台 Qt 离屏测试截图，使用内置背景作为示例 JPEG。Windows 的字体和窗口外观可能不同。*

## 开始选片

在 Windows 10 或 11 x64 上解压完整压缩包，保留 DLL、插件和图片目录，再运行 RawLens.exe。首个预览版未经 Windows 代码签名。正式工作前，请先用原片副本验证相机兼容性和导出流程。

1. 打开照片或拖入文件夹。当前目录按文件名排列。默认将同名且唯一的 JPG 和 RAW 合并，点「JPG+RAW」可以拆开，分别评分或只拷贝 JPG。
2. 点击照片进入单张。胶片条上滚动切换前后照片，在画面内滚动缩放，拖动平移。等全尺寸显影完成后，按 Z 查看实际像素及边缘细节。
3. 按 1–5 打星，按空格保留。星级和保留相互独立。照片菜单可恢复原始文件评分，并设置保留快捷键。
4. 按 Ctrl+2 回网格。「一键拷卡」拷贝当前目录所有已保留照片，新建目标子目录。只想拷贝某个星级时，先筛选再点「拷贝筛选结果」。单张模式的 Ctrl+E 将当前格式内的已保留照片复制到所选目录。
5. 在单张信息栏向 Photoshop 或 Lightroom 发送原片。第一次使用时选择本机安装的 Adobe 应用程序。程序传入文件路径，是否出现导入界面取决于对应 Adobe 版本，必要时在 Adobe 内确认导入。

| 操作 | 快捷键 |
| --- | --- |
| 打开照片、打开文件夹、重新扫描 | Ctrl+O、Ctrl+Shift+O、F5 |
| 网格与单张、首尾跳转、前后翻图 | Ctrl+2、Home / End、方向键 |
| 实际像素、适应窗口、缩放 | Z、F、+ / − |
| 信息栏、全屏、相机对焦点、放大到首个对焦点 | I、F11、Ctrl+J、Ctrl+Shift+J |
| 评星、清星、保留、捕获锐化、场景增益锁定 | 1–5、0、Q 或空格、S、L |
| 拷卡、资源管理器、Photoshop、Lightroom | Ctrl+E、Ctrl+R、Ctrl+Shift+P、Ctrl+Shift+L |

## 原片、星级和回收站

- 优先显示本机标记，其次读取 XMP 旁车和文件内评分。日常评分、保留、预览曝光与锐化均不写回原片。更名、移动或替换原片后请重新扫描。
- 普通拷贝逐字节核验副本。导出本机星级请使用「文件 → 导出筛选结果及星级」，仅在目标目录为 RAW 生成或更新 XMP，为 JPEG 副本写入 XMP。不会把显影参数烘焙到副本。
- 合并状态下整组拷贝。只要组内有原星级、本机星级、锁定或保留标记，清理就会跳过。星级归零无法解除原片星级保护。
- **删除会移动原片**。仅在网格启用，批量清理必须先切回全部照片并确认两次。按当前选择区分 RAW 与普通图片，合并状态包含配对 JPG。仅允许支持回收站的本机固定盘，无法回收时停止，XMP 仍留在原目录。中断时已移动的文件需要从回收站手动还原。

## 显影与加速

Banyan 用 CPU 并行读取容器与无损码流，Alder 完成显影。首次预览可使用相机嵌图或配对 JPG。信息栏显示全尺寸结果的解码路径、耗时和实际使用的设备。0.00 EV 为自动测光基础上的零手动补偿，范围 ±1 EV。锐化默认 65，范围 0–120，亮度与彩噪抑制可分别关闭。

- 内置解码覆盖部分 Sony α1 II 无损 ARW、ARQ、Nikon Z 8 / Z 9 无损与 HE、HE* NEF、Canon R5 C / R6 Mark II / RP 的兼容无损 CR3，以及受支持的整数 Bayer DNG。实际支持取决于编码、条带与相机布局。
- Canon C-RAW 和其他未匹配编码尝试 Windows WIC。完整显影需要支持相应格式和 RAW 接口的本机解码器。只获得缩略图时会明确提示「仅预览」。相机对焦点也取决于文件记录。
- CUDA 构建面向计算能力 7.5 及以上的兼容 NVIDIA 显卡，包含 7.5、8.0、8.6、8.9、9.0、12.0 的目标代码及 PTX。绿色通道重建、场景统计、引导图、色调、降噪、细节处理和直方图使用 GPU。无兼容设备、驱动或显存不足时回退 CPU。可在「显影」菜单关闭 CUDA 做对照。CPU 包不包含 CUDA。
- 本地验证中，7 张相机原片的解包数据与 macOS 3.9.0 逐字节一致。另有 44 份合成 DNG 通过，22 份异常 DNG 被拒绝。解包一致仅说明传感器数据一致。CPU 显影与界面回归在 Mac 上运行。Windows 真机、NVIDIA 性能、回收站和 Adobe 应用联动仍需单独实测。

## 从源码构建

使用 Visual Studio 2022 桌面 C++、Windows SDK、Qt 6.8.3 MSVC x64、PowerShell 7.2+、CMake 3.24+、Ninja 和 vcpkg。CUDA 版另需 CUDA Toolkit 12.8.1。脚本下载 Qt 许可归档，安装 zlib，运行四组测试，再部署 Qt 和检查解压目录能否启动。选择 CPU 可省略 CUDA 工具链。

~~~powershell
pwsh -File .\scripts\build.ps1 -Backend Both -QtRoot C:\Qt\6.8.3\msvc2022_64 -VcpkgRoot C:\vcpkg -CudaRoot "C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA\v12.8"
~~~

输出在 dist 目录。GitHub Actions 可手动启动 Windows x64 工作流。无显卡环境只能验证构建和 CPU 回退。有 NVIDIA 显卡时，编译后运行下列命令强制测试设备及 CPU / CUDA 误差，缺少 CUDA 会返回失败。

~~~powershell
.\build\CUDA\test_alder.exe --require-cuda
~~~

[GPL-3.0-only](LICENSE) · [源码来源及第三方声明](THIRD_PARTY.md)
