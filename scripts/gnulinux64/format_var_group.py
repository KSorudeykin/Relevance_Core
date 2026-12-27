#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin

import re
from typing import List
from format_func_spacing import find_top_level_eq

PRIM_TYPES = {
    "bool", "char", "short", "int", "long", "float", "double",
    "uint8_t", "uint16_t", "uint32_t", "uint64_t",
    "int8_t", "int16_t", "int32_t", "int64_t",
    "size_t", "ssize_t", "uintptr_t", "intptr_t", "ptrdiff_t",
}


def resolve_var_group(line: str) -> str:
    cmt_idx = line.find("//")
    code = line[:cmt_idx].strip() if cmt_idx >= 0 else line.strip()
    if not code or code.startswith(("#", "//")):
        return ""
    if re.match(
        r"^(?:if|else|for|while|switch|do|try|catch|return|delete|throw|co_return|co_yield|case|goto|typedef|using|friend|static_assert)\b",
        code,
    ):
        return ""

    eq_idx = find_top_level_eq(code)
    if eq_idx < 0 and re.search(
        r"\)\s*(?:const\s*)?(?:noexcept\s*)?(?:override\s*)?(?:=\s*0\s*)?;", code
    ):
        return ""
    if not code.endswith(";") and eq_idx < 0:
        return ""

    scan_str = code[:-1] if code.endswith(";") else code
    lhs = scan_str[:eq_idx].strip() if eq_idx >= 0 else scan_str.strip()
    rhs = scan_str[eq_idx + 1 :].strip() if eq_idx >= 0 else ""
    lhs_cln = re.sub(
        r"(\s*\[[^\]]*\])+\s*$", "", re.sub(r"\s*\{[^{}]*\}\s*$", "", lhs)
    )

    last_sep = -1
    for k in range(len(lhs_cln) - 1, -1, -1):
        if lhs_cln[k] in (" ", "*", "&", ">"):
            last_sep = k
            break
    if last_sep < 0 or (last_sep + 1) >= len(lhs_cln):
        return ""

    t_part = lhs_cln[: last_sep + 1].strip()
    v_name = lhs_cln[last_sep + 1 :].strip()
    if not re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", v_name):
        return ""
    if re.search(r"(?:\.|->|\+\+|--|\+=|-=|\*=|/=|<<|>>)", t_part):
        return ""

    norm_type = re.sub(
        r"\s+",
        " ",
        re.sub(
            r"\b(?:const|volatile|static|constexpr|inline|mutable|thread_local|__restrict__)\b",
            "",
            t_part,
        ),
    ).strip()
    if not norm_type:
        return ""

    if not code.endswith(";"):
        return f"var:multiline:{v_name}"

    if v_name in ("c", "fc", "cc") or re.match(r"^(?:CellIdx|MgIdx)\s*\(", rhs):
        return "var:cell-offset"
    if v_name.endswith("Nbr"):
        return "var:neighbor-coord"
    if re.match(r"^rhs[A-Za-z0-9_]*$", v_name):
        return "var:rhs"
    if norm_type in PRIM_TYPES:
        return "var:primitive"

    return f"var:{norm_type}"


def remove_same_group_blank_lines(lines: List[str]) -> List[str]:
    deduped: List[str] = []
    for k, line in enumerate(lines):
        if line.strip() == "" and deduped and (k + 1) < len(lines):
            prev_decl_idx = len(deduped) - 1
            while prev_decl_idx > 0 and resolve_var_group(deduped[prev_decl_idx]) == "":
                t = re.sub(r"//.*$", "", deduped[prev_decl_idx]).strip()
                if t in ("", "{", "}"):
                    break
                prev_decl_idx -= 1
            prev_kind = resolve_var_group(deduped[prev_decl_idx])
            next_kind = resolve_var_group(lines[k + 1])
            if (
                prev_kind
                and not prev_kind.startswith("var:multiline:")
                and prev_kind == next_kind
            ):
                continue
        deduped.append(line)
    return deduped
