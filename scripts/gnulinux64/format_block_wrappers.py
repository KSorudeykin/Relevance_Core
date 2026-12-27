#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin

import re
from typing import List


def wrap_braceless_control_blocks(lines: List[str]) -> List[str]:
    out: List[str] = []
    in_macro = False
    i = 0
    ctrl_rx = re.compile(r"^(?:else\s+if|if|for|while)\s*\(")
    else_rx = re.compile(r"^else\b(.*)$")
    indent_rx = re.compile(r"^(\s*)")

    while i < len(lines):
        line = lines[i]
        trim = line.strip()

        if in_macro:
            out.append(line)
            if not line.rstrip().endswith("\\"):
                in_macro = False
            i += 1
            continue

        if trim.startswith("#define") and line.rstrip().endswith("\\"):
            in_macro = True
            out.append(line)
            i += 1
            continue

        code_no_cmt = re.sub(r"//.*$", "", line).rstrip()
        code_trim = code_no_cmt.strip()

        if (
            not code_trim.startswith("//")
            and not code_trim.startswith("#")
            and ctrl_rx.match(code_trim)
        ):
            m_ind = indent_rx.match(line)
            indent = m_ind.group(1) if m_ind else ""
            depth = 0
            end_idx = -1
            j = i

            while j < len(lines):
                scan_line = re.sub(r"//.*$", "", lines[j])
                for c_idx, ch in enumerate(scan_line):
                    if ch == "(":
                        depth += 1
                    elif ch == ")":
                        depth -= 1
                        if depth == 0:
                            end_idx = c_idx
                            break
                if depth == 0:
                    break
                j += 1

            if depth == 0 and end_idx >= 0:
                end_line_code = re.sub(r"//.*$", "", lines[j])
                trailing = end_line_code[end_idx + 1 :].strip()

                if trailing and trailing not in ("{", ";"):
                    header_part = end_line_code[: end_idx + 1].rstrip()
                    for k in range(i, j):
                        out.append(lines[k])
                    out.append(header_part)
                    out.append(f"{indent}{{")
                    out.append(f"{indent}    {trailing}")
                    out.append(f"{indent}}}")
                    i = j + 1
                    continue

                if trailing == "" and (j + 1) < len(lines):
                    next_trim = re.sub(r"//.*$", "", lines[j + 1]).strip()
                    if next_trim and next_trim != "{" and not next_trim.startswith("#"):
                        for k in range(i, j + 1):
                            out.append(lines[k])
                        out.append(f"{indent}{{")
                        out.append(lines[j + 1])
                        out.append(f"{indent}}}")
                        i = j + 2
                        continue

        elif else_rx.match(code_trim):
            m_ind = indent_rx.match(line)
            indent = m_ind.group(1) if m_ind else ""
            trailing = else_rx.match(code_trim).group(1).strip()

            if trailing and trailing != "{" and not trailing.startswith("if"):
                out.append(f"{indent}else")
                out.append(f"{indent}{{")
                out.append(f"{indent}    {trailing}")
                out.append(f"{indent}}}")
                i += 1
                continue
            elif trailing == "" and (i + 1) < len(lines):
                next_trim = re.sub(r"//.*$", "", lines[i + 1]).strip()
                if (
                    next_trim
                    and next_trim != "{"
                    and not next_trim.startswith("if")
                    and not next_trim.startswith("#")
                ):
                    out.append(line)
                    out.append(f"{indent}{{")
                    out.append(lines[i + 1])
                    out.append(f"{indent}}}")
                    i += 2
                    continue

        out.append(line)
        i += 1

    return out
