# 桌面版发布

每个版本只用一个标签 `vX.Y.Z` 和一条公开 Release。Mac 和 Windows 放在同一个 Assets 列表里。Windows 预览版的文件名带 `-preview.N`，避免更新器把它当成正式版。Windows 上线前的历史版本保留原始记录。

## 长期保留的宣传内容

README 顶部的封面、双联宣传图、实拍显影对比、Windows 截图和图注固定展示。升级时只改 `<!-- /RAWLens showcase -->` 之后的下载说明。校验会同时检查这一段的内容和六个图片文件。发布说明自动附上该版标签中的封面和对比图，保留原始测试版本及参数。

## 发布步骤

1. 在同一份干净源码中确认 `VERSION` 和 Windows 的 `RAWLENS_PREVIEW`，完成两端测试。Mac 发布包须签名、公证并验证。Windows CPU 和 CUDA 均须通过打包和启动检查。不要把临时签名的 CI 构建作为正式版。
2. 提交并推送源码。为这个提交推送唯一的 `vX.Y.Z` 标签。将三个已验证的包放到同一目录，文件名可用下方第一条命令查看。另写一份 UTF-8 Markdown 更新说明，列出两端的变更、安装要求和已知限制。
3. 先在本机检查，再用带 `--publish` 的命令发布。命令需要 Python 3.9 或更高版本。发布时需登录 GitHub CLI 并有仓库写权限。

```sh
python3 scripts/release.py
python3 scripts/release.py --packages /path/to/packages --notes /path/to/notes.md
python3 scripts/release.py --packages /path/to/packages --notes /path/to/notes.md --publish
```

前两条命令仅在本机检查。最后一条先确认远程标签对应当前提交，并拒绝重复版本。它将三个包传到同一份草稿，核对远端文件名、上传状态、SHA-256 和正文后再一次公开。如果中途出错，先检查现有草稿。不得另外发布单个平台或用新标签绕过检查。手动操作 GitHub 网页会绕过脚本。

发布后从 [Latest](https://github.com/a86492135/RAWLens/releases/latest) 核对下载和两端的检查更新功能。保留 DMG 文件名、独立的 **DMG SHA-256** 段、空行和下一段的单行代码摘要，便于 Mac 在 API 限流时从发布页验证安装包。
