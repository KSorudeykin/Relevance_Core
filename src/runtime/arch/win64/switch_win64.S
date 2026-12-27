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

.intel_syntax noprefix
.text

.globl switch_context
switch_context:
    push rbx
    push rbp
    push rdi
    push rsi
    push r12
    push r13
    push r14
    push r15

    sub  rsp, 168
    stmxcsr [rsp + 160]
    movups [rsp +   0], xmm6
    movups [rsp +  16], xmm7
    movups [rsp +  32], xmm8
    movups [rsp +  48], xmm9
    movups [rsp +  64], xmm10
    movups [rsp +  80], xmm11
    movups [rsp +  96], xmm12
    movups [rsp + 112], xmm13
    movups [rsp + 128], xmm14
    movups [rsp + 144], xmm15

    mov  [rcx +  0], rsp
    mov  rax, gs:[0x08]
    mov  [rcx +  8], rax
    mov  rax, gs:[0x10]
    mov  [rcx + 16], rax
    mov  rax, gs:[0x1478]
    mov  [rcx + 24], rax

    mov  rax, [rdx +  8]
    mov  gs:[0x08], rax
    mov  rax, [rdx + 16]
    mov  gs:[0x10], rax
    mov  rax, [rdx + 24]
    mov  gs:[0x1478], rax
    mov  rsp, [rdx +  0]

    movups xmm6,  [rsp +   0]
    movups xmm7,  [rsp +  16]
    movups xmm8,  [rsp +  32]
    movups xmm9,  [rsp +  48]
    movups xmm10, [rsp +  64]
    movups xmm11, [rsp +  80]
    movups xmm12, [rsp +  96]
    movups xmm13, [rsp + 112]
    movups xmm14, [rsp + 128]
    movups xmm15, [rsp + 144]
    ldmxcsr [rsp + 160]
    add  rsp, 168

    pop  r15
    pop  r14
    pop  r13
    pop  r12
    pop  rsi
    pop  rdi
    pop  rbp
    pop  rbx
    ret
