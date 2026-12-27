#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin

import re
from typing import List
from format_allman_parens import format_allman_function_parens
from format_func_spacing import (
    BLOCK_OP_RX,
    DIVIDER,
    get_call_group_kind,
    invoke_function_spacing_pass,
    needs_blank_boundary,
)
from format_var_group import remove_same_group_blank_lines, resolve_var_group


def invoke_code_spacing_rules(file_path: str) -> None:
    with open(file_path, "rb") as f:
        raw_bytes = f.read()

    raw = raw_bytes.decode("utf-8")
    eol = "\r\n" if "\r\n" in raw else "\n"
    pass_a = invoke_function_spacing_pass(re.split(r"\r?\n", raw))

    pass_b: List[str] = []
    in_macro = False
    in_blk_cmt = False
    in_multi_var = False
    pending_var_kind = ""
    open_paren_depth = 0
    prev_var_kind = ""
    prev_was_block_op = False
    prev_call_kind = ""
    block_op_stack: List[int] = []
    type_brace_stack: List[int] = []
    brace_depth = 0
    pending_block_op = False
    pending_type_decl = False

    type_decl_rx = re.compile(
        r"^(?:template\s*<[^>]+>\s*)?(?:struct|class|union|enum)\b"
    )

    for i, line in enumerate(pass_a):
        trim = line.strip()
        if in_blk_cmt:
            pass_b.append(line)
            if "*/" in trim:
                in_blk_cmt = False
            continue
        if trim.startswith("/*") and "*/" not in trim:
            in_blk_cmt = True
            pass_b.append(line)
            continue
        if in_macro:
            pass_b.append(line)
            if not line.rstrip().endswith("\\"):
                in_macro = False
            continue
        if trim.startswith("#define") and line.rstrip().endswith("\\"):
            in_macro = True
            pass_b.append(line)
            continue

        code_no_cmt = re.sub(r"//.*$", "", line).strip()
        if type_decl_rx.match(code_no_cmt) and not code_no_cmt.endswith(";"):
            pending_type_decl = True

        inside_type_body = bool(type_brace_stack and type_brace_stack[-1] == brace_depth)

        if open_paren_depth > 0:
            for ch in code_no_cmt:
                if ch == "(":
                    open_paren_depth += 1
                elif ch == ")" and open_paren_depth > 0:
                    open_paren_depth -= 1
                elif ch == "{":
                    brace_depth += 1
                    if pending_block_op:
                        block_op_stack.append(brace_depth)
                        pending_block_op = False
                    if pending_type_decl:
                        type_brace_stack.append(brace_depth)
                        pending_type_decl = False
                elif ch == "}":
                    if block_op_stack and block_op_stack[-1] == brace_depth:
                        block_op_stack.pop()
                    if type_brace_stack and type_brace_stack[-1] == brace_depth:
                        type_brace_stack.pop()
                    if brace_depth > 0:
                        brace_depth -= 1
            pass_b.append(line)
            if open_paren_depth == 0 and pending_block_op and code_no_cmt.endswith(";"):
                pending_block_op = False
                prev_was_block_op = True
            continue

        if in_multi_var:
            pass_b.append(line)
            if code_no_cmt.endswith(";"):
                in_multi_var = False
                prev_var_kind = pending_var_kind
                pending_var_kind = ""
            continue

        if inside_type_body:
            if trim == "":
                next_nb = i + 1
                while next_nb < len(pass_a) and pass_a[next_nb].strip() == "":
                    next_nb += 1
                if next_nb < len(pass_a):
                    next_line = pass_a[next_nb]
                    next_trim = next_line.strip()
                    if (
                        prev_var_kind != ""
                        and resolve_var_group(next_line) != ""
                        and not next_trim.startswith("//")
                        and not next_trim.endswith(":")
                    ):
                        continue
                if pass_b and pass_b[-1].strip() == "":
                    continue
                pass_b.append(line)
                prev_var_kind = ""
                continue

            for ch in code_no_cmt:
                if ch == "{":
                    brace_depth += 1
                elif ch == "}":
                    if type_brace_stack and type_brace_stack[-1] == brace_depth:
                        type_brace_stack.pop()
                    if brace_depth > 0:
                        brace_depth -= 1
            pass_b.append(line)
            prev_var_kind = "member" if resolve_var_group(line) != "" else ""
            prev_was_block_op = False
            prev_call_kind = ""
            continue

        if trim == "":
            if prev_var_kind != "":
                next_nb = i + 1
                while next_nb < len(pass_a) and pass_a[next_nb].strip() == "":
                    next_nb += 1
                if next_nb < len(pass_a):
                    next_line = pass_a[next_nb]
                    next_trim = next_line.strip()
                    if not next_trim.startswith(("//", "#")):
                        next_var_kind = resolve_var_group(next_line)
                        if next_var_kind == prev_var_kind:
                            continue

            if brace_depth > 0 and pass_b and pass_b[-1].strip() == "":
                continue

            pass_b.append(line)
            prev_var_kind = ""
            prev_was_block_op = False
            prev_call_kind = ""
            continue

        if trim.startswith(("//", "#")):
            if prev_var_kind != "" or prev_was_block_op:
                if not pass_b or pass_b[-1].strip() != "":
                    pass_b.append("")
                prev_var_kind = ""
                prev_was_block_op = False
            prev_call_kind = ""
            pass_b.append(line)
            continue

        var_kind = resolve_var_group(line)
        is_var = var_kind != ""
        is_block_op = bool(BLOCK_OP_RX.match(code_no_cmt))
        is_return = bool(re.match(r"^return\b", code_no_cmt))
        call_kind = (
            get_call_group_kind(code_no_cmt)
            if (not is_var and not is_block_op and not is_return)
            else ""
        )

        if is_var and var_kind != prev_var_kind and pass_b:
            ins_idx = len(pass_b)
            while (
                ins_idx > 0
                and pass_b[ins_idx - 1].strip().startswith("//")
                and pass_b[ins_idx - 1].strip() != DIVIDER
            ):
                ins_idx -= 1
            if ins_idx > 0 and needs_blank_boundary(pass_b[ins_idx - 1].strip()):
                pass_b.insert(ins_idx, "")
        elif (is_block_op or is_return) and pass_b:
            ins_idx = len(pass_b)
            while (
                ins_idx > 0
                and pass_b[ins_idx - 1].strip().startswith("//")
                and pass_b[ins_idx - 1].strip() != DIVIDER
            ):
                ins_idx -= 1
            if ins_idx > 0 and needs_blank_boundary(pass_b[ins_idx - 1].strip()):
                pass_b.insert(ins_idx, "")
        elif (prev_var_kind != "" or prev_was_block_op) and needs_blank_boundary(trim):
            if not pass_b or pass_b[-1].strip() != "":
                pass_b.append("")
        elif (
            call_kind != ""
            and prev_call_kind != ""
            and call_kind != prev_call_kind
            and needs_blank_boundary(trim)
        ):
            if not pass_b or pass_b[-1].strip() != "":
                pass_b.append("")

        pass_b.append(line)
        if is_block_op:
            pending_block_op = True

        closed_block_op_here = False
        for ch in code_no_cmt:
            if ch == "(":
                open_paren_depth += 1
            elif ch == ")" and open_paren_depth > 0:
                open_paren_depth -= 1
            elif ch == "{":
                brace_depth += 1
                if pending_block_op:
                    block_op_stack.append(brace_depth)
                    pending_block_op = False
                if pending_type_decl:
                    type_brace_stack.append(brace_depth)
                    pending_type_decl = False
            elif ch == "}":
                if block_op_stack and block_op_stack[-1] == brace_depth:
                    block_op_stack.pop()
                    closed_block_op_here = True
                if type_brace_stack and type_brace_stack[-1] == brace_depth:
                    type_brace_stack.pop()
                if brace_depth > 0:
                    brace_depth -= 1

        if pending_block_op and open_paren_depth == 0 and code_no_cmt.endswith(";"):
            pending_block_op = False
            closed_block_op_here = True

        if is_var:
            if not code_no_cmt.endswith(";"):
                in_multi_var = True
                pending_var_kind = var_kind
                open_paren_depth = 0
                prev_var_kind = ""
            else:
                prev_var_kind = var_kind
            prev_was_block_op = False
            prev_call_kind = ""
        else:
            prev_var_kind = ""
            prev_was_block_op = closed_block_op_here
            prev_call_kind = call_kind

    deduped = remove_same_group_blank_lines(pass_b)
    final_lines = format_allman_function_parens(deduped)
    final_text = eol.join(final_lines)
    if not final_text.endswith(eol):
        final_text += eol

    with open(file_path, "wb") as f:
        f.write(final_text.encode("utf-8"))
