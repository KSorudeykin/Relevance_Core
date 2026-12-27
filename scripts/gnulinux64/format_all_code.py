#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Dict, List

SCRIPT_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(SCRIPT_DIR))

from format_block_wrappers import wrap_braceless_control_blocks
from format_spacing_rules import invoke_code_spacing_rules


def find_clang_format() -> str:
    env_cf = os.environ.get("CLANG_FORMAT", "")
    if env_cf and shutil.which(env_cf):
        return shutil.which(env_cf) or env_cf
    cf = shutil.which("clang-format")
    if cf:
        return cf
    raise RuntimeError("clang-format was not found in PATH.")


def invoke_clang_format_preserving_allman(target_file: Path, clang_exe: str) -> None:
    raw_pre = target_file.read_bytes().decode("utf-8")
    eol_pre = "\r\n" if "\r\n" in raw_pre else "\n"
    pre_lines = re.split(r"\r?\n", raw_pre)

    stashed: Dict[str, List[str]] = {}
    clean_pre: List[str] = []
    blk_id = 0
    i = 0

    while i < len(pre_lines):
        if (
            pre_lines[i].strip() == "("
            and clean_pre
            and not re.match(r"^(if|for|while|switch|catch)\b", clean_pre[-1].strip())
        ):
            block_lines = [pre_lines[i]]
            j = i + 1
            while j < len(pre_lines) and not pre_lines[j].strip().startswith(")"):
                block_lines.append(pre_lines[j])
                j += 1
            if j < len(pre_lines):
                block_lines.append(pre_lines[j])
                token = f"__ALLMAN_PARAM_BLOCK_{blk_id}__"
                stashed[token] = block_lines
                blk_id += 1
                clean_pre.append(f"// {token}")
                i = j + 1
                continue
        clean_pre.append(pre_lines[i])
        i += 1

    target_file.write_bytes(eol_pre.join(clean_pre).encode("utf-8"))
    subprocess.run([clang_exe, "-i", "--style=file", str(target_file)], check=True)

    if stashed:
        raw_post = target_file.read_bytes().decode("utf-8")
        eol_post = "\r\n" if "\r\n" in raw_post else "\n"
        post_lines = re.split(r"\r?\n", raw_post)
        restored: List[str] = []
        stash_rx = re.compile(r"^(.*?)//\s*(__ALLMAN_PARAM_BLOCK_\d+__)\s*$")

        for pl in post_lines:
            m = stash_rx.match(pl)
            if m and m.group(2) in stashed:
                prefix = m.group(1).rstrip()
                if prefix:
                    restored.append(prefix)
                restored.extend(stashed[m.group(2)])
            else:
                restored.append(pl)

        target_file.write_bytes(eol_post.join(restored).encode("utf-8"))


def main() -> None:
    repo_root = SCRIPT_DIR.parent.parent
    clang_exe = find_clang_format()

    scan_dirs = [
        repo_root / "src",
        repo_root / "examples",
        repo_root / "tests",
        repo_root / "docs" / "guide",
    ]

    all_files: List[Path] = []
    for d in scan_dirs:
        if d.exists():
            for ext in ("*.cpp", "*.hpp", "*.inl"):
                all_files.extend(d.rglob(ext))
    all_files = sorted(set(all_files))

    for file_path in all_files:
        for _ in range(2):
            raw = file_path.read_bytes().decode("utf-8")
            eol = "\r\n" if "\r\n" in raw else "\n"
            wrapped = wrap_braceless_control_blocks(re.split(r"\r?\n", raw))
            file_path.write_bytes(eol.join(wrapped).encode("utf-8"))

        invoke_clang_format_preserving_allman(file_path, clang_exe)
        invoke_code_spacing_rules(str(file_path))
        invoke_clang_format_preserving_allman(file_path, clang_exe)

    print(f"Formatted {len(all_files)} C++ files cleanly (Python 3 + clang-format).")


if __name__ == "__main__":
    main()
