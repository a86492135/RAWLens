# RawLens for macOS 3.9.0 测试

进入 macOS 目录，使用 Apple Silicon Mac、Xcode 工具链和 Python 3。默认入口会构建当前静态库、生成测试图，运行原生解码、Swift 和 Metal 用例。

[查看 3.8.0 与 3.9.0 发布前版本的解包、连续显影和高感画质记录](MacPerformance.md)

```bash
bash Tests/run.sh
bash Tests/run.sh /原片目录/样张.NEF /原片目录/样张.ARW /原片目录/样张.CR3
```

可选路径须为原生解码支持的 RAW。传入不支持的类型、损坏原片或仅能使用系统回退的文件时，原生验证会失败。原片只读。合成测试图、着色器、测试程序和编译缓存均放在 .build 目录。

## 分开运行

```bash
bash Tests/run.sh --compile-only
bash Tests/run.sh --run-native
bash Tests/run.sh --gui-only
```

- `--compile-only` 只编译并生成夹具。返回成功仅表示准备完毕。
- `--run-native` 使用刚准备的构建，运行 AF、无损和高效率 RAW、DNG、几何、更新与大目录检查。佳能用例覆盖跨块读取、取消和文件截短。传入 ARW 时额外在内存中测试截断和坏瓦片。
- `--native-only` 合并准备和原生测试。
- `--gui-only` 在登录桌面的 Mac 上运行 .build/check、.build/workflow、.build/ratings、.build/dng-metal 和 .build/quality .build/quality-fixtures。工作目录仍为 macOS。可在此模式后附原片路径。缺少可用 Metal 设备会返回非零状态。
- `bash Tests/quality.sh` 可独立运行画质测试。ISO 100、3200、12800 各预热一次，轮换锐化 0 和 65，每档五次计时。细节、色噪、亮度噪声和高光读数来自合成图。另有 12 组亮度与色度降噪开关组合，核对直接显影和缓存调节在 0 EV、+0.60 EV 的像素与直方图。
- `bash Tests/unpack.sh /原片目录/*.NEF` 只测文件打开和传感器解包。每个文件预热一次，统计 21 次的 p50、p95、最长时间和超过 100 ms 次数。
- [连续 32 遍完整显影](Series.md#连拍后段与慢帧)用于查看解包 P95、P99、最慢帧以及连拍前后段中位数。移动存储介质与本机盘要分别测试。
- 画质测试还生成一张独立噪声种子的 ISO 12800 半反差纹理靶，分别用锐化 50 和默认 65 显影。四个方向各测三个高频，`fineAmplitude` 是输出中与输入同相的亮度幅度均值，`fineResidual` 是去掉直流分量及同相信号后的均方根残差。两者均为 8 位亮度码值。残差包含噪声、相位误差和非线性失真。对比同一档锐度时应同时看幅度、残差与平坦区亮噪和彩噪，避免把额外锐化当作纹理还原。
- `bash Tests/series.sh /原片目录/*.NEF` 统计四轮串行完整显影耗时，保留最近三帧以检查缓冲区复用。浏览和网格基准分别由 benchmark.sh、grid-benchmark.sh 运行，参数为目录。

三种模式的完整显影基准、预热和逐帧 TSV 见 [Series.md](Series.md)。

原生解码的样本范围见 [CameraCoverage.md](CameraCoverage.md)。重复输出相同只证明确定性。跨版本画质和 Adobe Camera Raw 对照需另用同一批原片、相同裁切及一致的输出色彩空间。

用支持该机型的 macOS 验证佳能 C-RAW 时，先运行编译及夹具生成步骤。随后单独执行 `.build/check --craw /原片目录/样张.CR3`，检查系统路径、压缩标记、直方图及曝光往返。原生测试仍会拒绝系统回退。
