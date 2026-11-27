#!/usr/bin/env python3
"""Create source/artifact SHA-256 provenance without committing existing work.

Example:
  python tools/release_manifest.py --output /tmp/watch-release.json \
    --artifact firmware=/path/to/firmware.bin --artifact android=SmartWatchCompanion.apk

Use --require-clean for a release build after the owner reviews the working tree.
"""
import argparse
import hashlib
import json
import platform
import subprocess
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EXTENSIONS = {".cpp", ".h", ".ino", ".kt", ".swift", ".py", ".md", ".xml", ".plist", ".entitlements", ".gradle", ".properties", ".ini", ".json", ".yml", ".yaml", ".sh", ".bat", ".jar", ".kts", ".toml"}
EXCLUDED = {".git", ".pio", "build", "out", "obj", "__pycache__", "managed_components", ".gradle", ".build", "SmartWatchMac.app"}


def sha256(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as source:
        for data in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(data)
    return digest.hexdigest()


def git(*args):
    result = subprocess.run(["git", "-C", str(ROOT), *args], text=True, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    return result.stdout.strip() if result.returncode == 0 else None


def source_files(exclude_paths=()):
    excluded_paths = {Path(path).resolve() for path in exclude_paths}
    for parent in ("firmware", "android", "mac", "case", "tools", "docs", ".github"):
        for path in sorted((ROOT / parent).rglob("*")):
            relative = path.relative_to(ROOT)
            generated = relative.as_posix() in {"firmware/sdkconfig.defaults", "firmware/sdkconfig.xiao"} or any(
                part.startswith(("out.previous-", ".case-staging-")) for part in relative.parts
            )
            source = path.suffix in EXTENSIONS or path.name in {"Makefile", "CMakeLists.txt", "gradlew"} or path.name.startswith("sdkconfig.")
            if path.is_file() and path.resolve() not in excluded_paths and not generated and not (set(relative.parts) & EXCLUDED) and source:
                yield relative.as_posix(), path
    for name in ("README.md", "release.json", ".gitignore"):
        if (ROOT / name).is_file() and (ROOT / name).resolve() not in excluded_paths:
            yield name, ROOT / name


def make_manifest(artifacts=(), tool_versions=(), exclude_paths=()):
    status = git("status", "--porcelain", "--untracked-files=normal")
    metadata = json.loads((ROOT / "release.json").read_text())
    files = {name: sha256(path) for name, path in source_files(exclude_paths)}
    result = {
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "release": metadata,
        "source_commit": git("rev-parse", "HEAD"),
        "working_tree_dirty": bool(status) if status is not None else None,
        "host": {"system": platform.system(), "machine": platform.machine(), "python": platform.python_version()},
        "tool_versions": dict(tool_versions),
        "source_files": files,
        "artifacts": {},
    }
    for name, file in artifacts:
        path = Path(file).resolve()
        result["artifacts"][name] = {"filename": path.name, "bytes": path.stat().st_size, "sha256": sha256(path)}
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--artifact", action="append", default=[], metavar="NAME=PATH")
    parser.add_argument("--require-clean", action="store_true")
    parser.add_argument("--tool-version", action="append", default=[], metavar="NAME=VERSION", help="Record exact SDK/compiler/dependency versions used by the build")
    args = parser.parse_args()
    artifacts = []
    for item in args.artifact:
        name, separator, path = item.partition("=")
        if not separator or not name or not Path(path).is_file():
            parser.error(f"Invalid artifact: {item}")
        artifacts.append((name, path))
    versions = []
    for item in args.tool_version:
        name, separator, version = item.partition("=")
        if not separator or not name or not version:
            parser.error(f"Invalid tool version: {item}")
        versions.append((name, version))
    manifest = make_manifest(artifacts, versions, exclude_paths=(args.output,))
    if args.require_clean and manifest["working_tree_dirty"] is not False:
        parser.error("A reviewed clean Git baseline is required; this tool never commits or discards changes")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n")
    print(f"Wrote {args.output} ({len(manifest['source_files'])} source files)")


if __name__ == "__main__":
    main()
