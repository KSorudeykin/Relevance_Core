#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin

import re
from typing import List


def format_allman_function_parens(lines: List[str]) -> List[str]:
    out: List[str] = []
    i = 0
    sig_rx = re.compile(r"^(\s*)([A-Za-z_][A-Za-z0-9_:<>,\s\*&~]+?)\s*\((.*)$")
    ctrl_rx = re.compile(
        r"^(if|else|for|while|switch|catch|return|static_assert|__attribute__|typedef)\b"
    )
    proto_rx = re.compile(r"^(const\s*)?(noexcept\s*)?(override\s*)?(=\s*0\s*)?;$")

    while i < len(lines):
        line = lines[i]
        code = re.sub(r"//.*$", "", line).rstrip()
        trim = code.strip()

        if (
            not trim.startswith("//")
            and not trim.startswith("#")
            and not ctrl_rx.match(trim)
        ):
            m = sig_rx.match(code)
            if m:
                indent = m.group(1)
                sig_header = re.sub(r"\s+", " ", m.group(2).rstrip())
                after_open = m.group(3)
                paren_depth = 1 + after_open.count("(") - after_open.count(")")

                if paren_depth > 0 and "=" not in sig_header:
                    raw_params: List[str] = []
                    if after_open.strip():
                        raw_params.append(after_open.strip())

                    j = i + 1
                    tail_after = ""
                    valid_sig = False

                    while j < len(lines):
                        c_line = re.sub(r"//.*$", "", lines[j]).strip()
                        part = ""
                        for c_idx, ch in enumerate(c_line):
                            if ch == "(":
                                paren_depth += 1
                                part += ch
                            elif ch == ")":
                                paren_depth -= 1
                                if paren_depth == 0:
                                    if part.strip():
                                        raw_params.append(part.strip())
                                    tail_after = c_line[c_idx + 1 :].strip()
                                    valid_sig = True
                                    break
                                part += ch
                            else:
                                part += ch
                        if valid_sig:
                            break
                        if part.strip():
                            raw_params.append(part.strip())
                        j += 1

                    next_is_brace = j + 1 < len(lines) and lines[j + 1].strip() == "{"
                    is_proto = bool(proto_rx.match(tail_after))

                    if valid_sig and (next_is_brace or is_proto):
                        out.append(f"{indent}{sig_header}")
                        out.append(f"{indent}(")
                        param_indent = f"{indent}    "
                        joined = re.sub(r"\s+", " ", " ".join(raw_params))
                        param_items = [
                            p.strip() for p in re.split(r"\s*,\s*", joined) if p.strip()
                        ]

                        for p_idx, p_text in enumerate(param_items):
                            comma = "," if p_idx + 1 < len(param_items) else ""
                            out.append(f"{param_indent}{p_text}{comma}")

                        if tail_after == ";":
                            out.append(f"{indent});")
                        elif tail_after:
                            out.append(f"{indent}) {tail_after}")
                        else:
                            out.append(f"{indent})")

                        i = j + 1
                        continue

        # Preserve and vertically align trailing // comments inside Allman '(' ... ')' parameter lists
        if (
            trim == "("
            and out
            and not re.match(r"^(if|for|while|switch|catch)\b", out[-1].strip())
        ):
            out.append(line)
            p_codes: List[str] = []
            p_cmts: List[str] = []
            max_len = 0
            j = i + 1

            while j < len(lines) and not lines[j].strip().startswith(")"):
                p_raw = lines[j]
                idx = p_raw.find("//")
                if idx >= 0:
                    c_part = p_raw[:idx].rstrip()
                    m_part = p_raw[idx:].strip()
                else:
                    c_part = p_raw.rstrip()
                    m_part = ""
                if len(c_part) > max_len:
                    max_len = len(c_part)
                p_codes.append(c_part)
                p_cmts.append(m_part)
                j += 1

            for p_idx in range(len(p_codes)):
                if p_cmts[p_idx]:
                    pad = " " * (max_len - len(p_codes[p_idx]) + 1)
                    out.append(f"{p_codes[p_idx]}{pad}{p_cmts[p_idx]}")
                else:
                    out.append(p_codes[p_idx])

            if j < len(lines):
                out.append(lines[j])
            i = j + 1
            continue

        out.append(line)
        i += 1

    return out
