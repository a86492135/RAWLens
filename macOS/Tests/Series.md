# RawLens 完整显影计时

在已登录桌面、能使用 Metal 的 Apple Silicon Mac 上，先进入仓库的 macOS 目录。脚本需要 Xcode 命令行工具和 Bash。每种模式的每个批次都在一个新进程中执行。旧的 series.sh 仍用于快速检查任意数量的文件。

## 用自己的原片复测

将命令中的 suite 换成你准备的目录。测试使用以下固定别名，顺序也决定了第一遍显影的顺序。原片无需改名，可在单独的目录中按别名放副本，或使用下节的直接传参方式。

| 子目录 | 顺序与别名 |
| --- | --- |
| inputs | Z8.NEF、Z8HE.NEF、Z9HE.NEF、R6.CR3、R5C.CR3、DSC07926.ARW |
| batch | DSC06538.ARW、DSC06539.ARW、DSC06540.ARW、DSC06541.ARW、DSC06542.ARW |

```bash
bash Tests/series-matrix.sh suite all 8
```

第二个参数可以单独指定 m、seq 或 keep。单独跑 m 时只需准备 inputs，单独跑 seq 或 keep 时只需准备 batch。第三个参数是每个模式的批次数，默认 8，允许 1 到 999。

| 模式 | 内容 | 每批正式计时 |
| --- | --- | --- |
| m | 六张不同相机或压缩模式的原片 | 42 帧 |
| seq | 五张连续的索尼 ARW，逐张释放 | 35 帧 |
| keep | 同一组 ARW，保留首帧和最近三帧。在最后一次反向显影结束时重新核对首帧像素 | 35 帧 |

## 直接指定文件

按上表的顺序传入自己的 6 张或 5 张原片。文件名可以不同。输入位置决定导出别名，别名本身不能用于判断真实机型。

```bash
bash Tests/series-matrix.sh --files m 8 a.NEF b.NEF c.NEF d.CR3 e.CR3 f.ARW
bash Tests/series-matrix.sh --no-build --files seq 8 a.ARW b.ARW c.ARW d.ARW e.ARW
bash Tests/series-matrix.sh --no-build --files keep 8 a.ARW b.ARW c.ARW d.ARW e.ARW
```

单独编译可执行 bash Tests/series-matrix.sh --compile-only。只有在当前源码和着色器都没有变更时才可用 --no-build 复用构建。比较两个版本时，用两个独立的源码目录分别编译，在同一机器上用完全相同的输入，按 ABBA 与 BAAB 交替执行单批次。每种模式重复四组四批次，两版各获得八个批次。仅执行 all 8 会运行单版本的全部批次。

## 记录与解读

每次调用都会在 macOS/.build 下新建 series-runs 开头的结果目录，并按模式和批次输出 TSV，例如 m-1.tsv。原片与旁车文件不会被写入，TSV 仅记录固定别名，不含原始路径或预览图。文件中含有 GPU 和引擎信息。失败会返回非零状态，未完成的记录保留 .partial 后缀。

- 初始化 Metal 后在单个用户发起优先级的工作队列上逐张显影。启用自动增益、0 EV、锐化 65、亮度及色度降噪。系统 RAW 回退、直方图总量异常、保留图像不一致均会中止测试。
- 每批 pass 0 为预热，pass 1 至 7 正式计时，奇数遍反向，偶数遍正向。默认全套共 896 帧正式记录和 128 帧预热。预热应单独统计。
- wall 是调用 RLDecode 到返回的完整耗时，单位毫秒，包含适屏图与直方图生成，不含后续校验或 TSV 写入。open、unpack、develop、convert 是引擎按整数毫秒报告的阶段值。它们相加可能与连续计时不同。
- 统计时跳过以井号开头的行。用正式记录中 wall 的中位数作为 P50。升序排序后取向上取整的 0.95 × 帧数所对应的一基序号作为 P95。仅计 wall 严格大于 100 的慢帧，不剔除极值。显影计时不代表界面帧率，也不直接反映从存储卡冷启动的耗时。
