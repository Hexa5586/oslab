"""Build the offline C and Rust reference, using the real manifests of each stage."""
from __future__ import annotations

import os
import re
import shlex
import shutil
from pathlib import Path
import subprocess
import tempfile
import tomllib

if __package__:
    from . import kernel_guide
    from .kernel_guide import doxygen_filter
else:
    import kernel_guide
    from kernel_guide import doxygen_filter

ROOT = Path(__file__).resolve().parents[2]
TARGET = "riscv64imac-unknown-none-elf"


def doxygen(project: Path, inputs: list[Path], output: Path, title: str) -> None:
    output.mkdir(parents=True)
    config = (ROOT / "tools/docs/kernel-api.doxy").read_text()
    config += (f'\nPROJECT_NAME = "{title}"\nOUTPUT_DIRECTORY = "{output.parent}"\nHTML_OUTPUT = "{output.name}"\n'
               f'STRIP_FROM_PATH = "{ROOT}"\n')
    names = doxygen_filter.implementations(inputs)
    env = dict(os.environ, OSLAB_DOXYGEN_DEFINITIONS=" ".join(sorted(names)))
    reader = shlex.join(["python3", "-B", doxygen_filter.__file__])
    config += f'FILTER_PATTERNS = *.h="{reader}"\nFILTER_SOURCE_FILES = NO\n'
    config += "INPUT = " + " ".join(f'"{path}"' for path in inputs)
    subprocess.run(["doxygen", "-"], input=config + "\n", text=True, cwd=project, env=env, check=True)
    fix_doxygen_indexes(output)


def fix_doxygen_indexes(folder: Path) -> None:
    """Doxygen 1.18 的小索引缺字母锚点，大索引把 A 和下划线指到了错误的页。"""
    # 同一个索引可能分布在 globals.html、globals_a.html 等多个文件中。
    # 函数、类型、成员变量有各自的字母表，不能跨表跳转。
    indexes = {}
    for pattern in ("globals*.html", "functions*.html"):
        for path in folder.glob(pattern):
            family = re.sub(r"_(?:[a-z0-9]|_|_5F)$", "", path.stem)
            indexes.setdefault(family, {})[path] = path.read_text()
    for pages in indexes.values():
        sections = {anchor.removeprefix("index_"): f"{path.name}#{anchor}"
                    for path, text in pages.items()
                    for anchor in re.findall(r'id="(index_\w+)"', text)}
        if "_5F" in sections:
            sections["_"] = sections["_5F"]
        for page, original in pages.items():
            text = original
            for target, key in re.findall(r'href="([^"#]*#index_(\w+))"', original):
                if key in sections:
                    dest = sections[key].removeprefix(page.name) if target.startswith("#") else sections[key]
                    text = text.replace(f'href="{target}"', f'href="{dest}"')
                elif target.startswith("#") and len(key) == 1:
                    # 短列表没有分组标题，把锚点放在第一个以该字母开头的条目上。
                    text = re.sub(rf"<li>(?={re.escape(key)})", f'<li id="index_{key}">',
                                  text, count=1, flags=re.I)
            if text != original:
                page.write_text(text)


def stage_manifest(project: Path, overlay: Path, crate_name: str) -> Path:
    """Give rustdoc a distinct library name without changing the stage's package/lock."""
    destination = overlay / "stages" / project.name
    destination.mkdir(parents=True)
    (destination / "src").symlink_to(project / "src", target_is_directory=True)
    (destination / "Cargo.lock").write_bytes((project / "Cargo.lock").read_bytes())
    source = (project / "Cargo.toml").read_text()
    path = destination / "Cargo.toml"
    path.write_text(source.replace("[lib]\n", f'[lib]\nname = "{crate_name}"\n', 1))
    return path


def rustdoc(project: Path, manifest: Path, work: Path, packages: list[str]) -> Path:
    target_dir = work / "cargo"
    command = ["cargo", "doc", "--locked", "--offline", "--no-deps", "--document-private-items",
               "--target", TARGET, "--target-dir", str(target_dir), "--manifest-path", str(manifest)]
    for package in packages:
        command.extend(["-p", package])
    # include! 从调用处的源文件解析相对路径。若传绝对路径，rustdoc 会把
    # 构建者的主目录名也放进 Source 链接，连离线文档的子目录都会带上它。
    teaching = os.path.relpath(ROOT / "labs/support/teaching", project / "src")
    env = dict(os.environ, OSLAB_TEACHING_DIR=teaching)
    # A dependency's source link may reveal the absolute checkout location even
    # when Cargo was invoked from its consumer. Publish course-relative paths.
    encoded = env.get("CARGO_ENCODED_RUSTDOCFLAGS")
    flags = encoded.split("\x1f") if encoded else shlex.split(env.get("RUSTDOCFLAGS", ""))
    env["CARGO_ENCODED_RUSTDOCFLAGS"] = "\x1f".join([
        *flags, "-Z", "unstable-options", "--enable-index-page", "--document-hidden-items",
        "--remap-path-prefix", f"{ROOT}=.",
        "--remap-path-prefix", f"{work / 'rust-kernel'}=reference/rust-kernel",
    ])
    subprocess.run(command, cwd=project, env=env, check=True)
    return target_dir / TARGET / "doc"


