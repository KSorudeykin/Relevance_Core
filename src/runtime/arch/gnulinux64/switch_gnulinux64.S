/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (c) 2026 Kirill Sorudeykin
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://apache.org
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/*
 * System V AMD64 ABI Cooperative Context Switch (GNU/Linux x86_64)
 *   rdi = FromContext (TaskContext*)
 *   rsi = ToContext   (TaskContext*)
 *
 * Preserves callee-saved GPRs (rbx, rbp, r12-r15), MXCSR, and x87 FPU control word.
 * Compatible with Intel CET / Linux Shadow Stacks (resumes via standard `ret`).
 */

.intel_syntax noprefix
.text

.globl switch_context
.type switch_context, @function
switch_context:
    /* 1. Save System V callee-saved general-purpose registers */
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15

    /* 2. Save SSE MXCSR and x87 FPU control word (16-byte stack alignment preserved) */
    sub     rsp, 16
    stmxcsr [rsp + 0]
    fnstcw  [rsp + 4]

    /* 3. Store outgoing stack pointer into FromContext->Rsp (offset 0) */
    mov     [rdi + 0], rsp

    /* 4. Load incoming stack pointer from ToContext->Rsp (offset 0) */
    mov     rsp, [rsi + 0]

    /* 5. Restore SSE MXCSR and x87 FPU control word */
    ldmxcsr [rsp + 0]
    fldcw   [rsp + 4]
    add     rsp, 16

    /* 6. Restore System V callee-saved general-purpose registers */
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rbx

    /* 7. Return into incoming task's instruction pointer */
    ret

.size switch_context, .-switch_context
.section .note.GNU-stack,"",@progbits
