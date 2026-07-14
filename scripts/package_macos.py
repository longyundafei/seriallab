#!/usr/bin/env python3
"""Build a relocatable, ad-hoc-signed SerialLab macOS application bundle."""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
from collections import deque
from pathlib import Path


def dependencies(binary: Path) -> list[str]:
    output = subprocess.run(
        ["otool", "-L", str(binary)], check=True, capture_output=True, text=True
    ).stdout.splitlines()[1:]
    return [line.strip().split(" ", 1)[0] for line in output if line.startswith("\t")]


def is_system(path: str) -> bool:
    return path.startswith("/usr/lib/") or path.startswith("/System/Library/")


def resolve_dependency(path: str) -> Path:
    if path.startswith("@"):
        name = Path(path).name
        direct = Path("/opt/homebrew/lib") / name
        if direct.exists():
            return direct.resolve()
        matches = list(Path("/opt/homebrew/Cellar").glob(f"*/*/lib/{name}"))
        if matches:
            return matches[0].resolve()
        raise RuntimeError(f"Unable to resolve Homebrew dependency: {path}")
    return Path(path).resolve()


def run(*arguments: str | Path) -> None:
    subprocess.run([str(argument) for argument in arguments], check=True,
                   capture_output=True, text=True)


def copy_tree(source: Path, destination: Path) -> None:
    if source.exists():
        shutil.copytree(source, destination, dirs_exist_ok=True, symlinks=False)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    project = Path(__file__).resolve().parent.parent
    app = args.output
    contents = app / "Contents"
    macos = contents / "MacOS"
    frameworks = contents / "Frameworks"
    resources = contents / "Resources"
    if app.exists():
        shutil.rmtree(app)
    macos.mkdir(parents=True)
    frameworks.mkdir()
    resources.mkdir()

    shutil.copy2(project / "packaging/macos/Info.plist", contents / "Info.plist")
    shutil.copy2(project / "assets/icon/SerialLab.icns", resources / "SerialLab.icns")
    main_binary = macos / "SerialLab"
    shutil.copy2(args.exe, main_binary)
    query_source = Path(shutil.which("gdk-pixbuf-query-loaders") or "")
    if not query_source.exists():
        raise RuntimeError("gdk-pixbuf-query-loaders was not found")
    query_binary = macos / "gdk-pixbuf-query-loaders"
    shutil.copy2(query_source, query_binary)

    loader_source = Path("/opt/homebrew/lib/gdk-pixbuf-2.0/2.10.0/loaders")
    loader_dir = resources / "lib/gdk-pixbuf-2.0/2.10.0/loaders"
    loader_dir.mkdir(parents=True)
    loaders: list[Path] = []
    for source in loader_source.glob("*.so"):
        destination = loader_dir / source.name
        shutil.copy2(source.resolve(), destination)
        loaders.append(destination)

    queue = deque([(main_binary, "main"), (query_binary, "main")])
    queue.extend((loader, "loader") for loader in loaders)
    copied: dict[str, Path] = {}
    processed: set[Path] = set()
    while queue:
        binary, kind = queue.popleft()
        if binary in processed:
            continue
        processed.add(binary)
        for dependency in dependencies(binary):
            if is_system(dependency):
                continue
            source = resolve_dependency(dependency)
            if not source.exists():
                raise RuntimeError(f"Missing dependency: {dependency}")
            destination = copied.get(str(source))
            if destination is None:
                destination = frameworks / source.name
                shutil.copy2(source, destination)
                copied[str(source)] = destination
                queue.append((destination, "framework"))
            replacement = (
                f"@loader_path/{destination.name}" if kind == "framework"
                else f"@rpath/{destination.name}"
            )
            run("install_name_tool", "-change", dependency, replacement, binary)

        if kind == "framework":
            run("install_name_tool", "-id", f"@rpath/{binary.name}", binary)
        elif kind == "main":
            run("install_name_tool", "-add_rpath", "@executable_path/../Frameworks", binary)
        elif kind == "loader":
            run("install_name_tool", "-add_rpath", "@loader_path/../../../../../Frameworks", binary)

    copy_tree(Path("/opt/homebrew/share/glib-2.0/schemas"), resources / "share/glib-2.0/schemas")
    copy_tree(Path("/opt/homebrew/opt/adwaita-icon-theme/share/icons/Adwaita"),
              resources / "share/icons/Adwaita")
    copy_tree(Path("/opt/homebrew/share/icons/hicolor"), resources / "share/icons/hicolor")
    copy_tree(Path("/opt/homebrew/opt/gtk4/share/gtk-4.0"), resources / "share/gtk-4.0")
    copy_tree(Path("/opt/homebrew/etc/fonts"), resources / "etc/fonts")
    copy_tree(Path("/opt/homebrew/share/fontconfig"), resources / "share/fontconfig")

    for binary in [*loaders, *frameworks.glob("*.dylib"), main_binary, query_binary]:
        run("codesign", "--force", "--sign", "-", binary)
    run("codesign", "--force", "--deep", "--sign", "-", app)
    print(f"Copied {len(copied)} dynamic libraries")
    print(f"macOS app ready at {app}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
