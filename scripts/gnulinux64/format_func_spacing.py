#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin

import re
from typing import List

KEYWORDS = {
    "if", "else", "for", "while", "do", "switch", "case", "default", "return",
    "break", "continue", "goto", "try", "catch", "throw", "typedef", "using",
    "namespace", "class", "struct", "union", "enum", "template", "public",
    "private", "protected", "friend", "static_assert", "extern", "delete",
    "new", "sizeof", "alignof", "__asm__", "asm", "co_await", "co_return",
    "co_yield",
}

FUNC_SIG_RX = re.compile(
    r"^\s*(?:template\s*<[^>]+>\s*)?(?:inline\s+|static\s+|constexpr\s+|virtual\s+|\[\[noreturn\]\]\s+|__attribute__\s*\(\([^)]*\)\)\s*|extern\s+\"C\"\s+)*[A-Za-z_][A-Za-z0-9_:<>,\s\*&]+\s+([~A-Za-z_][A-Za-z0-9_:~]*)\s*(?:\(|$)"
)
BLOCK_OP_RX = re.compile(r"^(?:if|else\s+if|else|for|while|switch|do|try|catch)\b")
DIVIDER = "//---------------------------------"


def find_top_level_eq(text: str) -> int:
    paren = 0
    for c, ch in enumerate(text):
        if ch in ("(", "["):
            paren += 1
        elif ch in (")", "]") and paren > 0:
            paren -= 1
        elif ch == "=" and paren == 0:
            prev_ch = text[c - 1] if c > 0 else " "
            next_ch = text[c + 1] if (c + 1) < len(text) else " "
            if prev_ch not in "=!<>+-*/|&^" and next_ch != "=":
                return c
    return -1


def get_call_group_kind(code_no_cmt: str) -> str:
    if not code_no_cmt or find_top_level_eq(code_no_cmt) >= 0:
        return ""
    if BLOCK_OP_RX.match(code_no_cmt) or re.match(
        r"^(return|delete|throw|co_return|co_yield|goto|break|continue|__asm__|asm)\b",
        code_no_cmt,
    ):
        return ""
    m = re.match(r"^([A-Za-z_][A-Za-z0-9_:\.\->\[\]]*)\s*\(", code_no_cmt)
    if not m:
        return ""

    callee = m.group(1)
    if callee.startswith("__builtin_"):
        return "builtin"
    m_ns = re.match(r"^([A-Za-z_][A-Za-z0-9_]*)::", callee)
    if m_ns:
        return f"ns:{m_ns.group(1)}"
    m_obj = re.match(r"^([A-Za-z_][A-Za-z0-9_]*)(?:\[[^\]]*\])?(?:\.|->)", callee)
    if m_obj:
        return f"obj:{m_obj.group(1)}"
    return f"fn:{callee}"


def needs_blank_boundary(trimmed_line: str) -> bool:
    if trimmed_line in ("", "{", "}", "};", "(") or trimmed_line.startswith(")"):
        return False
    if trimmed_line.startswith("#") or trimmed_line.endswith(":") or trimmed_line == DIVIDER:
        return False
    return True


def get_function_decl_kind(lines: List[str], idx: int) -> str:
    line = lines[idx]
    code = re.sub(r"//.*$", "", line).strip()
    if not code or code.startswith("#") or code.startswith("//"):
        return ""
    if re.match(
        r"^(?:if|else|for|while|switch|catch|return|typedef|using|friend|static_assert|__attribute__)\b",
        code,
    ):
        return ""
    if "=" in code or not FUNC_SIG_RX.match(line):
        return ""

    for j in range(idx, min(idx + 24, len(lines))):
        sj = re.sub(r"//.*$", "", lines[j]).strip()
        if sj.endswith("{"):
            return "def"
        if sj.endswith(";"):
            return "decl"
    return ""


def invoke_function_spacing_pass(lines: List[str]) -> List[str]:
    pass_a: List[str] = []
    in_macro = False
    indent_rx = re.compile(r"^(\s*)")

    for i, line in enumerate(lines):
        trim = line.strip()

        if in_macro:
            pass_a.append(line)
            if not line.rstrip().endswith("\\"):
                in_macro = False
            continue

        if trim.startswith("#define") and line.rstrip().endswith("\\"):
            in_macro = True
            pass_a.append(line)
            continue

        if trim == DIVIDER and (i + 2) < len(lines):
            next_trim = lines[i + 1].strip()
            if next_trim.startswith("//") and get_function_decl_kind(lines, i + 2) == "def":
                prev_idx = len(pass_a) - 1
                while prev_idx >= 0 and pass_a[prev_idx].strip() == "":
                    prev_idx -= 1
                if prev_idx >= 0 and (
                    pass_a[prev_idx].strip() == "}" or pass_a[prev_idx].strip().endswith(";")
                ):
                    del pass_a[prev_idx + 1 :]
                    pass_a.extend(["", ""])
                pass_a.append(line)
                continue

        kind = get_function_decl_kind(lines, i)
        if kind == "def":
            prev_idx = len(pass_a) - 1
            while prev_idx >= 0 and pass_a[prev_idx].strip() == "":
                prev_idx -= 1
            if prev_idx >= 0 and not pass_a[prev_idx].strip().startswith(
                ("//", "template", "__attribute__")
            ):
                if pass_a[prev_idx].strip() == "}":
                    del pass_a[prev_idx + 1 :]
                    pass_a.extend(["", ""])
            pass_a.append(line)
            continue

        if kind == "decl":
            m_ind = indent_rx.match(line)
            indent = m_ind.group(1) if m_ind else ""
            cmt_idx = line.find("//")
            cmt_part = f" {line[cmt_idx:].strip()}" if cmt_idx >= 0 else ""
            code_part = re.sub(r"\s+", " ", re.sub(r"//.*$", "", line).strip())
            norm_line = f"{indent}{code_part}{cmt_part}"

            prev_idx = len(pass_a) - 1
            while prev_idx >= 0 and pass_a[prev_idx].strip() == "":
                prev_idx -= 1

            has_comment_above = (
                prev_idx >= 0
                and pass_a[prev_idx].strip().startswith("//")
                and pass_a[prev_idx].strip() != DIVIDER
            )
            if has_comment_above:
                before_cmt = prev_idx - 1
                while before_cmt >= 0 and pass_a[before_cmt].strip() == "":
                    before_cmt -= 1
                if before_cmt >= 0 and pass_a[before_cmt].strip().endswith((";", ")")):
                    cmt_line = pass_a[prev_idx]
                    del pass_a[before_cmt + 1 :]
                    pass_a.extend(["", cmt_line])
            elif prev_idx >= 0 and pass_a[prev_idx].strip().endswith((";", ")")):
                del pass_a[prev_idx + 1 :]
                pass_a.append("")

            pass_a.append(norm_line)
            continue

        pass_a.append(line)

    return pass_a
