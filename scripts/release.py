#!/usr/bin/env python3
"""Check the fixed gallery. Publish both platforms together only with --publish."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]
REPO = "a86492135/RAWLens"
END = "<!-- /RAWLens showcase -->"
HERO = "docs/RawLens-Home.jpg"
COMPARE = "docs/RawLens-3.2.0-ACR.png"
SHOWCASE = "3edb2735256da8c1a4331504fdd1c6f169ec94a47802e4d64aaaa8aa14bb0592"
ART = {
    "docs/RawLens.png": "8b376c07d63955f2b625ce1f109b3ed4c5046345515b238d5bd8152d5a99e1ca",
    "docs/RawLens-Home.jpg": "e5000b39cb58db6ca22c2c87569e88e7d4135f0d3e54e72b543d41034c42dc94",
    "docs/RawLens-Moment.jpg": "42288cd1f3c4022daa2dbc7acdc6af2c49226f26ba86d45c1843739b3fe74143",
    "docs/RawLens-Detail.jpg": "513b12905eafd44d411f9e594a889d4028275f4df2dfa2b077ac887b07cfae06",
    "docs/RawLens-3.2.0-ACR.png": "bdd5d4c4f3defce96ac8cb3eb8d27a8ce5a02ef839fc3d2b4c314326c7fad7bf",
    "Windows/resources/Windows-preview.png": "c751dfc35faa9a08b3ca3f73db6af647b8fdea6e24a54e027d048a5d65fff087",
}


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def check_showcase():
    readme = (ROOT / "README.md").read_text(encoding="utf-8")
    block, end, _ = readme.partition(END)
    require(end and hashlib.sha256(block.encode()).hexdigest() == SHOWCASE,
            "README 固定宣传区已改动，请恢复原封面、图注和对比区。")
    for name, expected in ART.items():
        require(digest(ROOT / name) == expected, f"固定图片已改变，请恢复 {name}")


def packages(version):
    cmake = (ROOT / "Windows/CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"^set\(RAWLENS_PREVIEW (\d+)\)", cmake, re.M)
    require(match, "无法确定 Windows 预览版编号")
    preview = int(match[1])
    suffix = f"-preview.{preview}" if preview else ""
    return [f"RawLens-{version}-arm64.dmg"] + [
        f"RawLens-{version}{suffix}-Windows-x64-{kind}.zip" for kind in ("CPU", "CUDA")
    ]


def run(*args, **kwargs):
    return subprocess.run(args, cwd=ROOT, check=True,
                          stdout=subprocess.PIPE, text=True, **kwargs).stdout.strip()


def publish(tag, paths, hashes, body):
    def api(path, *args):
        return run("gh", "api", f"repos/{REPO}/{path}", *args)

    same_version = re.compile(r"[vV]?" + re.escape(tag[1:]) + r"(?:[-+._].*)?")

    def matching():
        lines = api("releases?per_page=100", "--paginate", "--jq",
                    ".[] | {id,tag_name,draft}")
        return [r for r in map(json.loads, lines.splitlines())
                if same_version.fullmatch(r["tag_name"])]

    require(not run("git", "status", "--porcelain", "--untracked-files=no"),
            "请先提交桌面版源码和发布说明的改动")
    require(api(f"commits/{tag}", "--jq", ".sha") == run("git", "rev-parse", "HEAD"),
            "远程标签必须与本地 HEAD 指向同一提交")
    require(not matching(), "该版本已有发布或草稿，请核对现有条目，禁止重复发布")
    run("gh", "release", "create", tag, "--repo", REPO, "--draft", "--verify-tag",
        "--title", f"RAWLens {tag[1:]} · macOS 与 Windows", "--notes-file", "-",
        *map(str, paths), input=body)
    found = matching()
    require(len(found) == 1 and found[0]["draft"] and found[0]["tag_name"] == tag,
            "未找到唯一的桌面版草稿，已停止发布")
    path = f"releases/{found[0]['id']}"
    release = json.loads(api(path))
    assets = release["assets"]
    require(release["draft"] and release["body"].strip() == body.strip()
            and len(assets) == len(hashes)
            and all(a["state"] == "uploaded" and a["size"] > 0 for a in assets)
            and {a["name"]: a["digest"] for a in assets} ==
                {name: "sha256:" + value for name, value in hashes.items()},
            "远端校验失败，保留草稿，请检查发布说明、附件和校验值")
    print(api(path, "--method", "PATCH", "-F", "draft=false", "-F", "prerelease=false",
              "-f", "make_latest=true", "--jq", ".html_url"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--packages", type=Path)
    parser.add_argument("--notes", type=Path)
    parser.add_argument("--publish", action="store_true")
    args = parser.parse_args()
    check_showcase()
    version = (ROOT / "VERSION").read_text().strip()
    require(re.fullmatch(r"\d+\.\d+\.\d+", version), "请检查 VERSION")
    tag = "v" + version
    names = packages(version)
    print("固定宣传区校验通过", tag, *names, sep="\n")
    if not (args.packages or args.notes or args.publish):
        return
    require(args.packages and args.notes, "请同时指定 --packages 和 --notes")
    paths = [(args.packages / name).resolve() for name in names]
    for path in paths:
        require(path.is_file() and path.stat().st_size, f"缺少安装包 {path.name}")
    for path in paths[1:]:
        with zipfile.ZipFile(path) as archive:
            require("RawLens.exe" in archive.namelist() and not archive.testzip(),
                    f"Windows 压缩包校验失败 {path.name}")
    hashes = {p.name: digest(p) for p in paths}
    notes = args.notes.read_text(encoding="utf-8").strip()
    require(notes, "请提供本版更新说明")
    raw = f"https://raw.githubusercontent.com/{REPO}/{tag}"
    win = re.search(r"-preview\.(\d+)-", names[1])
    label = f"Windows x64 Preview {win[1]}" if win else "Windows x64"
    # MacUpdate.publicRelease needs the filename and this exact digest block first.
    body = (f"**macOS**　`{names[0]}`\n\n**DMG SHA-256**\n\n`{hashes[names[0]]}`\n\n"
            f"**{label}**　CPU 和 NVIDIA CUDA 两个 ZIP 见下方 Assets。\n\n"
            f"![RAWLens 首页，macOS 3.8.0 演示界面]({raw}/{HERO})\n\n{notes}\n\n"
            f"## 同一张 RAW 的显影对比\n\n![战斗机实拍局部对照]({raw}/{COMPARE})\n\n"
            "上方精修全图仅供构图参考。下方为同一张 DSC07926.ARW 的 0 EV 对照，"
            "左侧 RAWLens 3.2.0 Metal，右侧 Adobe Camera Raw 18.7（Adobe 颜色）。\n\n"
            "## Windows ZIP 校验值 · SHA-256\n\n"
            + "\n".join(f"- `{n}`　`{hashes[n]}`" for n in names[1:]))
    print(body)
    if args.publish:
        publish(tag, paths, hashes, body)


if __name__ == "__main__":
    main()
