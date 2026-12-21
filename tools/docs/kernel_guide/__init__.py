"""把阶段导读和相邻版本的源码放在一起。生成的站点可直接从本地打开。"""

from __future__ import annotations

from dataclasses import dataclass
from difflib import SequenceMatcher
from html import escape
import json
from pathlib import Path
import re
import shutil

# 上一步、下一步和 changes.patch 跟着源码演进，首页按实验号查找。
STAGES = ("lab0", "lab1", "lab2", "lab3-s", "lab4-pages", "lab4-map",
          "lab3", "lab4", "lab5", "lab6", "lab7", "lab4-abi",
          "lab8", "lab9-mount", "lab9", "lab10", "lab11", "lab12")


@dataclass
class Stage:
    key: str
    api: str
    title: str
    body: str
    files: dict[str, str]

    @property
    def intro(self) -> str:
        return self.body.split("\n\n", 1)[0]

    @property
    def lab(self) -> int | None:
        """lab4-pages、lab4-map 和 lab4-abi 都在实验四下面。"""
        if self.key == "complete":
            return None
        return int(self.key.removeprefix("lab").partition("-")[0])


def stage_info(project: Path, key: str, api: str) -> Stage:
    folder = project if key == "complete" else project / "stages" / key
    files = {p.name: p.read_text() for p in sorted((folder / "src").iterdir()) if p.is_file()}
    title = "完整内核"
    body = """启动后先运行各实验的测试。等到 `oslab> ` 出现，再试一条自己的命令。

## 怎样运行

在参考工程的根目录执行 `make build`，再执行 `make run`。要看判定结果，用 `make judge`。和自己的内核共用 `/tmp/oslab/kernel.elf`，换工程后先重新构建。

实验十二要看画面或试按键，在 Ubuntu 桌面用 `make run display=1` 启动。命令在串口终端输入，游戏按键交给图形窗口。默认的 `make judge` 无须开窗也会检查图形和输入。

## 从哪里读起

先在 `oslab_main` 找到入口。留意哪一步开始占用普通页，哪一步才挂载 shell 使用的 MiniFS 镜像。查一条具体调用时，可以从上方的函数索引进入。"""
    if key != "complete":
        heading, _, body = (folder / "README.md").read_text().strip().partition("\n")
        title = heading.lstrip("# ").strip()
    return Stage(key, api, title, body.strip(), files)


def link(target: str, label: str, cls: str = "") -> str:
    return f'<a class="{cls}" href="{escape(target)}">{escape(label)}</a>'


