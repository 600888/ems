#!/usr/bin/env python3
"""Format owned C/C++, CMake, web and Python sources using the repository rules."""

import argparse
import difflib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


ROOT = Path(__file__).resolve().parent.parent
LOCAL_TOOLS = ROOT / ".cache/format-tools"
CPP_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl", ".ipp", ".tpp"}
WEB_SUFFIXES = {
    ".vue",
    ".ts",
    ".tsx",
    ".mts",
    ".cts",
    ".js",
    ".jsx",
    ".mjs",
    ".cjs",
    ".css",
    ".scss",
    ".html",
}
EXCLUDED = {
    "third_party",
    "node_modules",
    "build",
    "doc_build",
    "dist",
    "dist-ssr",
    "coverage",
    ".git",
    ".cache",
    ".rspress",
    ".vite",
    ".pnpm-store",
    ".venv",
    "venv",
    "__pycache__",
    ".ruff_cache",
    ".pytest_cache",
    ".mypy_cache",
    ".tox",
    ".nox",
    ".pen",
    ".workbuddy",
    "tmp",
    "outputs",
}


def owned_files():
    """Walk owned directories without traversing dependencies, outputs or symlinks."""
    for parent, directories, files in os.walk(ROOT, followlinks=False):
        parent = Path(parent)
        directories[:] = [
            name
            for name in directories
            if name not in EXCLUDED
            and not (parent / name).is_symlink()
            and parent / name != ROOT / "website/docs/public/raw"
        ]
        for name in files:
            path = parent / name
            if not path.is_symlink():
                yield path.relative_to(ROOT)


def collect():
    groups = {"cpp": [], "cmake": [], "web": [], "python": []}
    for path in owned_files():
        if path.suffix in {".py", ".pyi"}:
            groups["python"].append(path)
        elif path.parts[0] == "backend":
            if path.name == "CMakeLists.txt" or path.suffix == ".cmake":
                groups["cmake"].append(path)
            elif path.suffix in CPP_SUFFIXES and path.parts[1] in {
                "include",
                "src",
                "tests",
                "examples",
            }:
                groups["cpp"].append(path)
        elif path.suffix in WEB_SUFFIXES and (
            path.parts[0] == "frontend"
            or path.parts[:2] == ("website", "theme")
            or path == Path("website/rspress.config.ts")
        ):
            groups["web"].append(path)

    # This one file belongs to EMS and only wires up vendored projects.
    glue = Path("backend/third_party/CMakeLists.txt")
    if (ROOT / glue).is_file() and (ROOT / glue).resolve() == ROOT / glue:
        groups["cmake"].append(glue)
    return {key: sorted(paths) for key, paths in groups.items()}


def commands(scope, env):
    if scope == "cpp":
        executable = os.environ.get("CLANG_FORMAT")
        if not executable:
            local = (
                LOCAL_TOOLS
                / "clang_format/data/bin"
                / ("clang-format.exe" if os.name == "nt" else "clang-format")
            )
            executable = str(local) if local.is_file() else shutil.which("clang-format")
        if not executable:
            raise RuntimeError(
                "Install tools: python -m pip install -r scripts/requirements-format.txt"
            )
        version = subprocess.check_output([executable, "--version"], env=env, text=True)
        if not re.search(r"\b22\.1\.8\b", version):
            raise RuntimeError(
                "clang-format 22.1.8 is required; set CLANG_FORMAT to that executable"
            )
        return [executable, "--style=file"], ["-i"], ["--dry-run", "--Werror"]

    if scope == "cmake":
        base = [sys.executable, "-m", "cmakelang.format", "-c", str(ROOT / ".cmake-format.yaml")]
        subprocess.run([sys.executable, "-c", "import cmakelang"], env=env, check=True)
        return base, ["-i", "--"], ["--check", "--"]

    if scope == "python":
        local = LOCAL_TOOLS / "bin" / ("ruff.exe" if os.name == "nt" else "ruff")
        ruff = [str(local)] if local.is_file() else [sys.executable, "-m", "ruff"]
        version = subprocess.run(ruff + ["--version"], env=env, capture_output=True, text=True)
        if version.returncode or version.stdout.strip() != "ruff 0.15.15":
            raise RuntimeError(
                "Ruff 0.15.15 is required. Install with: python -m pip install ruff==0.15.15"
            )
        return (
            ruff + ["format", "--config", str(ROOT / "backend/python/pyproject.toml")],
            ["--"],
            ["--check", "--"],
        )

    node = shutil.which("node")
    prettier = ROOT / "frontend/node_modules/prettier/bin/prettier.cjs"
    if not node or not prettier.is_file():
        raise RuntimeError("Install web tools: npm --prefix frontend ci")
    base = [
        node,
        str(prettier),
        "--config",
        str(ROOT / ".prettierrc.json"),
        "--ignore-path",
        str(ROOT / ".prettierignore"),
    ]
    return base, ["--write"], ["--check"]


