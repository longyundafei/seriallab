#!/usr/bin/env python3
"""Download and extract the MSYS2 mingw64 dependency closure for SerialLab."""

from __future__ import annotations

import argparse
import hashlib
import shutil
import subprocess
import tempfile
import time
import urllib.request
from pathlib import Path


DEFAULT_PACKAGES = (
    "mingw-w64-x86_64-gtk4",
    "mingw-w64-x86_64-libserialport",
)


def read_sections(path: Path) -> dict[str, list[str]]:
    sections: dict[str, list[str]] = {}
    current = ""
    for raw_line in path.read_text(encoding="utf-8").splitlines():
        if raw_line.startswith("%") and raw_line.endswith("%"):
            current = raw_line.strip("%")
            sections[current] = []
        elif raw_line and current:
            sections[current].append(raw_line)
    return sections


def dependency_name(value: str) -> str:
    for marker in (">=", "<=", "=", ">", "<"):
        value = value.split(marker, 1)[0]
    return value.strip()


def download(url: str, destination: Path, expected_sha256: str = "") -> None:
    destination.parent.mkdir(parents=True, exist_ok=True)
    if destination.exists() and expected_sha256:
        digest = hashlib.sha256(destination.read_bytes()).hexdigest()
        if digest == expected_sha256:
            return

    temporary = destination.with_suffix(destination.suffix + ".part")
    for attempt in range(1, 4):
        try:
            print(f"Downloading {destination.name} ({attempt}/3)", flush=True)
            with urllib.request.urlopen(url, timeout=120) as response, temporary.open("wb") as output:
                shutil.copyfileobj(response, output)
            if expected_sha256:
                digest = hashlib.sha256(temporary.read_bytes()).hexdigest()
                if digest != expected_sha256:
                    raise RuntimeError(f"SHA-256 mismatch for {destination.name}")
            temporary.replace(destination)
            return
        except Exception:
            temporary.unlink(missing_ok=True)
            if attempt == 3:
                raise
            time.sleep(attempt * 2)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--database", type=Path, required=True)
    parser.add_argument("--repo-url", default="https://repo.msys2.org/mingw/mingw64")
    parser.add_argument("--cache", type=Path, required=True)
    parser.add_argument("--sysroot", type=Path, required=True)
    parser.add_argument("packages", nargs="*", default=DEFAULT_PACKAGES)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="seriallab-msys2-db-") as temporary:
        database_dir = Path(temporary)
        subprocess.run(["tar", "-xf", str(args.database), "-C", str(database_dir)], check=True)

        packages: dict[str, dict[str, list[str]]] = {}
        providers: dict[str, str] = {}
        for description in database_dir.glob("*/desc"):
            metadata = read_sections(description)
            name = metadata.get("NAME", [""])[0]
            if not name:
                continue
            packages[name] = metadata
            for provided in metadata.get("PROVIDES", []):
                providers[dependency_name(provided)] = name

        resolved: set[str] = set()
        pending = list(args.packages)
        while pending:
            requested = dependency_name(pending.pop())
            name = requested if requested in packages else providers.get(requested, "")
            if not name:
                if requested.startswith("mingw-w64-"):
                    raise RuntimeError(f"MSYS2 package not found: {requested}")
                continue
            if name in resolved:
                continue
            resolved.add(name)
            pending.extend(packages[name].get("DEPENDS", []))

        print(f"Resolved {len(resolved)} MSYS2 packages", flush=True)
        args.sysroot.mkdir(parents=True, exist_ok=True)
        for name in sorted(resolved):
            metadata = packages[name]
            filename = metadata["FILENAME"][0]
            sha256 = metadata["SHA256SUM"][0]
            archive = args.cache / filename
            download(f"{args.repo_url}/{filename}", archive, sha256)
            subprocess.run(["tar", "-xf", str(archive), "-C", str(args.sysroot)], check=True)

    print(f"MSYS2 sysroot ready at {args.sysroot}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