def source_listing(site: Path, file: Path, language: str) -> tuple[str, str]:
    return kernel_guide.extra_source(site, file, file.relative_to(ROOT).as_posix(), language)


def extra_sources(project: Path) -> list[Path]:
    """启动与教学辅助代码。阶段中的汇编由各自的源码页展示。"""
    return sorted([project / "kernel.ld", *(project / "boot").rglob("*.S"),
                   *(project / "src").glob("teaching*")])


def build_c(project: Path, stages: list[str], site: Path) -> None:
    rows = []
    for stage in stages:
        full = stage == "complete"
        kernel = project if full else project / "stages" / stage
        title = "完整参考内核" if full else stage
        inputs = [kernel / "src", project / "include"]
        if full:
            inputs += [project / "lib", ROOT / "labs/support/teaching/kernel-c.h",
                       ROOT / "labs/support/teaching/pages-c.h"]
        doxygen(project, inputs, site / stage, "OSLab C · " + title)
        rows.append((stage, f"{stage}/index.html"))
    sources = [source_listing(site, file, "C") for file in extra_sources(project)]
    kernel_guide.build(site, project, "C", rows, [("complete/files.html", "C 头文件与库源码")], sources)


def build_rust(project: Path, stages: list[str], site: Path, work: Path) -> None:
    manifest = tomllib.loads((project / "Cargo.toml").read_text())
    packages = [manifest["package"]["name"], *manifest["dependencies"]]
    # Preserve each real manifest's relative paths to shared libraries and platform definitions.
    overlay = work / "rust-kernel"
    overlay.mkdir()
    for directory in ("lib", "config"):
        (overlay / directory).symlink_to(project / directory, target_is_directory=True)
    rows = []
    for stage in stages:
        full = stage == "complete"
        kernel = project if full else project / "stages" / stage
        crate_name = packages[0].replace("-", "_") if full else "oslab_" + stage.replace("-", "_")
        manifest_path = project / "Cargo.toml" if full else stage_manifest(kernel, overlay, crate_name)
        rust_out = rustdoc(kernel, manifest_path, work, packages if full else [packages[0]])
        rows.append((stage, f"rustdoc/{crate_name}/index.html"))
    shutil.copytree(rust_out, site / "rustdoc", ignore=shutil.ignore_patterns(".*"))
    sources = [source_listing(site, file, "Rust") for file in extra_sources(project)]
    sources.extend(source_listing(site, file, "Rust") for file in
                   sorted((ROOT / "labs/support/teaching").glob("*-rust.rs")))
    doxygen(project, [project / "lib/heap/core"], site / "heap", "Rust 固定堆的 C 实现")
    libraries = [(f"rustdoc/{name.replace('-', '_')}/index.html", name) for name in packages[1:]]
    kernel_guide.build(site, project, "Rust", rows, [*libraries, ("heap/index.html", "Rust 固定堆的 C 实现")], sources)


def publish(site: Path, destination: Path) -> None:
    """Replace a complete generated tree, dropping pages removed since the previous build."""
    previous = site.with_name(site.name + "-previous")
    if destination.exists():
        destination.rename(previous)
    try:
        site.rename(destination)
    except OSError:
        if previous.exists():
            previous.rename(destination)
        raise


def build() -> None:
    reference = ROOT / "reference"
    c = reference / "c-kernel"
    rust = reference / "rust-kernel"
    stages = ["complete", *kernel_guide.STAGES]
    with tempfile.TemporaryDirectory(prefix=".kernel-docs-", dir=reference) as temporary:
        work = Path(temporary)
        c_site = work / "c-docs"
        rust_site = work / "rust-docs"
        build_c(c, stages, c_site)
        build_rust(rust, stages, rust_site, work)
        publish(c_site, c / "docs")
        publish(rust_site, rust / "docs")


if __name__ == "__main__":
    build()