def load_spacing():
    if LOCAL_TOOLS.is_dir():
        sys.path.insert(0, str(LOCAL_TOOLS))
    try:
        from format_spacing import spaced
    except ImportError as exc:
        raise RuntimeError(
            f"{exc}. Install tools: python -m pip install --upgrade "
            "--target .cache/format-tools -r scripts/requirements-format.txt"
        ) from exc
    return spaced


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help="check without modifying files")
    mode.add_argument("--diff", action="store_true", help="preview changes without modifying files")
    parser.add_argument("--scope", choices=("all", "cpp", "cmake", "web", "python"), default="all")
    parser.add_argument(
        "paths", nargs="*", help="optional owned files/directories, relative to repository"
    )
    args = parser.parse_args()

    groups = collect()
    if args.paths:
        selected = []
        for name in args.paths:
            path = (ROOT / name).resolve()
            if not path.is_relative_to(ROOT) or not path.exists():
                parser.error(f"path is missing or outside the repository: {name}")
            selected.append(path)
        groups = {
            key: [
                path
                for path in files
                if any((ROOT / path).is_relative_to(item) for item in selected)
            ]
            for key, files in groups.items()
        }

    env = os.environ.copy()
    if LOCAL_TOOLS.is_dir():
        env["PYTHONPATH"] = str(LOCAL_TOOLS) + os.pathsep + env.get("PYTHONPATH", "")

    scopes = [key for key in groups if args.scope in ("all", key) and groups[key]]
    if not scopes:
        print("No owned source files selected; dependencies and build outputs are excluded.")
        return 0

    # Validate all tools before formatting the first file.
    tools = {scope: commands(scope, env) for scope in scopes}
    spacing = load_spacing() if {"cpp", "web"}.intersection(scopes) else None
    failed = False
    for scope in scopes:
        files = groups[scope]
        spaced = spacing if scope in {"cpp", "web"} else None
        base, write, check = tools[scope]
        print(f"{scope}: {len(files)} files", flush=True)
        if args.diff:
            for path in files:
                before = (ROOT / path).read_text(encoding="utf-8")
                # Ruff formats paths in place by default. Feed stdin to get a read-only preview.
                if scope == "python":
                    preview = ["--stdin-filename", str(path), "-"]
                else:
                    preview = (["--"] if scope == "cmake" else []) + [str(path)]
                result = subprocess.run(
                    base + preview,
                    cwd=ROOT,
                    env=env,
                    input=before if scope == "python" else None,
                    capture_output=True,
                    text=True,
                    encoding="utf-8",
                )
                if result.returncode:
                    print(result.stderr, file=sys.stderr)
                    failed = True
                    continue
                after = result.stdout
                if spaced:
                    after = spaced(path, after.encode("utf-8")).decode("utf-8")
                sys.stdout.writelines(
                    difflib.unified_diff(
                        before.splitlines(keepends=True),
                        after.splitlines(keepends=True),
                        fromfile=f"a/{path.as_posix()}",
                        tofile=f"b/{path.as_posix()}",
                    )
                )
        else:
            # Bounded argument batches also work with Windows command line limits.
            for start in range(0, len(files), 20):
                batch = files[start : start + 20]
                result = subprocess.run(
                    base + (check if args.check else write) + [str(path) for path in batch],
                    cwd=ROOT,
                    env=env,
                )
                failed = failed or result.returncode != 0
                if result.returncode or not spaced:
                    continue
                changed = []
                for path in batch:
                    before = (ROOT / path).read_bytes()
                    after = spaced(path, before)
                    if before == after:
                        continue
                    if args.check:
                        print(f"Missing blank lines: {path}", file=sys.stderr)
                        failed = True
                    else:
                        (ROOT / path).write_bytes(after)
                        changed.append(str(path))
                # Splitting a group of trailing comments can change clang-format alignment.
                if changed and scope == "cpp":
                    subprocess.run(base + write + changed, cwd=ROOT, env=env, check=True)
    return int(failed)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"Formatting failed: {error}", file=sys.stderr)
        sys.exit(1)
