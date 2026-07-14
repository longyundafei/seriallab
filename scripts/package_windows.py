#!/usr/bin/env python3
"""Create a portable Windows bundle from a MinGW-built SerialLab executable."""

from __future__ import annotations

import argparse
import re
import shutil
import subprocess
from collections import deque
from pathlib import Path


DLL_PATTERN = re.compile(r"DLL Name:\s*(.+)")


def imported_dlls(binary: Path, objdump: str) -> list[str]:
    result = subprocess.run(
        [objdump, "-p", str(binary)], check=True, capture_output=True, text=True
    )
    return [match.group(1).strip() for match in DLL_PATTERN.finditer(result.stdout)]


def copy_tree(source: Path, destination: Path) -> None:
    if source.exists():
        shutil.copytree(source, destination, dirs_exist_ok=True)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--prefix", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--objdump", default="x86_64-w64-mingw32-objdump")
    args = parser.parse_args()

    if args.output.exists():
        shutil.rmtree(args.output)
    args.output.mkdir(parents=True)

    executable = args.output / "SerialLab.exe"
    shutil.copy2(args.exe, executable)

    loader_source = args.prefix / "lib/gdk-pixbuf-2.0/2.10.0/loaders"
    loader_output = args.output / "lib/gdk-pixbuf-2.0/2.10.0/loaders"
    loader_output.mkdir(parents=True, exist_ok=True)
    initial_binaries = [executable]
    for loader in loader_source.glob("*.dll"):
        destination = loader_output / loader.name
        shutil.copy2(loader, destination)
        initial_binaries.append(destination)

    query_loaders = args.prefix / "bin/gdk-pixbuf-query-loaders.exe"
    if query_loaders.exists():
        destination = args.output / query_loaders.name
        shutil.copy2(query_loaders, destination)
        initial_binaries.append(destination)

    available = {path.name.lower(): path for path in (args.prefix / "bin").glob("*.dll")}
    copied: dict[str, Path] = {}
    queue = deque(initial_binaries)
    while queue:
        binary = queue.popleft()
        for dll_name in imported_dlls(binary, args.objdump):
            key = dll_name.lower()
            if key in copied:
                continue
            source = available.get(key)
            if source is None:
                continue
            destination = args.output / source.name
            shutil.copy2(source, destination)
            copied[key] = destination
            queue.append(destination)

    copy_tree(args.prefix / "share/glib-2.0/schemas", args.output / "share/glib-2.0/schemas")
    copy_tree(args.prefix / "share/icons/Adwaita", args.output / "share/icons/Adwaita")
    copy_tree(args.prefix / "share/icons/hicolor", args.output / "share/icons/hicolor")
    copy_tree(args.prefix / "share/mime", args.output / "share/mime")
    copy_tree(args.prefix / "etc/fonts", args.output / "etc/fonts")
    copy_tree(args.prefix / "share/fontconfig", args.output / "share/fontconfig")

    schema_dir = args.output / "share/glib-2.0/schemas"
    schema_compiler = shutil.which("glib-compile-schemas")
    if schema_compiler and schema_dir.exists():
        subprocess.run([schema_compiler, str(schema_dir)], check=True)

    icon_cache = shutil.which("gtk4-update-icon-cache")
    if icon_cache:
        for icon_dir in (args.output / "share/icons/Adwaita",
                         args.output / "share/icons/hicolor"):
            if icon_dir.exists():
                subprocess.run([icon_cache, "-f", str(icon_dir)], check=True)

    project_root = Path(__file__).resolve().parent.parent
    shutil.copy2(project_root / "packaging/windows/Launch-SerialLab.bat", args.output)
    shutil.copy2(project_root / "packaging/windows/README-Windows.txt", args.output)

    print(f"Copied {len(copied)} runtime DLLs")
    print(f"Portable bundle ready at {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