def page(path: Path, title: str, content: str, root: str, language: str, kind: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(f'''<!doctype html>
<html lang="zh-CN">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width,initial-scale=1">
  <title>{escape(title)} · OSLab {escape(language)}</title>
  <link rel="stylesheet" href="{root}guide.css">
  <script defer src="{root}guide.js"></script>
</head>
<body class="{kind}">
<a class="skip" href="#main">跳到正文</a>
<header><div class="bar">
  <a class="brand" href="{root}index.html"><span>OS</span>Lab <b>{escape(language)}</b></a>
  <nav aria-label="参考文档">{link(root + "index.html#chapters", "实验导读")}
    {link(root + "index.html#libraries", "库与启动代码")}</nav>
</div></header>
<main id="main">{content}</main>
<footer>山东大学　操作系统课程实验　<span>RV64 · QEMU / OpenSBI</span></footer>
</body></html>
''')


_MARKUP = re.compile(r"`([^`\n]+)`|\[([^\]\n]+)\]\(([^)\n]+)\)")


def inline(raw: str, files: dict[str, str] | None = None) -> str:
    """导读只用行内代码、本阶段源文件和变化列表三个链接形式。"""
    parts = []
    end = 0
    for token in _MARKUP.finditer(raw):
        parts.append(escape(raw[end:token.start()]))
        code, label, path = token.groups()
        if code is not None:
            parts.append(f"<code>{escape(code)}</code>")
        elif path.startswith("src/") and files and path[4:] in files:
            parts.append(link(path[4:] + ".html", label, "file"))
        elif path == "changes.patch" and files:
            parts.append(link("#changes", label))
        else:
            parts.append(escape(label))
        end = token.end()
    parts.append(escape(raw[end:]))
    return "".join(parts)


def reading(stage: Stage) -> str:
    """README 中的段落、小标题、列表和示例。有无脚本都可以阅读。"""
    result = []
    for chunk in re.split(r"\n\s*\n", stage.body):
        if chunk.startswith("## "):
            result.append(f"<h2>{inline(chunk[3:])}</h2>")
        elif chunk.startswith("```") and chunk.endswith("```"):
            result.append("<pre>" + escape(chunk.partition("\n")[2][:-3].rstrip("\n")) + "</pre>")
        elif re.match(r"(?:1\.|-)\s", chunk):
            tag = "ul" if chunk.startswith("- ") else "ol"
            items = [inline(row, stage.files) for row in re.split(r"(?m)^(?:\d+\.|-) ", chunk) if row]
            result.append(f"<{tag}>" + "".join(f"<li>{item}</li>" for item in items) + f"</{tag}>")
        else:
            result.append(f"<p>{inline(chunk, stage.files)}</p>")
    return "\n".join(result)


def definitions(files: dict[str, str]) -> dict[str, dict[str, int]]:
    """索引定义所在的源码行。完整签名和字段仍可从 Doxygen 与 rustdoc 查阅。"""
    result = {}
    for name, text in files.items():
        symbols = {}
        for line_no, line in enumerate(text.splitlines(), 1):
            if name.endswith(".rs"):
                hit = re.search(r"^\s*(?:(?:pub(?:\(\w+\))?|unsafe|extern \"C\"|const|async)\s+)*"
                                r"(?:fn|struct|enum|trait|type|union)\s+(\w+)", line)
                if not hit:
                    hit = re.match(r"^\s*(?:pub(?:\(\w+\))?\s+)?(?:const|static(?: mut)?)\s+"
                                   r"([a-zA-Z_]\w+)\s*:", line)
            elif name.endswith(".S"):
                hit = re.match(r"^\s*(?:\.equ\s+)?([a-zA-Z_]\w*)\s*[:,]", line)
            else:
                hit = re.match(r"^(?:[\w]+\s+)+\**([a-zA-Z_]\w*)\s*\(", line)
                if not hit:
                    hit = re.match(r"^(?:typedef )?(?:struct|enum|union)\s+(\w+)\s*\{", line)
                if not hit:
                    # 仅收录带值的宏，跳过头文件的防重入标记。
                    hit = re.match(r"^#define\s+(\w+)(?=\(|\s+\S)", line)
                if not hit:
                    hit = re.match(r"^\s+([A-Z][A-Z0-9_]*)\s*(?:=(?!=)|,\s*/\*\*<)", line)
            if hit:
                symbols.setdefault(hit[1], line_no)
        result[name] = symbols
    return result


def home(site: Path, language: str, stages: list[Stage], libraries: list[tuple[str, str]],
         extras: list[tuple[str, str]]) -> None:
    full, *labs = stages
    rows = []
    # 同一个实验的各个阶段之间保留程序实际演进的顺序。
    for stage in [*sorted(labs, key=lambda item: item.lab), full]:
        path = f"read/{stage.key}/"
        entries = json.dumps(definitions(stage.files), separators=(",", ":"))
        lab = stage.lab if stage.lab is not None else ""
        rows.append(f'''<li data-index="{escape(entries)}" data-path="{path}" data-lab="{lab}">
  <div class="number">{escape(stage.key)}</div>
  <div class="topic"><h3>{link(path + 'index.html', stage.title)}</h3>
    <p>{inline(stage.intro)}</p><div class="matches"></div></div>
  {link(stage.api, "函数索引", "api")}
</li>''')
    sections = "".join(f"<li>{link(path, name)}</li>" for path, name in libraries)
    sources = "".join(f"<li>{link(path, name.split('/')[-1])}</li>" for path, name in extras)
    content = f'''<section class="intro">
  <div><div class="eyebrow">操作系统课程实验　/　参考实现</div>
  <h1>{language} 内核导读</h1>
  <p>按实验号找一份能运行的代码。打开修改过的文件，点“只看改动”就能对照前一个阶段。</p></div>
  <div class="jump">{link("read/complete/index.html", "阅读完整内核", "primary")}
  {link(full.api, "完整函数索引")}</div>
</section>
<section id="chapters">
  <div class="tools"><h2>按实验查阅</h2>
    <div class="search enhanced" hidden>
      <label for="lookup">查找</label>
      <input id="lookup" type="search" placeholder="实验号、文件、函数、类型或常量" autocomplete="off" spellcheck="false">
      <button type="button" id="clear" hidden>清除</button>
    </div>
  </div>
  <p class="muted" id="notice" role="status">搜“实验四”或“4”看物理页、页表和两次验收。源码里的“上一步”按代码编写顺序走，例如做完页表才能让实验三的程序进入用户态。</p>
  <ol class="chapters">{"".join(rows)}</ol>
</section>
<section id="libraries">
  <h2>随工程提供的库</h2><ul class="links">{sections}</ul>
  <h2>启动、链接与教学示例</h2><ul class="links">{sources}</ul>
</section>'''
    page(site / "index.html", "内核导读", content, "", language, "home")

@dataclass
class Revision:
    name: str
    status: str
    rows: str
    added: int
    removed: int

    @property
    def counts(self) -> str:
        parts = []
        if self.added:
            parts.append(f'<span class="more">+{self.added}</span>')
        if self.removed:
            parts.append(f'<span class="less">−{self.removed}</span>')
        return " ".join(parts)


def compare(name: str, before: str | None, after: str | None) -> Revision:
    """按原文件行号生成锚点。删除行保留旧号，供对照时定位。"""
    old, new = (before or "").splitlines(), (after or "").splitlines()
    rows = []
    added = removed = 0
    if before is None or after is None or before == after:
        status = "新增" if before is None else "移除" if after is None else "沿用"
        lines = old if after is None else new
        if before is None:
            added = len(lines)
        if after is None:
            removed = len(lines)
        for i, line in enumerate(lines, 1):
            rows.append(source_line(i, line))
    else:
        status = "修改"
        for op, i, j, u, v in SequenceMatcher(None, old, new, autojunk=False).get_opcodes():
            if op == "equal":
                for offset, line in enumerate(new[u:v]):
                    far = (u == 0 or offset >= 3) and (v == len(new) or v - u - offset > 3)
                    if far and (offset == 0 or offset == 3 and u > 0):
                        rows.append('<span class="gap" aria-hidden="true">···</span>')
                    rows.append(source_line(u + offset + 1, line, "far" if far else ""))
            else:
                added += v - u
                removed += j - i
                for index in range(i, j):
                    rows.append(source_line(index + 1, old[index], "del"))
                for index in range(u, v):
                    rows.append(source_line(index + 1, new[index], "ins"))
    return Revision(name, status, "".join(rows), added, removed)


def source_line(number: int, text: str, kind: str = "") -> str:
    anchor = ("old" if kind == "del" else "L") + str(number)
    marker = {"ins": "新增", "del": "删除"}.get(kind, "")
    note = text.lstrip().startswith(("//", "/*", "* ", "*/"))
    cls = "line " + kind + (" comment" if note else "")
    return (f'<span class="{cls.strip()}" id="{anchor}">'
            f'<a href="#{anchor}" tabindex="-1" data-n="{number}" aria-label="{marker}第 {number} 行"></a>'
            f'<code>{escape(text)}\n</code></span>')


def source_panel(lines: str, changed: bool) -> str:
    mode = ('<button type="button" id="mode" aria-pressed="false">只看改动</button>'
            if changed else "")
    return f'''<div class="source">
  <div class="controls enhanced" hidden>{mode}
    <button type="button" id="wrap" aria-pressed="false">自动换行</button>
    <a href="#main">回到页首</a>
  </div>
  <pre id="listing" tabindex="0" aria-label="源代码">{lines}</pre>
</div>'''


def extra_source(site: Path, file: Path, name: str, language: str) -> tuple[str, str]:
    relative = f"source/{name}.html"
    root = "../" * relative.count("/")
    lines = "".join(source_line(i, line) for i, line in enumerate(file.read_text().splitlines(), 1))
    content = (f'<div class="eyebrow">{link(root + "index.html#libraries", "库与启动代码")}</div>'
               f'<h1>{escape(file.name)}</h1><p class="muted">{escape(name)}</p>'
               + source_panel(lines, False))
    page(site / relative, file.name, content, root, language, "sourcefile")
    return relative, name


def guide_page(folder: Path, language: str, stage: Stage, previous: Stage | None,
               following: Stage | None, revisions: list[Revision]) -> None:
    def adjacent(other: Stage | None, prefix: str) -> str:
        if not other:
            return "<span></span>"
        return link("../" + other.key + "/index.html", prefix + "　" + other.title)

    workdir = f"~/oslab/reference/{language.lower()}-kernel"
    if stage.key != "complete":
        workdir += "/stages/" + stage.key
    older = previous.key if previous else None
    trail = (f'<nav class="trail" aria-label="相邻阶段">{adjacent(previous, "上一步")}'
             f'{adjacent(following, "下一步")}</nav>')
    entries = []
    for revision in sorted(revisions, key=lambda rev: (rev.status == "沿用", rev.name)):
        path = revision.name + ".html"
        diff = (link(path + "#diff", "看改动", "enhanced delta") if revision.status == "修改" else "")
        entries.append(f'''<li><div>{link(path, revision.name, "file")}
  <span class="state">{revision.status}</span></div>
  <div>{revision.counts} {diff}</div></li>''')
    caption = (f"与 {older} 的 src 目录比较。数字是增加和删除的行数，包含注释。"
               if older else "这是第一个阶段。打开文件查看源码。")
    content = f'''<div class="eyebrow">{link("../../index.html#chapters", "实验导读")} / {stage.key}</div>
  <div class="headline"><h1>{escape(stage.title)}</h1>{link("../../" + stage.api, "函数索引", "primary")}</div>
  <p class="muted folder">工作目录　<code>{escape(workdir)}</code></p>
  <div class="columns"><article>{reading(stage)}</article>
  <section id="changes"><h2>阶段源码</h2><p class="muted">{caption}</p>
  <ul class="files">{"".join(entries)}</ul></section></div>
  {trail}'''
    page(folder / "index.html", stage.title, content, "../../", language, "stage")


def source_page(folder: Path, language: str, stage: Stage, previous: Stage | None,
                following: Stage | None, revision: Revision) -> None:
    name = revision.name
    facts = revision.status
    if previous and revision.status == "修改":
        facts = f"与 {previous.key} 比较　{revision.counts}"
    if revision.status == "移除":
        facts = "本阶段已移除这个文件。下方保留上一阶段的内容。"
    related = []
    for label, other in [("上一步", previous), ("下一步", following)]:
        if other and name in other.files:
            related.append(link("../" + other.key + "/" + name + ".html", label + " " + other.key))
    content = f'''<div class="eyebrow">{link("index.html", stage.title)} / {stage.key}</div>
  <div class="headline"><h1>{escape(name)}</h1>{link("index.html#changes", "全部文件")}</div>
  <div class="facts"><span>{facts}</span><nav aria-label="相邻版本">{"".join(related)}</nav></div>
  {source_panel(revision.rows, revision.status == "修改")}'''
    page(folder / (name + ".html"), f"{stage.key} / {name}", content, "../../", language, "sourcefile")


def build(site: Path, project: Path, language: str, paths: list[tuple[str, str]],
          libraries: list[tuple[str, str]], extras: list[tuple[str, str]]) -> None:
    """paths 以完整内核开头。对照时按教学顺序往后走，完整内核放在最后。"""
    stages = [stage_info(project, key, api) for key, api in paths]
    here = Path(__file__).parent
    for name in ("guide.css", "guide.js"):
        shutil.copyfile(here / name, site / name)
    home(site, language, stages, libraries, extras)
    ordered = [*stages[1:], stages[0]]
    for i, stage in enumerate(ordered):
        previous = ordered[i - 1] if i else None
        following = ordered[i + 1] if i + 1 < len(ordered) else None
        old = previous.files if previous else {}
        folder = site / "read" / stage.key
        revisions = [compare(name, old.get(name), stage.files.get(name))
                     for name in sorted(old.keys() | stage.files.keys())]
        guide_page(folder, language, stage, previous, following, revisions)
        for revision in revisions:
            source_page(folder, language, stage, previous, following, revision)
